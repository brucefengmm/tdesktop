/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "translate/model_downloader.h"

#include "base/algorithm.h"
#include "settings.h"

#include <algorithm>
#include <QtCore/QDir>
#include <QtCore/QUrl>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkRequest>

#include <vector>

namespace Translate {
namespace {

// Model manifest (see m1-engine/README.md for provenance and license).
// Model: Tencent Hy-MT3-1.8B, quantization Q4_K_M, Apache-2.0.
constexpr auto kModelFileName = u"Hy-MT3-1.8B-Q4_K_M.gguf"_q;
constexpr auto kModelSha256Hex = "bae6e591103654ff43ef0de7d1492f6e6df1f955505f6bb2cc52e86fc399a942";
constexpr auto kModelSize = 1348432160;
constexpr auto kModelSubDirectory = u"tdata/translatemodels/"_q;
constexpr auto kTransferTimeoutMs = 60 * 1000;
constexpr auto kChunkSize = 1 << 20;

// Free public sources, tried in order; the .part file is resumed across
// sources. When the feature ships through a repository with GitHub Releases,
// add that URL as the first entry (most reliable in restricted networks).
const QStringList &ModelSources() {
	static const auto result = QStringList{
		u"https://huggingface.co/tencent/Hy-MT3-1.8B-GGUF/resolve/main/Hy-MT3-1.8B-Q4_K_M.gguf"_q,
		u"https://hf-mirror.com/tencent/Hy-MT3-1.8B-GGUF/resolve/main/Hy-MT3-1.8B-Q4_K_M.gguf"_q,
	};
	return result;
}

[[nodiscard]] QByteArray HashFilePart(const QString &path, qint64 limit) {
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly)) {
		return QByteArray();
	}
	auto verifier = QCryptographicHash(QCryptographicHash::Sha256);
	auto buffer = std::vector<char>(size_t(kChunkSize));
	qint64 total = 0;
	while (total < limit) {
		const auto want = std::min<qint64>(buffer.size(), limit - total);
		const auto read = file.read(buffer.data(), want);
		if (read <= 0) {
			break;
		}
		verifier.addData(buffer.data(), int(read));
		total += read;
	}
	file.close();
	return (total == limit) ? verifier.result() : QByteArray();
}

} // namespace

ModelDownloader::ModelDownloader(not_null<QObject*> parent)
: QObject(parent)
, _manager(std::make_unique<QNetworkAccessManager>())
, _hash(QCryptographicHash::Sha256) {
}

QString ModelDownloader::fileName() {
	return kModelFileName;
}

QString ModelDownloader::directory() {
	return cWorkingDir() + kModelSubDirectory;
}

QString ModelDownloader::filePath() {
	return directory() + kModelFileName;
}

qint64 ModelDownloader::expectedSize() {
	return kModelSize;
}

auto ModelDownloader::state() const -> State {
	if (_downloading) {
		return State::downloading;
	}
	const auto file = QFile(filePath());
	return (file.exists() && file.size() == expectedSize())
		? State::ready
		: State::missing;
}

bool ModelDownloader::busy() const {
	return _downloading;
}

void ModelDownloader::start(ProgressFn progress, Done done) {
	if (_downloading) {
		return;
	}
	QDir().mkpath(directory());
	_partPath = filePath() + u".part"_q;
	_part.setFileName(_partPath);
	_progress = std::move(progress);
	_done = std::move(done);
	_sourceIndex = 0;
	_got = 0;
	_truncatedForFullResponse = false;

	if (_part.exists()
		&& (_part.size() < 0 || _part.size() >= expectedSize())) {
		// A full-size part is only trusted after verification below; a
		// zero-byte or broken part is not worth resuming.
		_part.remove();
	}
	_resumed = false;
	if (_part.exists()) {
		// Resume: keep the bytes, they are verified when complete.
		auto existing = QFile(_partPath);
		if (!existing.open(QIODevice::ReadOnly)) {
			finish(Error::network);
			return;
		}
		auto buffer = std::vector<char>(size_t(kChunkSize));
		while (true) {
			const auto read = existing.read(buffer.data(), buffer.size());
			if (read <= 0) {
				break;
			}
			_got += read;
		}
		existing.close();
		if (_got != _part.size()) {
			_part.remove();
			_got = 0;
		} else {
			_resumed = true;
		}
	}
	if (!_part.open(QIODevice::WriteOnly | QIODevice::Append)) {
		finish(Error::network);
		return;
	}
	_downloading = true;
	if (_progress) {
		_progress({ .got = _got, .total = expectedSize() });
	}
	requestNextBytes();
}

