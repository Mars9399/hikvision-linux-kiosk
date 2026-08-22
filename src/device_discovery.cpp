#include "device_discovery.h"

#include <Sadp.h>

#include <QMetaObject>
#include <QPointer>
#include <QTimer>

namespace {
template <size_t N>
QString sdkString(const char (&value)[N])
{
    size_t length = 0;
    while (length < N && value[length] != '\0') ++length;
    return QString::fromLocal8Bit(value, static_cast<int>(length)).trimmed();
}

void CALLBACK sadpDeviceCallback(const SADP_DEVICE_INFO_V40 *info, void *userData)
{
    auto *discovery = static_cast<DeviceDiscovery *>(userData);
    if (!discovery || !info) return;

    const SADP_DEVICE_INFO &raw = info->struSadpDeviceInfo;
    DiscoveredDevice device;
    device.address = sdkString(raw.szIPv4Address);
    device.sdkPort = static_cast<quint16>(raw.dwPort);
    device.macAddress = sdkString(raw.szMAC);
    device.serialNumber = sdkString(raw.szSerialNO);
    device.description = sdkString(raw.szDevDesc);
    device.deviceType = static_cast<quint32>(raw.dwDeviceType);
    // SADP defines 0 as activated and 1 as not activated.
    device.activated = raw.byActivated == 0;
    const int eventType = raw.iResult;

    QPointer<DeviceDiscovery> guard(discovery);
    QMetaObject::invokeMethod(discovery, [guard, device, eventType] {
        if (guard) guard->deliver(device, eventType);
    }, Qt::QueuedConnection);
}
}

DeviceDiscovery::DeviceDiscovery(QObject *parent) : QObject(parent)
{
    qRegisterMetaType<DiscoveredDevice>();
    stopTimer_ = new QTimer(this);
    stopTimer_->setSingleShot(true);
    connect(stopTimer_, &QTimer::timeout, this, &DeviceDiscovery::stop);
}

DeviceDiscovery::~DeviceDiscovery()
{
    stop();
}

bool DeviceDiscovery::start(int durationMs, QString *error)
{
    if (error) error->clear();
    stop();

    if (!SADP_Start_V40(&sadpDeviceCallback, 0, this)) {
        if (error) {
            *error = QStringLiteral("启动 SADP 搜索失败，错误码 %1").arg(SADP_GetLastError());
        }
        return false;
    }

    running_ = true;
    SADP_SetAutoRequestInterval(1);
    stopTimer_->start(qMax(1000, durationMs));
    return true;
}

void DeviceDiscovery::stop()
{
    if (!running_) return;
    stopTimer_->stop();
    SADP_Stop();
    running_ = false;
    Q_EMIT finished();
}

void DeviceDiscovery::deliver(const DiscoveredDevice &device, int eventType)
{
    if (!running_) return;
    if (eventType == SADP_DEC) {
        const QString identity = device.serialNumber.isEmpty() ? device.macAddress : device.serialNumber;
        Q_EMIT deviceOffline(identity);
        return;
    }
    if (!device.address.isEmpty()) Q_EMIT deviceFound(device);
}
