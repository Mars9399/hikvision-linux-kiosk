#pragma once

#include "device_discovery.h"

#include <QDialog>
#include <QHash>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

class DeviceSearchDialog final : public QDialog {
    Q_OBJECT

public:
    DeviceSearchDialog(const QString &username, const QString &password,
                       const QString &verificationCode, QWidget *parent = nullptr);
    ~DeviceSearchDialog() override;

    DiscoveredDevice selectedDevice() const;
    QString username() const;
    QString password() const;
    QString verificationCode() const;
    bool saveAsDefault() const;
    bool savePassword() const;

private:
    void beginSearch();
    void updateDevice(const DiscoveredDevice &device);
    void removeDevice(const QString &identity);
    void acceptSelection();
    QString identity(const DiscoveredDevice &device) const;

    DeviceDiscovery discovery_;
    QTableWidget *table_ = nullptr;
    QLabel *statusLabel_ = nullptr;
    QLineEdit *usernameEdit_ = nullptr;
    QLineEdit *passwordEdit_ = nullptr;
    QLineEdit *verificationCodeEdit_ = nullptr;
    QCheckBox *saveCheck_ = nullptr;
    QCheckBox *savePasswordCheck_ = nullptr;
    QPushButton *searchButton_ = nullptr;
    QPushButton *useButton_ = nullptr;
    QHash<QString, DiscoveredDevice> devices_;
};
