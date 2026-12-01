#include "video_pane.h"

#include <QEvent>
#include <QContextMenuEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QResizeEvent>
#include <QStyle>

class VideoSurface final : public QWidget {
public:
    explicit VideoSurface(QWidget *parent = nullptr) : QWidget(parent) {}

    void setFrame(const QImage &frame)
    {
        frame_ = frame;
        update();
    }

    void clearFrame()
    {
        frame_ = {};
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), Qt::black);
        if (frame_.isNull()) return;
        painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
        painter.drawImage(rect(), frame_);
    }

private:
    QImage frame_;
};

VideoPane::VideoPane(int channel, QWidget *parent)
    : QFrame(parent), channel_(channel)
{
    setObjectName("videoPane");
    setFrameShape(QFrame::NoFrame);
    setMinimumSize(320, 180);

    surface_ = new VideoSurface(this);
    surface_->setObjectName("videoSurface");
    surface_->setAttribute(Qt::WA_OpaquePaintEvent, false);
    surface_->setAutoFillBackground(true);
    QPalette surfacePalette = surface_->palette();
    surfacePalette.setColor(QPalette::Window, Qt::black);
    surface_->setPalette(surfacePalette);
    surface_->installEventFilter(this);

    overlay_ = new QLabel(QStringLiteral("通道 %1\n等待连接").arg(channel_), this);
    overlay_->setObjectName("videoOverlay");
    overlay_->setAlignment(Qt::AlignCenter);
    overlay_->setAttribute(Qt::WA_TransparentForMouseEvents);
    overlay_->raise();
}

void VideoPane::setChannel(int channel)
{
    if (channel_ == channel) return;
    channel_ = channel;
    clearVideoFrame();
    setOverlayText(QStringLiteral("通道 %1\n等待连接").arg(channel_));
}

bool VideoPane::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == surface_ && event->type() == QEvent::MouseButtonPress) {
        Q_EMIT selected(this);
    }
    if (watched == surface_ && event->type() == QEvent::MouseButtonDblClick) {
        Q_EMIT selected(this);
        Q_EMIT doubleClicked(this);
        return true;
    }
    if (watched == surface_ && event->type() == QEvent::ContextMenu) {
        const auto *contextEvent = static_cast<QContextMenuEvent *>(event);
        Q_EMIT selected(this);
        Q_EMIT contextMenuRequested(this, contextEvent->globalPos());
        return true;
    }
    return QFrame::eventFilter(watched, event);
}

WId VideoPane::videoWindowId() const
{
    return 0;
}

void VideoPane::setActive(bool active)
{
    if (property("active").toBool() == active) return;
    setProperty("active", active);
    style()->unpolish(this);
    style()->polish(this);
    update();
}

void VideoPane::setOverlayText(const QString &text)
{
    overlay_->setText(text);
    overlay_->setVisible(!text.isEmpty());
    surface_->update();
    overlay_->raise();
}

void VideoPane::setVideoFrame(const QImage &frame)
{
    surface_->setFrame(frame);
    if (!frame.isNull()) setOverlayText({});
}

void VideoPane::setDisplayAspect(const QSize &aspect)
{
    if (displayAspect_ == aspect) return;
    displayAspect_ = aspect;
    if (updateSurfaceGeometry()) Q_EMIT nativeSizeChanged(this);
}

void VideoPane::clearVideoFrame()
{
    surface_->clearFrame();
}

void VideoPane::setRenderingVisible(bool visible)
{
    surface_->setVisible(visible);
    if (visible) surface_->raise();
    overlay_->raise();
}

void VideoPane::mousePressEvent(QMouseEvent *event)
{
    Q_EMIT selected(this);
    QFrame::mousePressEvent(event);
}

void VideoPane::resizeEvent(QResizeEvent *event)
{
    QFrame::resizeEvent(event);
    updateSurfaceGeometry();
    overlay_->setGeometry(rect().adjusted(2, 2, -2, -2));
    overlay_->raise();
    Q_EMIT nativeSizeChanged(this);
}

bool VideoPane::updateSurfaceGeometry()
{
    if (!surface_) return false;
    const QRect available = rect().adjusted(2, 2, -2, -2);
    if (!available.isValid()) return false;
    QSize target = available.size();
    if (displayAspect_.isValid()) {
        target = displayAspect_.scaled(available.size(), Qt::KeepAspectRatio);
    }
    const QRect targetRect(
        QPoint(available.x() + (available.width() - target.width()) / 2,
               available.y() + (available.height() - target.height()) / 2),
        target);
    if (surface_->geometry() == targetRect) return false;
    surface_->setGeometry(targetRect);
    return true;
}
