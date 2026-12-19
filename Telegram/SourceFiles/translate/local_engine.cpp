/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "translate/local_engine.h"

#include "llama.h"
#include "ggml.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <thread>
#include <utility>
#include <vector>

namespace Translate::Local {
namespace {

using Clock = std::chrono::steady_clock;

int64_t MillisSince(Clock::time_point start) {
	return std::chrono::duration_cast<std::chrono::milliseconds>(
		Clock::now() - start).count();
}

std::string BuildPrompt(
		const std::string &text,
		const std::string &sourceLang,
		const std::string &targetLang) {
	// Official instruction from the Hy-MT model card. The Hunyuan chat
	// markup uses full-width bars (U+FF5C) and U+2581 blocks verbatim.
	// The model has no default system prompt. An empty sourceLang means
	// "detect it yourself" (used by the message translate path).
	const auto instruction = sourceLang.empty()
		? "将以下文本翻译为"
		: ("将以下文本从" + sourceLang + "翻译为");
	return "<｜hy_begin▁of▁sentence｜><｜hy_User｜>" + instruction + targetLang
		+ "，注意只需要输出翻译后的结果，不要额外解释：\n\n`" + text
		+ "`<｜hy_Assistant｜>";
}

// The model sometimes echoes the prompt's backtick/quote wrapping into the
// output (M1 smoke: ~4/20 sentences). Strip one matching wrapping pair.
std::string CleanTranslation(std::string text) {
	const auto isSpace = [](unsigned char c) {
		return c == ' ' || c == '\t' || c == '\r' || c == '\n';
	};
	while (!text.empty() && isSpace(text.front())) {
		text.erase(text.begin());
	}
	while (!text.empty() && isSpace(text.back())) {
		text.pop_back();
	}
	static constexpr const char *kPairs[][2] = {
		{ "`", "`" },
		{ "\"", "\"" },
		{ "'", "'" },
		{ "“", "”" },
		{ "「", "」" },
		{ "『", "』" },
	};
	for (auto &pair : kPairs) {
		const auto open = std::string(pair[0]);
		const auto close = std::string(pair[1]);
		if (text.size() >= open.size() + close.size()
			&& text.rfind(open, 0) == 0
			&& text.compare(
				text.size() - close.size(),
				close.size(),
				close) == 0) {
			return text.substr(
				open.size(),
				text.size() - open.size() - close.size());
		}
	}
	return text;
}

// Debug hook for the acceptance case "a timeout must not block the queue"
// (design doc, acceptance table #8): setting
// TELEGRAM_TRANSLATE_SEND_TEST_TIMEOUT=<ms> delays the first decode once, so
// a timeout can be produced deterministically without a real hang.
int64_t TestTimeoutOnceMs() {
	static const auto value = [] {
		const auto raw = std::getenv("TELEGRAM_TRANSLATE_SEND_TEST_TIMEOUT");
		return raw ? int64_t(std::atoll(raw)) : int64_t(0);
	}();
	static bool consumed = false;
	if (value > 0 && !consumed) {
		consumed = true;
		return value;
	}
	return 0;
}

struct Job {
	uint64_t generation = 0;
	TranslateParams params;
	std::function<void(Result)> done;
	std::shared_ptr<std::atomic<bool>> aborted;
};

} // namespace

struct Engine::Impl {
	EngineConfig config;

	std::mutex mutex;
	std::condition_variable cv;
	std::deque<Job> queue;
	bool shutdownRequested = false;
	bool unloadRequested = false;
	uint64_t nextGeneration = 1;

	std::shared_ptr<std::atomic<bool>> currentAborted;
	uint64_t currentGeneration = 0;

	std::thread worker;

	llama_model *model = nullptr;
	const llama_vocab *vocab = nullptr;
	int64_t lastLoadMs = 0;

	// Greedy by default: deterministic output (repeat sends give identical
	// text), quality on the M1 20-sentence set equal to or better than the
	// official sampling config (temp 0.7 / top_p 0.8 / top_k 20 / pen 1.05).
	static constexpr bool kGreedy = true;

	~Impl() {
		{
			std::lock_guard lock(mutex);
			shutdownRequested = true;
			if (currentAborted) {
				currentAborted->store(true);
			}
		}
		cv.notify_all();
		if (worker.joinable()) {
			worker.join();
		}
		if (model) {
			llama_model_free(model);
			model = nullptr;
		}
	}

	void fire(Job &job, Result result) {
		result.generation = job.generation;
		if (job.done) {
			job.done(std::move(result));
		}
	}

	void startWorker() {
		worker = std::thread([this] { workerLoop(); });
	}

