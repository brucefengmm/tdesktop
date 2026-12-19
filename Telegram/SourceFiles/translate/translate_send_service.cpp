/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "translate/translate_send_service.h"

#include "base/algorithm.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "settings.h"
#include "translate/model_downloader.h"
#include "translate/translate_languages.h"
#include "ui/emoji_config.h"

#include <gsl/gsl>
#include <utility>

#include <gsl/gsl>
#include <utility>

#include <crl/crl_on_main.h>
#include <QtCore/QDateTime>
#include <QtCore/QFile>
#include <QtCore/QStringList>

namespace Translate {
namespace {

// Spec 4.7: errors only, hard file size limit.
constexpr auto kLogFileName = "translate_send_errors.log";
constexpr auto kLogFileLimit = 32 * 1024;
constexpr auto kTimeoutMs = crl::time(15 * 1000);

void LogFailure(SendFailure failure) {
	const auto category = [&] {
		switch (failure) {
		case SendFailure::ModelMissing: return u"model-missing"_q;
		case SendFailure::EngineError: return u"engine-error"_q;
		case SendFailure::Timeout: return u"timeout"_q;
		}
		return u"unknown"_q;
	}();
	auto file = QFile(cWorkingDir() + kLogFileName);
	if (!file.open(QIODevice::Append | QIODevice::Text)) {
		return;
	}
	if (file.size() > kLogFileLimit) {
		// Hard limit: clear and start over.
		file.resize(0);
	}
	auto line = QDateTime::currentDateTime().toString(Qt::ISODateWithMs)
		+ ' ' + category + '\n';
	file.write(line.toUtf8());
}

} // namespace

SendService::SendService(not_null<Local::Engine*> engine)
: _engine(engine)
, _timeoutTimer([=] { handleTimeout(); }) {
}

SendService::~SendService() {
	reset();
}

SendService::~SendService() {
	reset();
}

bool SendService::busy() const {
	return _state == State::busy;
}

void SendService::translate(const QString &text, Fn<void(SendResult)> done) {
	if (_state == State::busy) {
		// Anti double-send: the A文 button is disabled meanwhile, this is
		// just the belt to the suspenders.
		return;
	}
	const auto extraction = ExtractEmoji(text);
	const auto pure = extraction.text.trimmed();
	if (pure.isEmpty()) {
		// Pure emoji (or empty input): send as is, never translate (spec 3.2).
		done({ .outcome = SendResult::Outcome::sendAsIs });
		return;
	}
	auto &settings = Core::App().settings();
	const auto from = settings.translateSendFrom(); // empty = auto detect
	const auto to = settings.translateSendTo().isEmpty()
		? u"en"_q
		: settings.translateSendTo();
	const auto fromName = LocalLanguageName(from);
	const auto toName = LocalLanguageName(to);
	const auto target = toName.isEmpty() ? u"English"_q : toName;
	if (fromName.isEmpty() && !HasCjkHan(pure)) {
		// Auto source (spec 4.3 hard rule): translate only CJK text -
		// English or any non-CJK input is sent as is.
		done({ .outcome = SendResult::Outcome::sendAsIs });
		return;
	} else if (!_engine->modelFileExists()) {
		// Expected on the first run - the caller starts the download flow
		// and retries once after the model is in place (spec 3.4).
		done({ .outcome = SendResult::Outcome::failed,
			.failure = SendFailure::ModelMissing });
		return;
	}

	_state = State::busy;
	_emoji = extraction.emoji;
	_done = std::move(done);

	const auto weak = base::make_weak(this);
	_generation = _engine->translate(
		{
			.text = pure.toStdString(),
			.sourceLang = fromName.toStdString(),
			.targetLang = target.toStdString(),
		},
		[weak](Local::Result result) mutable {
			// Engine callback (worker thread) -> main thread. The weak
			// guard skips the post when the service is already gone.
			crl::on_main(
				weak,
				[this,
					generation = result.generation,
					result = std::move(result)]() mutable {
					processResult(generation, std::move(result));
				});
		});
	_timeoutTimer.callOnce(kTimeoutMs);
}

void SendService::reset() {
	if (_state != State::busy) {
		return;
	}
	_state = State::idle;
	_timeoutTimer.cancel();
	base::take(_done);
	const auto generation = _generation;
	_engine->cancel(generation);
	_engine->reset();
}

void SendService::processResult(uint64_t generation, Local::Result result) {
	if (_state != State::busy || generation != _generation) {
		// Stale: timeout or reset() already handled this request.
		return;
	}
	_timeoutTimer.cancel();
	_state = State::idle;
	auto done = base::take(_done);
	if (result.aborted) {
		// reset() dropped this request - nobody is waiting for it.
		return;
	} else if (!result.ok) {
		const auto failure = result.modelMissing
			? SendFailure::ModelMissing
			: SendFailure::EngineError;
		LogFailure(failure);
		done({ .outcome = SendResult::Outcome::failed, .failure = failure });
		return;
	}
	auto translated = QString::fromStdString(result.translation);
	if (translated.trimmed().isEmpty()) {
		LogFailure(SendFailure::EngineError);
		done({ .outcome = SendResult::Outcome::failed,
			.failure = SendFailure::EngineError });
		return;
	}
	if (!_emoji.isEmpty()) {
		// Spec 4.2: emojis always go to the end of the translation,
		// space separated - positions inside the text are not preserved.
		translated += ' ' + _emoji.join(u' ');
	}
	done({ .outcome = SendResult::Outcome::translated, .translation = translated });
}

void SendService::handleTimeout() {
	if (_state != State::busy) {
		return;
	}
	// Spec 4.4: timeout == failure. Restore the button (fire done) right
	// away, then tear the hung request down and reset the engine session so
	// the very next request is not blocked behind a zombie.
	_state = State::idle;
	LogFailure(SendFailure::Timeout);
	if (auto done = base::take(_done)) {
		done({ .outcome = SendResult::Outcome::failed,
			.failure = SendFailure::Timeout });
	}
	const auto generation = _generation;
	_engine->cancel(generation);
	_engine->reset();
}

auto SendService::ExtractEmoji(const QString &text) -> Extraction {
	auto result = Extraction();
	result.text.reserve(text.size());
	const auto begin = text.constBegin();
	const auto end = begin + text.size();
	auto ch = begin;
	while (ch != end) {
		auto length = 0;
		if (const auto emoji = Ui::Emoji::Find(ch, end, &length)) {
			result.emoji.append(emoji->text());
			ch += length;
			continue;
		}
		result.text.append(*ch);
		++ch;
	}
	return result;
}

bool SendService::HasCjkHan(const QString &text) {
	// Spec 4.3 hard rule: any CJK Han character (U+3400-9FFF, U+F900-FAFF)
	// forces zh, no matter what a language detector would claim.
	for (const auto ch : text) {
		const auto u = ch.unicode();
		if ((u >= 0x3400 && u <= 0x9FFF) || (u >= 0xF900 && u <= 0xFAFF)) {
			return true;
		}
	}
	return false;
}

not_null<Local::Engine*> SharedLocalEngine() {
	static const auto engine = Local::Engine::create(
		{ .modelPath = ModelDownloader::filePath().toStdString() });
	return not_null(engine.get());
}

} // namespace Translate
