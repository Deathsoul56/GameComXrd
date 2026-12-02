#pragma once

#include <QImage>
#include <QWidget>
#include <mutex>

#include "DisplayLayout.h"

class OsdOverlay;

class VideoWidget : public QWidget {
    Q_OBJECT
public:
    explicit VideoWidget(QWidget* parent = nullptr);

    // Safe to call from any thread. The image is copied before the call returns.
    void submitFrame(const QImage& frame, double aspectRatio);
    void clear();
    void setDisplay(const DisplayOptions& options, bool smooth);

    OsdOverlay* osd() const { return m_osd; }
    // The last frame the console produced (null before the first one). GUI thread only.
    QImage currentFrame() const { return m_front; }
    // Pointer position on the 200x160 screen, if it is over the picture.
    bool screenPosition(const QPoint& widgetPos, QPoint* screen) const;

signals:
    // The stylus: pressed or dragged (down) and lifted, in screen pixels.
    void stylusChanged(int x, int y, bool down);
    // The pointer moved over the picture, or left it.
    void pointerMoved(int x, int y);
    void pointerLeft();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    void takeReadyFrame();

    // Three buffers rotate so the emulation thread and the GUI thread never share one:
    // m_back is written by the producer, m_ready is handed over under the mutex, m_front is painted.
    QImage m_back;
    QImage m_ready;
    QImage m_front;
    double m_readyAspect = 5.0 / 4.0;
    double m_aspectRatio = 5.0 / 4.0;
    DisplayOptions m_options;
    bool m_smooth = false;
    bool m_updateQueued = false;
    bool m_stylusDown = false;
    std::mutex m_mutex;
    OsdOverlay* m_osd;
};