	void workerLoop() {
		llama_backend_init();
		while (true) {
			Job job;
			{
				std::unique_lock lock(mutex);
				cv.wait(lock, [&] {
					return shutdownRequested || unloadRequested
						|| !queue.empty();
				});
				if (shutdownRequested) {
					return;
				}
				if (unloadRequested) {
					unloadRequested = false;
					if (model) {
						llama_model_free(model);
						model = nullptr;
						vocab = nullptr;
					}
					continue;
				}
				job = std::move(queue.front());
				queue.pop_front();
				if (job.aborted->load()) {
					Result result;
					result.aborted = true;
					fire(job, result);
					continue;
				}
				currentAborted = job.aborted;
				currentGeneration = job.generation;
			}

			auto result = runJob(job);
			{
				std::lock_guard lock(mutex);
				currentAborted.reset();
				currentGeneration = 0;
			}
			fire(job, std::move(result));
		}
	}

	[[nodiscard]] Result runJob(const Job &job) {
		Result result;
		result.aborted = job.aborted->load();
		if (result.aborted) {
			return result;
		}
		const auto testDelay = TestTimeoutOnceMs();
		if (testDelay > 0) {
			std::this_thread::sleep_for(
				std::chrono::milliseconds(testDelay));
		}
		if (!loadModel()) {
			result.modelMissing = !std::filesystem::exists(config.modelPath);
			result.error = result.modelMissing
				? "model-file-missing"
				: "model-load-failed";
			return result;
		}
		result.loadMs = lastLoadMs;

		const auto prompt = BuildPrompt(
			job.params.text,
			job.params.sourceLang,
			job.params.targetLang);

		const auto tokenizeStarted = Clock::now();
		const int nPrompt = -llama_tokenize(
			vocab,
			prompt.data(),
			int32_t(prompt.size()),
			nullptr,
			0,
			false, // the markup itself starts with the bos-like special token
			true);
		if (nPrompt <= 0) {
			result.error = "tokenize-failed";
			return result;
		}
		auto tokens = std::vector<llama_token>{};
		tokens.resize(size_t(nPrompt));
		if (llama_tokenize(
				vocab,
				prompt.data(),
				int32_t(prompt.size()),
				tokens.data(),
				int32_t(tokens.size()),
				false,
				true) < 0) {
			result.error = "tokenize-failed";
			return result;
		}
		result.promptMs = MillisSince(tokenizeStarted);
		result.promptTokens = nPrompt;

		llama_context_params ctxParams = llama_context_default_params();
		ctxParams.n_ctx = uint32_t(std::max(
			config.contextTokens,
			nPrompt + job.params.maxOutputTokens + 1));
		ctxParams.n_batch = uint32_t(nPrompt);
		ctxParams.n_threads = threadCount();
		ctxParams.n_threads_batch = threadCount();
		auto *ctx = llama_init_from_model(model, ctxParams);
		if (!ctx) {
			result.error = "context-failed";
			return result;
		}
		// Lets the service-level timeout interrupt a stuck decode.
		llama_set_abort_callback(ctx, &AbortCallback, job.aborted.get());

		auto *smpl = llama_sampler_chain_init(
			llama_sampler_chain_default_params());
		if (kGreedy) {
			llama_sampler_chain_add(smpl, llama_sampler_init_greedy());
		} else {
			// Official Hy-MT generation config: repetition_penalty 1.05
			// (last 64 tokens), top_k 20, top_p 0.8, temp 0.7.
			llama_sampler_chain_add(smpl,
				llama_sampler_init_penalties(
					int32_t(llama_vocab_n_tokens(vocab)),
					64,
					1.05f,
					0.f,
					0.f));
			llama_sampler_chain_add(smpl, llama_sampler_init_top_k(20));
			llama_sampler_chain_add(smpl, llama_sampler_init_top_p(0.8f, 1));
			llama_sampler_chain_add(smpl, llama_sampler_init_temp(0.7f));
			llama_sampler_chain_add(smpl, llama_sampler_init_dist(
				LLAMA_DEFAULT_SEED));
		}

		auto *batch = llama_batch_ext_init(ctx);
		const auto decodeStarted = Clock::now();

		// Prompt batch: positions 0..n-1, logits only for the last token.
		// llama_batch_ext_set_pos() copies the value immediately, matching
		// llama.cpp examples/simple/simple.cpp.
		for (int32_t i = 0; i < nPrompt; ++i) {
			const int32_t index = llama_batch_ext_add_token(
				batch, 0, tokens[i]);
			llama_pos pos = i;
			llama_batch_ext_set_pos(batch, index, &pos);
		}
		llama_batch_ext_set_output_logits(batch, nPrompt - 1, true);

		std::string output;
		int nPos = 0;
		int nTokensInBatch = nPrompt;
		int decoded = 0;
		while (nPos + nTokensInBatch < nPrompt + job.params.maxOutputTokens) {
			if (llama_process(ctx, LLAMA_PROCESS_TYPE_DECODE, batch)) {
				// A cancel/timeout surfaces here as a decode error - report
				// it as aborted (not as an engine failure) when the flag
				// is set.
				result.outputTokens = decoded;
				result.decodeMs = MillisSince(decodeStarted);
				llama_batch_ext_free(batch);
				llama_sampler_free(smpl);
				llama_free(ctx);
				if (job.aborted->load()) {
					result.aborted = true;
					result.error = "aborted";
				} else {
					result.error = "decode-failed";
				}
				return result;
			}
			nPos += nTokensInBatch;

			const auto token = llama_sampler_sample(smpl, ctx, -1);
			if (llama_vocab_is_eog(vocab, token)) {
				break;
			}
			char piece[256];
			const int n = llama_token_to_piece(
				vocab, token, piece, sizeof(piece), 0, true);
			if (n > 0) {
				output.append(piece, size_t(n));
			}

			llama_batch_ext_clear(batch);
			const int32_t index = llama_batch_ext_add_token(batch, 0, token);
			llama_pos pos = nPos;
			llama_batch_ext_set_pos(batch, index, &pos);
			llama_batch_ext_set_output_logits(batch, index, true);
			nTokensInBatch = 1;
			++decoded;
		}

		result.outputTokens = decoded;
		result.decodeMs = MillisSince(decodeStarted);
		result.tokensPerSec = result.decodeMs > 0
			? (1000.f * decoded / result.decodeMs)
			: 0.f;
		result.translation = CleanTranslation(std::move(output));
		result.ok = true;
		llama_batch_ext_free(batch);
		llama_sampler_free(smpl);
		llama_free(ctx);
		return result;
	}

