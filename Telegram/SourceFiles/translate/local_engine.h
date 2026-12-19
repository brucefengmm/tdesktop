/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

// Offline translation engine for the A文 translate-and-send button
// (see docs/translate-send-windows-design.md). Qt-free on purpose: it is
// the exact code validated by the M1 smoke harness (m1-engine/), kept as a
// self-contained C++17 unit so it can be tested without the app.
//
// Threading: one dedicated worker thread performs model loads and decodes.
// Requests are queued and executed one at a time (single in-flight). All
// callbacks fire on the worker thread; the caller marshals them (see
// Translate::SendService).

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace Translate::Local {

struct EngineConfig {
	std::string modelPath;
	// 0 = auto: hardware_concurrency - 4, clamped to [2, 16].
	int threads = 0;
	int contextTokens = 2048;
};

struct TranslateParams {
	std::string text;
	std::string sourceLang = "中文";
	std::string targetLang = "English";
	int maxOutputTokens = 256;
};

struct Result {
	uint64_t generation = 0;
	// True when a translation was produced (possibly empty string on
	// degenerate output - the caller decides whether that counts as failure).
	bool ok = false;
	// Cancelled via cancel()/reset()/unload()/shutdown(), or superseded.
	bool aborted = false;
	// Model file does not exist on disk -> triggers the download flow.
	bool modelMissing = false;
	std::string error;
	std::string translation;
	int promptTokens = 0;
	int outputTokens = 0;
	int64_t loadMs = 0; // time spent loading the model for this request
	int64_t promptMs = 0;
	int64_t decodeMs = 0;
	float tokensPerSec = 0.f;
};

// One model instance per process. The model file is loaded lazily on the
// first request and can be released with unload().
class Engine final {
public:
	static std::unique_ptr<Engine> create(const EngineConfig &config);
	~Engine();

	Engine(const Engine&) = delete;
	Engine &operator=(const Engine&) = delete;

	// Returns the generation id of this request.
	uint64_t translate(
		const TranslateParams &params,
		std::function<void(Result)> done);

	// Abort a queued or running request. Its callback fires with
	// aborted = true (immediately for queued, after the current decode
	// step for running).
	void cancel(uint64_t generation);

	// Abort everything queued and running; the engine stays loaded.
	// This is the spec's reset(): a hung request must never block the
	// queue for the requests after it.
	void reset();

	// Release model memory; the next translate() reloads lazily.
	void unload();

	[[nodiscard]] bool loaded() const;
	[[nodiscard]] bool modelFileExists() const;

private:
	Engine() = default;
	struct Impl;
	std::unique_ptr<Impl> _impl;
};

} // namespace Translate::Local
