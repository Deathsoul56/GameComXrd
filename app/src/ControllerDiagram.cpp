#include "ControllerDiagram.h"

#include <QMouseEvent>
#include <QPainter>
#include <QRadialGradient>
#include <cmath>

namespace {

constexpr double kMargin = 10.0;
constexpr double kAspect = 600.0 / 280.0;

}

ControllerDiagram::ControllerDiagram(QWidget* parent)
    : QWidget(parent)
{
}

const std::vector<ControllerDiagram::Control>& ControllerDiagram::controls()
{
    static const std::vector<Control> list = {
        {PadButton::Up, Shape::Arm, 0.170, 0.24, 0.10, 0.10, "\u25B2"},
        {PadButton::Down, Shape::Arm, 0.170, 0.64, 0.10, 0.10, "\u25BC"},
        {PadButton::Left, Shape::Arm, 0.0767, 0.44, 0.10, 0.10, "\u25C0"},
        {PadButton::Right, Shape::Arm, 0.2633, 0.44, 0.10, 0.10, "\u25B6"},
        {PadButton::A, Shape::Round, 0.79, 0.30, 0.11, 0.11, "A"},
        {PadButton::B, Shape::Round, 0.91, 0.30, 0.11, 0.11, "B"},
        {PadButton::C, Shape::Round, 0.79, 0.58, 0.11, 0.11, "C"},
        {PadButton::D, Shape::Round, 0.91, 0.58, 0.11, 0.11, "D"},
        {PadButton::Menu, Shape::Pill, 0.305, 0.82, 0.105, 0.075, "Menu"},
        {PadButton::Sound, Shape::Pill, 0.435, 0.82, 0.105, 0.075, "Sound"},
        {PadButton::Pause, Shape::Pill, 0.565, 0.82, 0.105, 0.075, "Pause"},
        {PadButton::Power, Shape::Pill, 0.695, 0.82, 0.105, 0.075, "Power"},
    };
    return list;
}

void ControllerDiagram::setPressed(const std::array<bool, kPadButtonCount>& pressed)
{
    if (pressed == m_pressed)
        return;
    m_pressed = pressed;
    update();
}

QRectF ControllerDiagram::bodyRect() const
{
    double width = this->width() - kMargin * 2;
    double height = width / kAspect;
    if (height > this->height() - kMargin * 2) {
        height = this->height() - kMargin * 2;
        width = height * kAspect;
    }
    return {(this->width() - width) / 2, (this->height() - height) / 2, width, height};
}

QRectF ControllerDiagram::controlRect(const Control& control, const QRectF& body) const
{
    const QPointF centre(body.left() + body.width() * control.x, body.top() + body.height() * control.y);
    const double halfWidth = body.height() * control.halfWidth;
    const double halfHeight = body.height() * control.halfHeight;
    return {centre.x() - halfWidth, centre.y() - halfHeight, halfWidth * 2, halfHeight * 2};
}

QPointF ControllerDiagram::buttonPosition(PadButton button) const
{
    const QRectF body = bodyRect();
    for (const Control& control : controls())
        if (control.button == button)
            return controlRect(control, body).center();
    return {};
}

void ControllerDiagram::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    const QRectF body = bodyRect();
    const QColor text = palette().color(QPalette::WindowText);
    const QColor accent = palette().color(QPalette::Highlight);
    const double radius = body.height() * 0.12;

    painter.setPen(QPen(palette().color(QPalette::Mid), 2));
    painter.setBrush(palette().color(QPalette::Button));
    painter.drawRoundedRect(body, radius, radius);

    // The LCD, with the touch screen's frame.
    const QRectF screen(body.left() + body.width() * 0.32, body.top() + body.height() * 0.10, body.width() * 0.36, body.height() * 0.58);
    painter.setPen(QPen(palette().color(QPalette::Dark), 2));
    painter.setBrush(QColor("#8c9672"));
    painter.drawRoundedRect(screen, 6, 6);
    QFont font = painter.font();
    font.setPixelSize(std::max(9, static_cast<int>(body.height() * 0.06)));
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(QColor(0, 0, 0, 110));
    painter.drawText(screen, Qt::AlignCenter, "GAME.COM");

    // The cross behind the four arms.
    {
        const QRectF up = controlRect(controls()[0], body);
        const QRectF down = controlRect(controls()[1], body);
        const QRectF left = controlRect(controls()[2], body);
        const QRectF right = controlRect(controls()[3], body);
        painter.setPen(QPen(text, 1.2));
        painter.setBrush(palette().color(QPalette::Base));
        const QRectF vertical(up.left(), up.top(), up.width(), down.bottom() - up.top());
        const QRectF horizontal(left.left(), left.top(), right.right() - left.left(), left.height());
        painter.drawRoundedRect(vertical, 8, 8);
        painter.drawRoundedRect(horizontal, 8, 8);
        painter.setPen(Qt::NoPen);
        painter.drawRect(vertical.intersected(horizontal).adjusted(1, 1, -1, -1));
    }

    for (const Control& control : controls()) {
        const QRectF rect = controlRect(control, body);
        const bool pressed = m_pressed[static_cast<std::size_t>(control.button)];
        if (pressed) {
            const QPointF centre = rect.center();
            const double halo = std::max(rect.width(), rect.height()) * 0.9;
            QRadialGradient glow(centre, halo);
            glow.setColorAt(0.0, QColor(accent.red(), accent.green(), accent.blue(), 170));
            glow.setColorAt(1.0, QColor(accent.red(), accent.green(), accent.blue(), 0));
            painter.setPen(Qt::NoPen);
            painter.setBrush(glow);
            painter.drawEllipse(centre, halo, halo);
        }
        painter.setPen(QPen(pressed ? QColor(255, 255, 255, 235) : text, pressed ? 2.5 : 1.2));
        painter.setBrush(pressed ? accent : palette().color(QPalette::Base));
        switch (control.shape) {
        case Shape::Round: painter.drawEllipse(rect); break;
        case Shape::Pill: painter.drawRoundedRect(rect, rect.height() / 2, rect.height() / 2); break;
        case Shape::Arm:
            // The arm lights up as a smaller square inside the cross.
            if (pressed)
                painter.drawRoundedRect(rect.adjusted(3, 3, -3, -3), 6, 6);
            break;
        }

        QFont labelFont = painter.font();
        labelFont.setBold(true);
        labelFont.setPixelSize(std::max(8, static_cast<int>(rect.height() * (control.shape == Shape::Pill ? 0.4 : control.shape == Shape::Arm ? 0.4 : 0.5))));
        painter.setFont(labelFont);
        painter.setPen(pressed ? palette().color(QPalette::HighlightedText) : text);
        painter.drawText(rect, Qt::AlignCenter, control.text);
    }
}

void ControllerDiagram::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    const QPointF position = event->position();
    const QRectF body = bodyRect();
    for (const Control& control : controls()) {
        const QRectF rect = controlRect(control, body);
        bool hit = false;
        if (control.shape == Shape::Round) {
            const QPointF delta = position - rect.center();
            hit = delta.x() * delta.x() + delta.y() * delta.y() <= rect.width() * rect.width() / 4;
        } else {
            hit = rect.contains(position);
        }
        if (hit) {
            emit buttonClicked(control.button);
            return;
        }
    }
    QWidget::mousePressEvent(event);
}
