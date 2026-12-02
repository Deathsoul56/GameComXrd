#pragma once

#include <QPointF>
#include <QRectF>
#include <QWidget>
#include <array>
#include <vector>

#include "PadButton.h"

// A drawing of the Game.com controls: the d-pad on the left, the four round buttons A B C D on the right and the
// Menu, Sound, Pause and Power buttons below the screen. Buttons shown as pressed light up, and clicking one asks for
// its binding row to be selected.
class ControllerDiagram : public QWidget {
    Q_OBJECT
public:
    explicit ControllerDiagram(QWidget* parent = nullptr);

    // The buttons shown as pressed.
    void setPressed(const std::array<bool, kPadButtonCount>& pressed);
    // Where the button is drawn, in widget coordinates; the Turbo entries have no place.
    QPointF buttonPosition(PadButton button) const;
    bool isPressed(PadButton button) const { return m_pressed[static_cast<std::size_t>(button)]; }

    QSize minimumSizeHint() const override { return {420, 200}; }
    QSize sizeHint() const override { return {600, 280}; }

signals:
    void buttonClicked(PadButton button);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    enum class Shape { Arm, Round, Pill };

    struct Control {
        PadButton button;
        Shape shape;
        double x; // centre, as a fraction of the drawing's width
        double y; // centre, as a fraction of its height
        double halfWidth; // as fractions of the height, so that the round ones stay round
        double halfHeight;
        const char* text;
    };

    static const std::vector<Control>& controls();
    QRectF bodyRect() const;
    QRectF controlRect(const Control& control, const QRectF& body) const;

    std::array<bool, kPadButtonCount> m_pressed{};
};
