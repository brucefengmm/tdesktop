/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "platform/win/translate_provider_win.h"

#include "base/weak_ptr.h"
#include "translate/local_engine.h"
#include "translate/model_downloader.h"
#include "translate/translate_languages.h"
#include "translate/translate_send_service.h" // SharedLocalEngine()
#include "ui/text/text_entity.h"

#include <crl/crl_on_main.h>
#include <QtCore/QFile>

namespace Platform {
namespace {

// Hy-MT understands full language names in the instruction; the app works
// with two-letter codes (LanguageId). Empty result -> unsupported -> error.
[[nodiscard]] QString TargetLanguageName(const QString &code) {
	return ::Translate::LocalLanguageName(code.toLower());
}

class TranslateProvider final
: public Ui::TranslateProvider
, public base::has_weak_ptr {
public:
	[[nodiscard]] bool supportsMessageId() const override {
		return false;
	}

	void request(
			Ui::TranslateProviderRequest request,
			LanguageId to,
			Fn<void(Ui::TranslateProviderResult)> done) override {
		const auto fail = [&] {
			done(Ui::TranslateProviderResult{
				.error = Ui::TranslateProviderError::Unknown,
			});
		};
		const auto target = TargetLanguageName(to.twoLetterCode());
		if (request.text.text.isEmpty() || target.isEmpty()) {
			fail();
			return;
		}
		auto params = Local::TranslateParams{
			.text = request.text.text.toStdString(),
			.sourceLang = std::string(), // auto detect
			.targetLang = target.toStdString(),
		};
		const auto weak = base::make_weak(this);
		SharedLocalEngine()->translate(
			std::move(params),
			[weak, done](Local::Result result) mutable {
				// Engine callback (worker thread) -> main thread.
				crl::on_main(
					weak,
					[done, result = std::move(result)]() mutable {
						auto finalResult = Ui::TranslateProviderResult();
						if (result.ok && !result.translation.empty()) {
							finalResult.text = TextWithEntities{
								.text = QString::fromStdString(
									result.translation),
							};
						} else if (!result.ok && result.modelMissing) {
							finalResult.error = Ui::TranslateProviderError
								::LocalLanguagePackMissing;
						} else {
							finalResult.error = Ui::TranslateProviderError
								::Unknown;
						}
						done(std::move(finalResult));
					});
			});
	}
};

} // namespace

std::unique_ptr<Ui::TranslateProvider> CreateTranslateProvider() {
	return std::make_unique<TranslateProvider>();
}

bool IsTranslateProviderAvailable() {
	return QFile(ModelDownloader::filePath()).exists();
}

} // namespace Platform
