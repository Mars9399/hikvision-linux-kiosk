#include "device_search_dialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

DeviceSearchDialog::DeviceSearchDialog(const QString &username, const QString &password,
                                       const QString &verificationCode, QWidget *parent)
    : QDialog(parent), discovery_(this)
{
    setWindowTitle(QStringLiteral("搜索海康设备"));
    resize(980, 540);

    auto *layout = new QVBoxLayout(this);
    auto *description = new QLabel(
        QStringLiteral("使用海康官方 SADP 搜索与本机处于同一子网的在线设备。请选择录像机后连接。"), this);
    description->setWordWrap(true);
    layout->addWidget(description);

    table_ = new QTableWidget(0, 7, this);
    table_->setHorizontalHeaderLabels({QStringLiteral("IP 地址"), QStringLiteral("SDK 端口"),
                                       QStringLiteral("型号/描述"), QStringLiteral("设备类型"),
                                       QStringLiteral("MAC"), QStringLiteral("序列号"),
                                       QStringLiteral("状态")});
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setStretchLastSection(true);
    layout->addWidget(table_, 1);

    auto *credentials = new QFormLayout;
    usernameEdit_ = new QLineEdit(username, this);
    passwordEdit_ = new QLineEdit(password, this);
    passwordEdit_->setEchoMode(QLineEdit::Password);
    verificationCodeEdit_ = new QLineEdit(verificationCode, this);
    verificationCodeEdit_->setEchoMode(QLineEdit::Password);
    verificationCodeEdit_->setMaxLength(16);
    verificationCodeEdit_->setPlaceholderText(
        QStringLiteral("开启码流加密时填写，通常为设备标签上的验证码"));
    credentials->addRow(QStringLiteral("登录用户名"), usernameEdit_);
    credentials->addRow(QStringLiteral("登录密码"), passwordEdit_);
    credentials->addRow(QStringLiteral("码流验证码"), verificationCodeEdit_);
    layout->addLayout(credentials);

    auto *loginNote = new QLabel(
        QStringLiteral("提示：局域网连接仍使用设备用户名和密码。若录像机开启了码流加密，还需填写"
                       "录像机的验证码用于视频解密；它不能代替登录密码。"), this);
    loginNote->setWordWrap(true);
    loginNote->setStyleSheet(QStringLiteral("color: #f0c674;"));
    layout->addWidget(loginNote);

    saveCheck_ = new QCheckBox(QStringLiteral("将所选设备地址和用户名保存为默认值（不保存密码）"), this);
    saveCheck_->setChecked(true);
    layout->addWidget(saveCheck_);
    savePasswordCheck_ = new QCheckBox(
        QStringLiteral("安全保存设备密码和码流验证码，用于重启后自动连接（仅监控程序账户可读）"), this);
    savePasswordCheck_->setChecked(false);
    layout->addWidget(savePasswordCheck_);
    connect(savePasswordCheck_, &QCheckBox::toggled, this, [this](bool checked) {
        if (checked) saveCheck_->setChecked(true);
    });

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    searchButton_ = buttons->addButton(QStringLiteral("重新搜索"), QDialogButtonBox::ActionRole);
    useButton_ = buttons->addButton(QStringLiteral("连接所选设备"), QDialogButtonBox::AcceptRole);
    useButton_->setEnabled(false);
    statusLabel_ = new QLabel(QStringLiteral("准备搜索"), this);
    layout->addWidget(statusLabel_);
    layout->addWidget(buttons);

    connect(searchButton_, &QPushButton::clicked, this, &DeviceSearchDialog::beginSearch);
    connect(useButton_, &QPushButton::clicked, this, &DeviceSearchDialog::acceptSelection);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(table_, &QTableWidget::itemSelectionChanged, this, [this] {
        useButton_->setEnabled(table_->currentRow() >= 0);
    });
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int, int) { acceptSelection(); });
    connect(&discovery_, &DeviceDiscovery::deviceFound, this, &DeviceSearchDialog::updateDevice);
    connect(&discovery_, &DeviceDiscovery::deviceOffline, this, &DeviceSearchDialog::removeDevice);
    connect(&discovery_, &DeviceDiscovery::finished, this, [this] {
        searchButton_->setEnabled(true);
        statusLabel_->setText(QStringLiteral("搜索完成，共发现 %1 台设备").arg(devices_.size()));
    });

    beginSearch();
}

