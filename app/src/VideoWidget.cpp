#include "VideoWidget.h"

#include <QMetaObject>
#include <QMouseEvent>
#include <QPainter>
#include <algorithm>
#include <cstring>

#include "OsdOverlay.h"

VideoWidget::VideoWidget(QWidget* parent)
    : QWidget(parent)
    , m_osd(new OsdOverlay(this))
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMouseTracking(true);
    setMinimumSize(200, 160);
    m_osd->setGeometry(rect());
}

void VideoWidget::resizeEvent(QResizeEvent*)
{
    m_osd->setGeometry(rect());
}

void VideoWidget::submitFrame(const QImage& frame, double aspectRatio)
{
    if (m_back.size() != frame.size() || m_back.format() != frame.format())
        m_back = QImage(frame.size(), frame.format());
    const qsizetype rowBytes = std::min(m_back.bytesPerLine(), frame.bytesPerLine());
    for (int y = 0; y < frame.height(); ++y)
        std::memcpy(m_back.scanLine(y), frame.constScanLine(y), static_cast<size_t>(rowBytes));

    bool schedule = false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        std::swap(m_back, m_ready);
        m_readyAspect = aspectRatio;
        schedule = !m_updateQueued;
        m_updateQueued = true;
    }
    if (schedule)
        QMetaObject::invokeMethod(this, &VideoWidget::takeReadyFrame, Qt::QueuedConnection);
}

void VideoWidget::takeReadyFrame()
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        std::swap(m_ready, m_front);
        m_aspectRatio = m_readyAspect;
        m_updateQueued = false;
    }
    update();
}

void VideoWidget::clear()
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_ready = QImage();
    }
    m_front = QImage();
    update();
}

void VideoWidget::setDisplay(const DisplayOptions& options, bool smooth)
{
    m_options = options;
    m_smooth = smooth;
    update();
}

void VideoWidget::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), Qt::black);
    if (m_front.isNull())
        return;
    painter.setRenderHint(QPainter::SmoothPixmapTransform, m_smooth);
    painter.drawImage(displayRect(size(), m_front.size(), m_aspectRatio, m_options), m_front);
}

bool VideoWidget::screenPosition(const QPoint& widgetPos, QPoint* screen) const
{
    if (m_front.isNull())
        return false;
    const QRect shown = displayRect(size(), m_front.size(), m_aspectRatio, m_options);
    if (shown.isEmpty() || !shown.contains(widgetPos))
        return false;
    const int x = (widgetPos.x() - shown.x()) * m_front.width() / shown.width();
    const int y = (widgetPos.y() - shown.y()) * m_front.height() / shown.height();
    *screen = QPoint(std::clamp(x, 0, m_front.width() - 1), std::clamp(y, 0, m_front.height() - 1));
    return true;
}

void VideoWidget::mousePressEvent(QMouseEvent* event)
{
    QPoint screen;
    if (event->button() == Qt::LeftButton && screenPosition(event->position().toPoint(), &screen)) {
        m_stylusDown = true;
        emit stylusChanged(screen.x(), screen.y(), true);
    }
}

void VideoWidget::mouseMoveEvent(QMouseEvent* event)
{
    QPoint screen;
    const bool over = screenPosition(event->position().toPoint(), &screen);
    if (over)
        emit pointerMoved(screen.x(), screen.y());
    else
        emit pointerLeft();
    // Dragging keeps the stylus down, even over the edge of the picture (it clamps to the last cell).
    if (m_stylusDown && (event->buttons() & Qt::LeftButton)) {
        if (!over && !m_front.isNull()) {
            const QRect shown = displayRect(size(), m_front.size(), m_aspectRatio, m_options);
            const QPoint clamped(std::clamp(event->position().toPoint().x(), shown.left(), shown.right()),
                                 std::clamp(event->position().toPoint().y(), shown.top(), shown.bottom()));
            screenPosition(clamped, &screen);
        }
        emit stylusChanged(screen.x(), screen.y(), true);
    }
}

void VideoWidget::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton || !m_stylusDown)
        return;
    m_stylusDown = false;
    emit stylusChanged(0, 0, false);
}

void VideoWidget::leaveEvent(QEvent*)
{
    emit pointerLeft();
}
