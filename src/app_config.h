#pragma once

#include <QString>
#include <QVector>

struct AppConfig {
    QString deviceAddress;
    quint16 devicePort = 8000;
    QString username = "admin";
    QString password;
    QString verificationCode;
    QVector<int> channels{1};
    bool autoChannels = true;
    int streamType = 1;
    QString sdkPath = "/opt/hikvision/sdk/lib";
    QString cryptoPath;
    QString sslPath;
    QString dataPath = "/var/lib/hikvision-kiosk";
    QString logPath = "/var/log/hikvision-kiosk/sdk";
    bool fullscreen = true;
    bool autoPreview = true;
    bool showCursor = false;
    int defaultLayout = 4;
    QString title = "录像监控终端";
    QString logoPath;
    QString deviceSelectionPath;
    QString uiSettingsPath;

    static AppConfig load(const QString &path, QString *error);
    bool saveDeviceSelection(bool savePassword, QString *error) const;
    bool saveUiSettings(QString *error) const;
};
