/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QCryptographicHash>
#include <QtCore/QFile>
#include <QtCore/QObject>
#include <QtCore/QPointer>

#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>

#include <base/weak_ptr.h>

#include <gsl/gsl>
#include <vector>

class QString;

namespace Translate {

// Downloads and verifies the offline translation model
// (Hy-MT3-1.8B Q4_K_M, Apache-2.0). Main thread only; downloads run through
// QNetworkAccessManager and are resumable across runs and across sources.
// The confirmation dialog lives with the compose UI (M4); this class only
// transports and verifies bytes.
class ModelDownloader final : public QObject {
public:
	enum class State {
		missing,
		downloading,
		ready,
	};
	enum class Error {
		none,
		cancelled,
		network,
		hashMismatch,
	};
	struct Progress {
		qint64 got = 0;
		qint64 total = 0;
	};

	explicit ModelDownloader(not_null<QObject*> parent);

	[[nodiscard]] static QString fileName();
	// tdata/translatemodels/ - user data, survives updates, safe to clear.
	[[nodiscard]] static QString directory();
	[[nodiscard]] static QString filePath();
	[[nodiscard]] static qint64 expectedSize();

	[[nodiscard]] State state() const;
	[[nodiscard]] bool busy() const;

	using Done = Fn<void(Error)>;
	using ProgressFn = Fn<void(Progress)>;

	// Resumes the existing .part if present, walks the source list,
	// verifies sha256 and renames into place. `done` fires exactly once.
	void start(ProgressFn progress, Done done);
	void cancel();

private:
	void requestNextBytes();
	void finish(Error error);

	std::unique_ptr<QNetworkAccessManager> _manager;
	QPointer<QNetworkReply> _reply;
	QFile _part;
	QString _partPath;
	qint64 _got = 0;
	int _sourceIndex = 0;
	bool _downloading = false;
	bool _resumed = false;
	bool _truncatedForFullResponse = false;
	ProgressFn _progress;
	Done _done;

};

} // namespace Translate
