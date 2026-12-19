/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

// Languages supported by the bundled offline translation model
// (Hy-MT3, see docs/translate-send-windows-design.md). The list mirrors the
// model card's language tags; `name` is the Chinese display name AND the
// target language name used in the model instruction (the model accepts
// Chinese language names in Chinese prompts).

#include <QString>
#include <vector>

namespace Translate {

struct LocalLanguage {
	QString code;
	QString name;
};

[[nodiscard]] inline const std::vector<LocalLanguage> &LocalLanguages() {
	static const auto kList = std::vector<LocalLanguage>{
		{ QStringLiteral("en"), QStringLiteral("英语") },
		{ QStringLiteral("zh"), QStringLiteral("中文（简体）") },
		{ QStringLiteral("ja"), QStringLiteral("日语") },
		{ QStringLiteral("ko"), QStringLiteral("韩语") },
		{ QStringLiteral("fr"), QStringLiteral("法语") },
		{ QStringLiteral("de"), QStringLiteral("德语") },
		{ QStringLiteral("es"), QStringLiteral("西班牙语") },
		{ QStringLiteral("pt"), QStringLiteral("葡萄牙语") },
		{ QStringLiteral("it"), QStringLiteral("意大利语") },
		{ QStringLiteral("ru"), QStringLiteral("俄语") },
		{ QStringLiteral("ar"), QStringLiteral("阿拉伯语") },
		{ QStringLiteral("th"), QStringLiteral("泰语") },
		{ QStringLiteral("vi"), QStringLiteral("越南语") },
		{ QStringLiteral("tr"), QStringLiteral("土耳其语") },
		{ QStringLiteral("ms"), QStringLiteral("马来语") },
		{ QStringLiteral("id"), QStringLiteral("印尼语") },
		{ QStringLiteral("tl"), QStringLiteral("菲律宾语") },
		{ QStringLiteral("hi"), QStringLiteral("印地语") },
		{ QStringLiteral("pl"), QStringLiteral("波兰语") },
		{ QStringLiteral("cs"), QStringLiteral("捷克语") },
		{ QStringLiteral("nl"), QStringLiteral("荷兰语") },
		{ QStringLiteral("km"), QStringLiteral("高棉语") },
		{ QStringLiteral("my"), QStringLiteral("缅甸语") },
		{ QStringLiteral("fa"), QStringLiteral("波斯语") },
		{ QStringLiteral("gu"), QStringLiteral("古吉拉特语") },
		{ QStringLiteral("ur"), QStringLiteral("乌尔都语") },
		{ QStringLiteral("te"), QStringLiteral("泰卢固语") },
		{ QStringLiteral("mr"), QStringLiteral("马拉地语") },
		{ QStringLiteral("he"), QStringLiteral("希伯来语") },
		{ QStringLiteral("bn"), QStringLiteral("孟加拉语") },
		{ QStringLiteral("ta"), QStringLiteral("泰米尔语") },
		{ QStringLiteral("uk"), QStringLiteral("乌克兰语") },
		{ QStringLiteral("bo"), QStringLiteral("藏语") },
		{ QStringLiteral("kk"), QStringLiteral("哈萨克语") },
		{ QStringLiteral("mn"), QStringLiteral("蒙古语") },
		{ QStringLiteral("ug"), QStringLiteral("维吾尔语") },
	};
	return kList;
}

// Empty code means "auto detect" -> empty name (omitted in the instruction).
[[nodiscard]] inline QString LocalLanguageName(const QString &code) {
	if (code.isEmpty() || code == QStringLiteral("auto")) {
		return QString();
	}
	for (const auto &language : LocalLanguages()) {
		if (language.code == code) {
			return language.name;
		}
	}
	return QString();
}

} // namespace Translate
