#pragma once

#include <QFrame>
#include <QImage>
#include <QPoint>
#include <QSize>

class QLabel;
class VideoSurface;

class VideoPane final : public QFrame {
    Q_OBJECT

public:
    explicit VideoPane(int channel, QWidget *parent = nullptr);
    int channel() const { return channel_; }
    void setChannel(int channel);
    WId videoWindowId() const;
    void setActive(bool active);
    void setOverlayText(const QString &text);
    void setVideoFrame(const QImage &frame);
    void setDisplayAspect(const QSize &aspect);
    void clearVideoFrame();
    void setRenderingVisible(bool visible);

Q_SIGNALS:
    void selected(VideoPane *pane);
    void doubleClicked(VideoPane *pane);
    void contextMenuRequested(VideoPane *pane, QPoint globalPosition);
    void nativeSizeChanged(VideoPane *pane);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    bool updateSurfaceGeometry();

    int channel_;
    VideoSurface *surface_ = nullptr;
    QLabel *overlay_ = nullptr;
    QSize displayAspect_;
};
