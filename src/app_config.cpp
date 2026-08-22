#include "app_config.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QVariant>

namespace {
QVector<int> parseChannels(const QVariant &value)
{
    QVector<int> result;
    QStringList values = value.toStringList();
    if (values.isEmpty()) values.append(value.toString());
    for (const QString &rawValue : values) {
        for (const QString &part : rawValue.split(',', Qt::SkipEmptyParts)) {
            bool ok = false;
            const int channel = part.trimmed().toInt(&ok);
            if (ok && channel > 0 && !result.contains(channel)) {
                result.push_back(channel);
            }
        }
    }
    return result;
}
}

AppConfig AppConfig::load(const QString &path, QString *error)
{
    AppConfig config;
    if (error) error->clear();
    if (!QFileInfo::exists(path)) {
        if (error) {
            *error = QStringLiteral("配置文件不存在：%1").arg(path);
        }
        return config;
    }

    QSettings settings(path, QSettings::IniFormat);
    config.deviceAddress = settings.value("device/address").toString().trimmed();
    bool portOk = false;
    const uint port = settings.value("device/port", 8000).toUInt(&portOk);
    config.devicePort = static_cast<quint16>(port);
    config.username = settings.value("device/username", "admin").toString();
    config.password = qEnvironmentVariable("HIKVISION_PASSWORD");
    if (config.password.isEmpty()) {
        config.password = settings.value("device/password").toString();
    }
    config.verificationCode = qEnvironmentVariable("HIKVISION_VERIFICATION_CODE");
    if (config.verificationCode.isEmpty()) {
        config.verificationCode = settings.value("device/verification_code").toString();
    }
    const QVector<int> channels = parseChannels(settings.value("device/channels", "1"));
    if (!channels.isEmpty()) {
        config.channels = channels;
    }
    config.autoChannels = settings.value("device/auto_channels", true).toBool();
    config.streamType = settings.value("device/stream_type", 1).toInt();
    config.sdkPath = settings.value("sdk/path", config.sdkPath).toString();
    config.cryptoPath = settings.value("sdk/crypto_path").toString();
    config.sslPath = settings.value("sdk/ssl_path").toString();
    config.dataPath = settings.value("storage/data_path", config.dataPath).toString();
    config.logPath = settings.value("storage/log_path", config.logPath).toString();
    config.fullscreen = settings.value("ui/fullscreen", true).toBool();
    config.autoPreview = settings.value("ui/auto_preview", true).toBool();
    config.showCursor = settings.value("ui/show_cursor", false).toBool();
    config.defaultLayout = settings.value("ui/default_layout", 4).toInt();
    config.title = settings.value("ui/title", config.title).toString().trimmed();
    config.logoPath = settings.value("ui/logo_path").toString().trimmed();

    config.deviceSelectionPath = QDir(config.dataPath).filePath("device-selection.ini");
    if (QFileInfo::exists(config.deviceSelectionPath)) {
        QSettings selected(config.deviceSelectionPath, QSettings::IniFormat);
        config.deviceAddress = selected.value("device/address", config.deviceAddress).toString().trimmed();
        const uint selectedPort = selected.value("device/port", config.devicePort).toUInt();
        if (selectedPort > 0 && selectedPort <= 65535) {
            config.devicePort = static_cast<quint16>(selectedPort);
        }
        config.username = selected.value("device/username", config.username).toString();
        if (config.password.isEmpty()) {
            config.password = selected.value("device/password").toString();
        }
        if (config.verificationCode.isEmpty()) {
            config.verificationCode = selected.value("device/verification_code").toString();
        }
    }

    config.uiSettingsPath = QDir(config.dataPath).filePath("ui-settings.ini");
    if (QFileInfo::exists(config.uiSettingsPath)) {
        QSettings ui(config.uiSettingsPath, QSettings::IniFormat);
        config.title = ui.value("ui/title", config.title).toString().trimmed();
        config.logoPath = ui.value("ui/logo_path", config.logoPath).toString().trimmed();
        config.streamType = ui.value("preview/stream_type", config.streamType).toInt();
        config.autoPreview = ui.value("preview/auto_preview", config.autoPreview).toBool();
        config.fullscreen = ui.value("ui/fullscreen", config.fullscreen).toBool();
        config.showCursor = ui.value("ui/show_cursor", config.showCursor).toBool();
        config.defaultLayout = ui.value("ui/default_layout", config.defaultLayout).toInt();
    }
    if (config.title.isEmpty()) config.title = QStringLiteral("录像监控终端");
    if (config.defaultLayout != 1 && config.defaultLayout != 4 &&
        config.defaultLayout != 9 && config.defaultLayout != 16) {
        config.defaultLayout = 4;
    }

    if (error) {
        if (settings.status() == QSettings::FormatError) {
            *error = QStringLiteral("配置文件格式错误：%1").arg(path);
        } else if (settings.status() == QSettings::AccessError && !QFileInfo(path).isReadable()) {
            *error = QStringLiteral("无法读取配置文件：%1").arg(path);
        } else if (!portOk || port == 0 || port > 65535) {
            *error = QStringLiteral("配置项 device/port 必须在 1 到 65535 之间");
        } else if (config.streamType < 0 || config.streamType > 3) {
            *error = QStringLiteral("配置项 device/stream_type 必须在 0 到 3 之间");
        }
    }
    return config;
}

bool AppConfig::saveUiSettings(QString *error) const
{
    if (error) error->clear();
    if (uiSettingsPath.isEmpty() ||
        !QDir().mkpath(QFileInfo(uiSettingsPath).absolutePath())) {
        if (error) *error = QStringLiteral("无法创建界面设置目录");
        return false;
    }
    QSettings settings(uiSettingsPath, QSettings::IniFormat);
    settings.setValue("ui/title", title);
    settings.setValue("ui/logo_path", logoPath);
    settings.setValue("ui/fullscreen", fullscreen);
    settings.setValue("ui/show_cursor", showCursor);
    settings.setValue("ui/default_layout", defaultLayout);
    settings.setValue("preview/stream_type", streamType);
    settings.setValue("preview/auto_preview", autoPreview);
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        if (error) *error = QStringLiteral("无法写入界面设置文件");
        return false;
    }
    QFile::setPermissions(uiSettingsPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

bool AppConfig::saveDeviceSelection(bool savePassword, QString *error) const
{
    if (error) error->clear();
    if (deviceSelectionPath.isEmpty()) {
        if (error) *error = QStringLiteral("设备选择文件路径为空");
        return false;
    }

    if (!QDir().mkpath(QFileInfo(deviceSelectionPath).absolutePath())) {
        if (error) *error = QStringLiteral("无法创建设备选择目录");
        return false;
    }
    QSettings settings(deviceSelectionPath, QSettings::IniFormat);
    settings.setValue("device/address", deviceAddress);
    settings.setValue("device/port", devicePort);
    settings.setValue("device/username", username);
    if (savePassword) {
        settings.setValue("device/password", password);
        settings.setValue("device/verification_code", verificationCode);
    } else {
        settings.remove("device/password");
        settings.remove("device/verification_code");
    }
    settings.sync();
    if (settings.status() != QSettings::NoError) {
        if (error) *error = QStringLiteral("无法写入设备选择文件：%1").arg(deviceSelectionPath);
        return false;
    }
    if (!QFile::setPermissions(deviceSelectionPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
        if (error) *error = QStringLiteral("无法将设备凭据文件权限设为仅监控程序可读写");
        return false;
    }
    return true;
}
