/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "history/view/controls/history_view_compose_translate_button.h"

#include "ui/effects/ripple_animation.h"
#include "ui/painter.h"
#include "styles/style_chat_helpers.h"

#include <algorithm>
#include <cmath>

namespace HistoryView::Controls {
namespace {

constexpr auto kAppearDuration = crl::time(150);
constexpr auto kShakeDuration = crl::time(500);
constexpr auto kPi = 3.14159265358979323846;

} // namespace

ComposeTranslateButton::ComposeTranslateButton(
	QWidget *parent,
	const style::IconButton &st)
: Ui::RippleButton(parent, st.ripple)
, _st(st) {
	resize(_st.width, _st.height);
	setCursor(style::cur_pointer);

	shownValue(
	) | rpl::on_next([=](bool shown) {
		if (shown) {
			_shown.start([=] { update(); }, 0., 1., kAppearDuration);
		} else {
			_shown.stop();
		}
	}, lifetime());
}

void ComposeTranslateButton::shake() {
	_shake.start([=] { update(); }, 0., 1., kShakeDuration);
}

void ComposeTranslateButton::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);

	const auto over = isDown() || isOver();
	paintRipple(p, _st.rippleAreaPosition);

	const auto progress = _shown.value(1.);
	p.setOpacity(progress * (isDisabled() ? 0.4 : 1.));

	// Scale+fade from the center (spec 2: same feel as the send button
	// state change).
	const auto scale = 0.6 + 0.4 * progress;
	p.translate(width() / 2., height() / 2.);
	p.scale(scale, scale);
	p.translate(-width() / 2., -height() / 2.);

	const auto shake = _shake.value(1.);
	if (_shake.animating()) {
		p.translate(
			std::sin(shake * 6 * kPi) * st::historyTranslateSendShake
				* (1. - shake),
			0.);
	}

	// Accent circle, same color as the send button.
	p.setPen(Qt::NoPen);
	p.setBrush(st::windowBgActive);
	const auto side = std::min(width(), height());
	p.drawEllipse(QRectF(
		(width() - side) / 2.,
		(height() - side) / 2.,
		side,
		side));

	// White A文 glyphs.
	p.setPen(st::windowFgActive);
	p.setFont(st::semiboldFont);
	p.drawText(rect(), Qt::AlignCenter, QString::fromUtf8("A文"));
}

QImage ComposeTranslateButton::prepareRippleMask() const {
	return Ui::RippleAnimation::EllipseMask(
		QSize(_st.rippleAreaSize, _st.rippleAreaSize));
}

QPoint ComposeTranslateButton::prepareRippleStartPosition() const {
	const auto result = mapFromGlobal(QCursor::pos()) - _st.rippleAreaPosition;
	const auto rect = QRect(0, 0, _st.rippleAreaSize, _st.rippleAreaSize);
	return rect.contains(result)
		? result
		: DisabledRippleStartPosition();
}

} // namespace HistoryView::Controls
