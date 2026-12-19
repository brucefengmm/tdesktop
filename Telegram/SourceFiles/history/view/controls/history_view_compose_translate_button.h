/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "ui/widgets/buttons.h"

namespace HistoryView::Controls {

// The A文 button next to the send button (translate-and-send).
// Spec: same circle as the send button, accent fill, white A文 text,
// scale+fade appear animation, dimmed+disabled while busy, shake on failure.
// The glyphs are painted, no icon asset is used.
class ComposeTranslateButton final : public Ui::RippleButton {
public:
	ComposeTranslateButton(QWidget *parent, const style::IconButton &st);

	// Failure feedback (spec 2: shake).
	void shake();

protected:
	void paintEvent(QPaintEvent *e) override;
	QImage prepareRippleMask() const override;
	QPoint prepareRippleStartPosition() const override;

private:
	const style::IconButton &_st;
	Ui::Animations::Simple _shown;
	Ui::Animations::Simple _shake;

};

} // namespace HistoryView::Controls
