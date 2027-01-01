// The Effect Editor's thumbwheel control (lumenis/ui/thumbwheel.h).
#include "lumenis/ui/thumbwheel.h"

#include <QMouseEvent>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace lumenis::ui {

namespace {
// Pixels of drag for one step of the value.
constexpr int kPixelsPerStep = 2;
// Ridges on the visible half of the wheel.
constexpr int kRidges = 14;
} // namespace

ThumbWheel::ThumbWheel(QWidget* parent) : QSlider(Qt::Horizontal, parent) {
    setCursor(Qt::SizeHorCursor);
    setFocusPolicy(Qt::StrongFocus);
}

QSize ThumbWheel::sizeHint() const {
    return {120, 18};
}

void ThumbWheel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(1, 2, -1, -2);
    const QPalette& pal = palette();
    // The wheel's face, shaded as a cylinder: lighter in the middle.
    QLinearGradient face(r.topLeft(), r.topRight());
    const QColor base = pal.color(isEnabled() ? QPalette::Button : QPalette::Window);
    face.setColorAt(0.0, base.darker(170));
    face.setColorAt(0.5, base.lighter(115));
    face.setColorAt(1.0, base.darker(170));
    p.setPen(QPen(pal.color(QPalette::Mid), 1));
    p.setBrush(face);
    p.drawRoundedRect(r, 3, 3);
    // The ridges: evenly spaced round the wheel, seen closer together towards its edges; they move with the value.
    const double turn = static_cast<double>(value()) * 0.12;
    p.setPen(QPen(pal.color(QPalette::Dark), 1));
    const double cx = r.center().x();
    const double radius = r.width() / 2.0;
    for (int i = 0; i < 2 * kRidges; ++i) {
        const double angle = std::fmod(turn + i * std::numbers::pi / kRidges, 2.0 * std::numbers::pi);
        if (angle > std::numbers::pi) continue; // the back of the wheel
        const double x = cx - std::cos(angle) * radius;
        p.drawLine(QPointF(x, r.top() + 2), QPointF(x, r.bottom() - 2));
    }
    if (hasFocus()) {
        p.setPen(QPen(pal.color(QPalette::Highlight), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(-0.5, -0.5, 0.5, 0.5), 3, 3);
    }
}

void ThumbWheel::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QSlider::mousePressEvent(event);
        return;
    }
    pressX_ = event->position().toPoint().x();
    pressValue_ = value();
    setSliderDown(true);
    event->accept();
}

void ThumbWheel::mouseMoveEvent(QMouseEvent* event) {
    if (!isSliderDown()) {
        QSlider::mouseMoveEvent(event);
        return;
    }
    const int steps = (event->position().toPoint().x() - pressX_) / kPixelsPerStep;
    setValue(std::clamp(pressValue_ + steps * std::max(singleStep(), 1), minimum(), maximum()));
    update();
    event->accept();
}

void ThumbWheel::mouseReleaseEvent(QMouseEvent* event) {
    if (!isSliderDown()) {
        QSlider::mouseReleaseEvent(event);
        return;
    }
    setSliderDown(false); // emits sliderReleased
    update();
    event->accept();
}

} // namespace lumenis::ui
