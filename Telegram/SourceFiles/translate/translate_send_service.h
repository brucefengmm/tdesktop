/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/weak_ptr.h"
#include "base/timer.h"
#include "translate/local_engine.h"

#include <QtCore/QStringList>

#include <gsl/gsl>

class QString;

namespace Translate {

enum class SendFailure {
	None,
	// Model file is not on disk yet - the caller shows the download flow
	// and retries once after it completes (spec: language pack missing).
	ModelMissing,
	EngineError,
	Timeout,
};

struct SendResult {
	enum class Outcome {
		translated, // use .translation
		sendAsIs,   // pure emoji or non-Chinese text - send the original
		failed,     // input text is preserved, button becomes retryable
	} outcome = Outcome::failed;
	QString translation; // Outcome::translated only
	SendFailure failure = SendFailure::None;
};

// Orchestrates one A文 click: commit state is committed by the caller
// (ComposeControls), then translate() runs the spec pipeline:
// emoji extraction -> CJK hard rule -> local engine (15s timeout) ->
// emoji re-attach. Exactly one request in flight; the result callbacks
// fire on the main thread.
class SendService final : public base::has_weak_ptr {
public:
	explicit SendService(not_null<Local::Engine*> engine);
	~SendService();

	SendService(const SendService&) = delete;
	SendService &operator=(const SendService&) = delete;

	// Main thread. New calls are ignored while a request is in flight.
	void translate(const QString &text, Fn<void(SendResult)> done);

	// Abort everything in flight; subsequent requests start immediately
	// (the engine session is reset, so a hung request can't block them).
	void reset();

	[[nodiscard]] bool busy() const;

private:
	struct Extraction {
		QString text;
		QStringList emoji;
	};

	enum class State {
		idle,
		busy,
	};

	[[nodiscard]] static Extraction ExtractEmoji(const QString &text);
	[[nodiscard]] static bool HasCjkHan(const QString &text);

	void processResult(uint64_t generation, Local::Result result);
	void handleTimeout();

	not_null<Local::Engine*> _engine;
	base::Timer _timeoutTimer;
	Fn<void(SendResult)> _done;
	QStringList _emoji;
	uint64_t _generation = 0;
	State _state = State::idle;
};

// Process-wide offline engine (main thread only). Lazily created with the
// model path from ModelDownloader; shared by the A文 send service and the
// platform translate provider so the model is loaded only once.
[[nodiscard]] not_null<Local::Engine*> SharedLocalEngine();

} // namespace Translate