void ModelDownloader::requestNextBytes() {
	if (_sourceIndex >= ModelSources().size()) {
		// Every source failed - keep the part for the next attempt.
		finish(Error::network);
		return;
	}
	auto request = QNetworkRequest(QUrl(ModelSources()[_sourceIndex]));
	if (_got > 0) {
		request.setRawHeader(
			"Range",
			("bytes=" + std::to_string(_got) + "-").c_str());
	}
	request.setTransferTimeout(kTransferTimeoutMs);

	auto *reply = _manager->get(request);
	_reply = reply;

	QObject::connect(reply, &QNetworkReply::readyRead, [=] {
		if (!_reply || !_downloading) {
			return;
		}
		// A server that ignores the Range header answers 200 with the full
		// file; everything already in the part would then be garbage in
		// front of it, so restart the write at zero in that case.
		const auto code = _reply->attribute(
			QNetworkRequest::HttpStatusCodeAttribute).toInt();
		if (_resumed
			&& !_truncatedForFullResponse
			&& code == 200
			&& _reply->isReadable()) {
			_truncatedForFullResponse = true;
			_part.close();
			if (_part.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
				_got = 0;
				_hash.reset();
			}
		}
		while (_reply->bytesAvailable() > 0) {
			const auto chunk = _reply->read(kChunkSize);
			if (chunk.isEmpty()) {
				break;
			}
			_part.write(chunk);
			_got += chunk.size();
		}
		if (_progress) {
			_progress({ .got = _got, .total = expectedSize() });
		}
	});
	QObject::connect(reply, &QNetworkReply::finished, [=] {
		const auto guardedReply = base::take(_reply);
		if (!_downloading) {
			// cancel() owns the outcome in this case.
			if (guardedReply) {
				guardedReply->deleteLater();
			}
			return;
		}
		if (!guardedReply
			|| guardedReply->error() != QNetworkReply::NoError) {
			if (guardedReply) {
				guardedReply->deleteLater();
			}
			++_sourceIndex;
			// Bytes that did arrive stay in the part - the next source
			// resumes right from there.
			requestNextBytes();
			return;
		}
		guardedReply->deleteLater();
		_part.close();

		const auto complete = HashFilePart(_partPath, expectedSize());
		if (complete.isEmpty()
			|| QString::fromLatin1(complete.toHex()) != kModelSha256Hex) {
			// Wrong size or corrupted bytes - never trust this part again.
			QFile::remove(_partPath);
			finish(Error::hashMismatch);
			return;
		}
		if (QFile::exists(filePath())) {
			QFile::remove(filePath());
		}
		if (!QFile::rename(_partPath, filePath())) {
			finish(Error::network);
			return;
		}
		finish(Error::none);
	});
}

void ModelDownloader::cancel() {
	if (!_downloading) {
		return;
	}
	_downloading = false;
	if (const auto reply = base::take(_reply)) {
		reply->abort(); // the finished handler sees _downloading == false
		reply->deleteLater();
	}
	_part.close();
	finish(Error::cancelled);
}

void ModelDownloader::finish(Error error) {
	_downloading = false;
	auto done = base::take(_done);
	base::take(_progress);
	if (done) {
		done(error);
	}
}

} // namespace Translate