	[[nodiscard]] bool loadModel() {
		if (model) {
			lastLoadMs = 0;
			return true;
		}
		if (!std::filesystem::exists(config.modelPath)) {
			return false;
		}
		const auto started = Clock::now();
		llama_model_params params = llama_model_default_params();
		params.n_gpu_layers = 0; // CPU only, by design
		model = llama_model_load_from_file(config.modelPath.c_str(), params);
		if (!model) {
			return false;
		}
		vocab = llama_model_get_vocab(model);
		lastLoadMs = MillisSince(started);
		return true;
	}

	[[nodiscard]] int threadCount() const {
		if (config.threads > 0) {
			return config.threads;
		}
		const auto hw = std::thread::hardware_concurrency();
		return int(std::clamp(hw ? hw - 4u : 4u, 2u, 16u));
	}

	static bool AbortCallback(void *data) {
		return static_cast<std::atomic<bool>*>(data)->load();
	}
};

std::unique_ptr<Engine> Engine::create(const EngineConfig &config) {
	auto engine = std::unique_ptr<Engine>(new Engine());
	engine->_impl = std::make_unique<Impl>();
	engine->_impl->config = config;
	engine->_impl->startWorker();
	return engine;
}

Engine::~Engine() = default;

uint64_t Engine::translate(
		const TranslateParams &params,
		std::function<void(Result)> done) {
	auto &impl = *_impl;
	uint64_t generation = 0;
	Job job;
	job.params = params;
	job.done = std::move(done);
	job.aborted = std::make_shared<std::atomic<bool>>(false);
	{
		std::lock_guard lock(impl.mutex);
		generation = impl.nextGeneration++;
		job.generation = generation;
		impl.queue.push_back(std::move(job));
	}
	impl.cv.notify_all();
	return generation;
}

void Engine::cancel(uint64_t generation) {
	auto &impl = *_impl;
	std::lock_guard lock(impl.mutex);
	for (auto i = impl.queue.begin(); i != impl.queue.end();) {
		if (i->generation == generation) {
			i->aborted->store(true);
			auto job = std::move(*i);
			i = impl.queue.erase(i);
			Result result;
			result.aborted = true;
			result.generation = generation;
			impl.fire(job, result);
		} else {
			++i;
		}
	}
	if (impl.currentGeneration == generation && impl.currentAborted) {
		impl.currentAborted->store(true);
	}
}

void Engine::reset() {
	auto &impl = *_impl;
	std::deque<Job> dropped;
	{
		std::lock_guard lock(impl.mutex);
		dropped = std::move(impl.queue);
		impl.queue.clear();
		if (impl.currentAborted) {
			impl.currentAborted->store(true);
		}
	}
	for (auto &job : dropped) {
		job.aborted->store(true);
		Result result;
		result.aborted = true;
		result.generation = job.generation;
		impl.fire(job, result);
	}
}

void Engine::unload() {
	auto &impl = *_impl;
	{
		std::lock_guard lock(impl.mutex);
		impl.unloadRequested = true;
	}
	impl.cv.notify_all();
}

bool Engine::loaded() const {
	std::lock_guard lock(_impl->mutex);
	return _impl->model != nullptr;
}

bool Engine::modelFileExists() const {
	return std::filesystem::exists(_impl->config.modelPath);
}

} // namespace Translate::Local