DeviceSearchDialog::~DeviceSearchDialog()
{
    discovery_.stop();
}

DiscoveredDevice DeviceSearchDialog::selectedDevice() const
{
    const int row = table_->currentRow();
    if (row < 0) return {};
    const QString key = table_->item(row, 0)->data(Qt::UserRole).toString();
    return devices_.value(key);
}

QString DeviceSearchDialog::username() const
{
    return usernameEdit_->text().trimmed();
}

QString DeviceSearchDialog::password() const
{
    return passwordEdit_->text();
}

QString DeviceSearchDialog::verificationCode() const
{
    return verificationCodeEdit_->text().trimmed();
}

bool DeviceSearchDialog::saveAsDefault() const
{
    return saveCheck_->isChecked();
}

bool DeviceSearchDialog::savePassword() const
{
    return savePasswordCheck_->isChecked();
}

void DeviceSearchDialog::beginSearch()
{
    table_->setRowCount(0);
    devices_.clear();
    useButton_->setEnabled(false);
    searchButton_->setEnabled(false);
    statusLabel_->setText(QStringLiteral("正在搜索同一子网内的海康设备…"));
    QString error;
    if (!discovery_.start(6000, &error)) {
        searchButton_->setEnabled(true);
        statusLabel_->setText(error);
        QMessageBox::warning(this, QStringLiteral("搜索失败"), error);
    }
}

void DeviceSearchDialog::updateDevice(const DiscoveredDevice &device)
{
    const QString key = identity(device);
    if (key.isEmpty()) return;
    devices_.insert(key, device);

    int row = -1;
    for (int index = 0; index < table_->rowCount(); ++index) {
        if (table_->item(index, 0)->data(Qt::UserRole).toString() == key) {
            row = index;
            break;
        }
    }
    if (row < 0) {
        row = table_->rowCount();
        table_->insertRow(row);
        for (int column = 0; column < table_->columnCount(); ++column) {
            table_->setItem(row, column, new QTableWidgetItem);
        }
    }

    table_->item(row, 0)->setText(device.address);
    table_->item(row, 0)->setData(Qt::UserRole, key);
    table_->item(row, 1)->setText(QString::number(device.sdkPort));
    table_->item(row, 2)->setText(device.description);
    table_->item(row, 3)->setText(QString::number(device.deviceType));
    table_->item(row, 4)->setText(device.macAddress);
    table_->item(row, 5)->setText(device.serialNumber);
    table_->item(row, 6)->setText(device.activated ? QStringLiteral("已激活") : QStringLiteral("未激活"));
    statusLabel_->setText(QStringLiteral("正在搜索，已发现 %1 台设备…").arg(devices_.size()));
}

void DeviceSearchDialog::removeDevice(const QString &deviceIdentity)
{
    devices_.remove(deviceIdentity);
    for (int row = table_->rowCount() - 1; row >= 0; --row) {
        if (table_->item(row, 0)->data(Qt::UserRole).toString() == deviceIdentity) {
            table_->removeRow(row);
        }
    }
}

void DeviceSearchDialog::acceptSelection()
{
    const DiscoveredDevice device = selectedDevice();
    if (device.address.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("请选择设备"), QStringLiteral("请先选择一台录像机。"));
        return;
    }
    if (!device.activated) {
        QMessageBox::warning(this, QStringLiteral("设备未激活"),
                             QStringLiteral("该设备尚未激活，请先使用官方 SADP 工具激活。"));
        return;
    }
    if (username().isEmpty() || password().isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("缺少凭据"), QStringLiteral("请输入设备用户名和密码。"));
        return;
    }
    accept();
}

QString DeviceSearchDialog::identity(const DiscoveredDevice &device) const
{
    if (!device.serialNumber.isEmpty()) return device.serialNumber;
    if (!device.macAddress.isEmpty()) return device.macAddress;
    return device.address;
}
