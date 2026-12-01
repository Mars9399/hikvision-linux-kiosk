#pragma once

#include "app_config.h"

#include <QDateTime>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QSize>
#include <QVector>
#include <QtGlobal>

#include <atomic>

class HikvisionClient final : public QObject {
    Q_OBJECT

public:
    enum class PtzAction { Up, Down, Left, Right, ZoomIn, ZoomOut };

    explicit HikvisionClient(QObject *parent = nullptr);
    ~HikvisionClient() override;

    bool initialize(const AppConfig &config, QString *error);
    bool login(const AppConfig &config, QString *error);
    void shutdown();

    bool startLive(int channel, quintptr windowId, int streamType, QString *error);
    bool startPlayback(int channel, quintptr windowId, const QDateTime &from,
                       const QDateTime &to, QString *error);
    void stop(int channel);
    void setFramePublishing(int channel, bool enabled, int intervalMs = 200);
    bool playbackCommand(int channel, unsigned int command, QString *error);
    bool seekPlayback(int channel, const QDateTime &time, QString *error);
    QDateTime playbackDateTime(int channel) const;
    bool refreshChannelDisplayAspect(int channel, int streamType, QString *error = nullptr);
    bool startExport(int channel, const QDateTime &from, const QDateTime &to,
                     const QString &fileName, QString *error);
    int exportProgress(QString *error = nullptr);
    void stopExport();
    bool notifyWindowChanged(int channel);
    bool setPtz(int channel, PtzAction action, bool stop, QString *error);
    bool snapshot(int channel, const QString &fileName, QString *error);
    bool requestKeyFrame(int channel, int streamType, QString *error);

    bool isLoggedIn() const { return userId_ >= 0; }
    bool isLive(int channel) const;
    QVector<int> deviceChannels() const { return deviceChannels_; }
    QString channelName(int channel) const;
    QString channelTitle(int channel) const;
    QDateTime deviceDateTime() const { return deviceDateTime_; }
    QDateTime currentDeviceDateTime(QString *error = nullptr);
    static QString errorText(unsigned long code);

Q_SIGNALS:
    void sdkEvent(QString message);
    void previewFailed(int channel, QString message);
    void videoFrame(int channel, QImage frame);
    void channelDisplayAspectChanged(int channel, QSize aspect);
    void streamVerificationRequired();

private:
    struct Session {
        qint32 liveHandle = -1;
        qint32 playbackHandle = -1;
        void *decoder = nullptr;
    };

    static void exceptionCallback(quint32 type, qint32 userId, qint32 handle, void *user);
    QString lastError(const QString &operation) const;
    Session &session(int channel);
    void refreshChannelNames();

    qint32 userId_ = -1;
    bool initialized_ = false;
    QVector<int> deviceChannels_;
    QHash<int, QString> channelNames_;
    QDateTime deviceDateTime_;
    QByteArray streamKey_;
    std::atomic<bool> verificationPromptSent_{false};
    QHash<int, Session> sessions_;
    QHash<quint64, QSize> displayAspects_;
    qint32 downloadHandle_ = -1;
};
