#pragma once

#include <QObject>
#include <QString>

class QTimer;

struct DiscoveredDevice {
    QString address;
    quint16 sdkPort = 8000;
    QString macAddress;
    QString serialNumber;
    QString description;
    quint32 deviceType = 0;
    bool activated = false;
};

class DeviceDiscovery final : public QObject {
    Q_OBJECT

public:
    explicit DeviceDiscovery(QObject *parent = nullptr);
    ~DeviceDiscovery() override;

    bool start(int durationMs, QString *error);
    void stop();
    bool isRunning() const { return running_; }
    void deliver(const DiscoveredDevice &device, int eventType);

Q_SIGNALS:
    void deviceFound(DiscoveredDevice device);
    void deviceOffline(QString identity);
    void finished();

private:
    bool running_ = false;
    QTimer *stopTimer_ = nullptr;
};

Q_DECLARE_METATYPE(DiscoveredDevice)
