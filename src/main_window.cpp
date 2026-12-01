#include "main_window.h"
#include "device_search_dialog.h"
#include "video_pane.h"

#include <HCNetSDK.h>

#include <algorithm>
#include <utility>

#include <QAbstractSpinBox>
#include <QApplication>
#include <QCloseEvent>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTimeEdit>
#include <QDebug>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFont>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMenu>
#include <QMouseEvent>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QPixmap>
#include <QResizeEvent>
#include <QScreen>
#include <QSignalBlocker>
#include <QSlider>
#include <QSizePolicy>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QStyle>
#include <QTextStream>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <climits>
#include <cmath>
#include <utility>

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>

namespace {
QPushButton *button(const QString &text, QWidget *parent)
{
    auto *result = new QPushButton(text, parent);
    result->setMinimumHeight(36);
    result->setFocusPolicy(Qt::NoFocus);
    result->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    return result;
}

QString trafficRate(double bytesPerSecond)
{
    if (bytesPerSecond >= 1024.0 * 1024.0) {
        return QStringLiteral("%1 MB/s").arg(bytesPerSecond / (1024.0 * 1024.0), 0, 'f', 1);
    }
    if (bytesPerSecond >= 1024.0) {
        return QStringLiteral("%1 KB/s").arg(bytesPerSecond / 1024.0, 0, 'f', 0);
    }
    return QStringLiteral("%1 B/s").arg(bytesPerSecond, 0, 'f', 0);
}

QString primaryIpv4Address()
{
    QByteArray preferredInterface;
    int preferredMetric = INT_MAX;
    QFile routeFile(QStringLiteral("/proc/net/route"));
    if (routeFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        const QList<QByteArray> lines = routeFile.readAll().split('\n');
        for (const QByteArray &line : lines) {
            const QList<QByteArray> fields = line.simplified().split(' ');
            if (fields.size() < 8 || fields.at(1) != QByteArray("00000000")) continue;
            bool flagsOk = false;
            bool metricOk = false;
            const uint flags = fields.at(3).toUInt(&flagsOk, 16);
            const int metric = fields.at(6).toInt(&metricOk);
            if (!flagsOk || !(flags & 0x1U) || !metricOk || metric >= preferredMetric) continue;
            preferredInterface = fields.at(0);
            preferredMetric = metric;
        }
    }

    ifaddrs *interfaces = nullptr;
    if (getifaddrs(&interfaces) != 0) return QStringLiteral("--");
    QString fallback;
    QString preferred;
    for (const ifaddrs *entry = interfaces; entry; entry = entry->ifa_next) {
        if (!entry->ifa_addr || entry->ifa_addr->sa_family != AF_INET ||
            !(entry->ifa_flags & IFF_UP) || (entry->ifa_flags & IFF_LOOPBACK)) {
            continue;
        }
        const auto *address = reinterpret_cast<const sockaddr_in *>(entry->ifa_addr);
        char buffer[INET_ADDRSTRLEN]{};
        if (!inet_ntop(AF_INET, &address->sin_addr, buffer, sizeof(buffer))) continue;
        const QString value = QString::fromLatin1(buffer);
        if (fallback.isEmpty()) fallback = value;
        if (!preferredInterface.isEmpty() && preferredInterface == QByteArray(entry->ifa_name)) {
            preferred = value;
            break;
        }
    }
    freeifaddrs(interfaces);
    if (!preferred.isEmpty()) return preferred;
    return fallback.isEmpty() ? QStringLiteral("--") : fallback;
}

class CompactDateTimeEdit final : public QDateTimeEdit {
public:
    explicit CompactDateTimeEdit(const QDateTime &value, QWidget *parent = nullptr)
        : QDateTimeEdit(value, parent)
    {
        setButtonSymbols(QAbstractSpinBox::NoButtons);
        setStyleSheet(QStringLiteral("QDateTimeEdit { padding-right: 27px; }"));
        up_ = new QToolButton(this);
        down_ = new QToolButton(this);
        up_->setArrowType(Qt::UpArrow);
        down_->setArrowType(Qt::DownArrow);
        for (QToolButton *control : {up_, down_}) {
            control->setFocusPolicy(Qt::NoFocus);
            control->setAutoRepeat(true);
            control->setStyleSheet(QStringLiteral(
                "QToolButton { background:#344254; border:1px solid #536276; padding:0; }"
                "QToolButton:pressed { background:#167bb5; }"));
        }
        connect(up_, &QToolButton::clicked, this, [this] { stepBy(1); });
        connect(down_, &QToolButton::clicked, this, [this] { stepBy(-1); });
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QDateTimeEdit::resizeEvent(event);
        const int buttonWidth = 25;
        const int half = height() / 2;
        up_->setGeometry(width() - buttonWidth, 0, buttonWidth, half);
        down_->setGeometry(width() - buttonWidth, half, buttonWidth, height() - half);
        up_->raise();
        down_->raise();
    }

private:
    QToolButton *up_ = nullptr;
    QToolButton *down_ = nullptr;
};

class TimelineSlider final : public QSlider {
public:
    explicit TimelineSlider(QWidget *parent = nullptr) : QSlider(Qt::Horizontal, parent) {}

protected:
    int valueAt(const QPointF &position) const
    {
        return QStyle::sliderValueFromPosition(minimum(), maximum(),
                                               static_cast<int>(position.x()),
                                               std::max(1, width()));
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton) {
            QSlider::mousePressEvent(event);
            return;
        }
        dragging_ = true;
        setValue(valueAt(event->position()));
        Q_EMIT sliderPressed();
        Q_EMIT sliderMoved(value());
        event->accept();
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (!dragging_ || !(event->buttons() & Qt::LeftButton)) {
            QSlider::mouseMoveEvent(event);
            return;
        }
        setValue(valueAt(event->position()));
        Q_EMIT sliderMoved(value());
        event->accept();
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton || !dragging_) {
            QSlider::mouseReleaseEvent(event);
            return;
        }
        setValue(valueAt(event->position()));
        Q_EMIT sliderMoved(value());
        dragging_ = false;
        Q_EMIT sliderReleased();
        event->accept();
    }

private:
    bool dragging_ = false;
};
}

MainWindow::MainWindow(AppConfig config, QWidget *parent)
    : QMainWindow(parent), config_(std::move(config)), client_(this)
{
    layoutCount_ = config_.defaultLayout;
    // The software-decode stability profile is used on hosts where VAAPI/i915
    // paths are unsafe. Keeping a 9/16 default grid there saturates old CPUs
    // even before paging bugs accumulate extra decoders.
    if (qgetenv("LIBVA_DRIVER_NAME") == QByteArrayLiteral("hikvision_software_only") &&
        layoutCount_ > 4) {
        layoutCount_ = 4;
    }
    previousLayoutCount_ = layoutCount_;
    liveSingleReturnLayout_ = layoutCount_;
    channelCycleTimer_ = new QTimer(this);
    channelCycleTimer_->setInterval(10000);
    buildUi();
    retiredLiveStopTimer_ = new QTimer(this);
    retiredLiveStopTimer_->setSingleShot(true);
    connect(retiredLiveStopTimer_, &QTimer::timeout, this, [this] {
        while (!retiredLiveChannels_.isEmpty()) {
            const int channel = retiredLiveChannels_.takeFirst();
            bool visible = false;
            for (VideoPane *pane : panes_) {
                if (pane->channel() == channel) {
                    visible = pane->isVisible();
                    break;
                }
            }
            if (!visible) {
                client_.stop(channel);
                break;
            }
        }
        if (!retiredLiveChannels_.isEmpty()) retiredLiveStopTimer_->start(25);
    });
    connect(channelCycleTimer_, &QTimer::timeout, this, [this] {
        if (playbackMode_ || liveSingleMode_ || panes_.size() <= layoutCount_) return;
        changeChannelPage(1);
    });
    networkTimer_ = new QTimer(this);
    networkTimer_->setInterval(1000);
    connect(networkTimer_, &QTimer::timeout, this, &MainWindow::sampleNetworkTraffic);
    sampleNetworkTraffic();
    networkTimer_->start();
    loginRetryTimer_ = new QTimer(this);
    loginRetryTimer_->setInterval(10000);
    connect(loginRetryTimer_, &QTimer::timeout, this, &MainWindow::attemptLogin);
    connect(&client_, &HikvisionClient::sdkEvent, this, [this](const QString &message) {
        statusLabel_->setText(message);
    });
    connect(&client_, &HikvisionClient::previewFailed, this,
            [this](int channel, const QString &message) {
        qWarning().noquote() << message;
        for (VideoPane *pane : panes_) {
            if (pane->channel() == channel) {
                pane->setOverlayText(
                    QStringLiteral("通道 %1\n通道不可用或无信号").arg(channel));
                break;
            }
        }
        statusLabel_->setText(
            QStringLiteral("通道 %1 不可用或无信号；其他在线通道继续预览").arg(channel));
    });
    connect(&client_, &HikvisionClient::videoFrame, this,
            [this](int channel, const QImage &frame) {
        for (VideoPane *pane : panes_) {
            if (pane->channel() == channel) {
                pane->setVideoFrame(frame);
                break;
            }
        }
    });
    connect(&client_, &HikvisionClient::channelDisplayAspectChanged, this,
            [this](int channel, const QSize &aspect) {
        for (VideoPane *pane : panes_) {
            if (pane->channel() == channel) {
                pane->setDisplayAspect(aspect);
                break;
            }
        }
    });
    connect(&client_, &HikvisionClient::streamVerificationRequired,
            this, &MainWindow::requestStreamVerificationCode);

    playbackUiTimer_ = new QTimer(this);
    playbackUiTimer_->setInterval(500);
    connect(playbackUiTimer_, &QTimer::timeout, this, &MainWindow::updatePlaybackTimeline);

    aspectRefreshTimer_ = new QTimer(this);
    // Poll infrequently for recorder-side encoding changes. Unchanged aspect
    // values are cached below the UI layer and no longer reconfigure X11
    // render windows, which previously caused periodic flashes.
    aspectRefreshTimer_->setInterval(15000);
    connect(aspectRefreshTimer_, &QTimer::timeout, this, &MainWindow::refreshNextVisibleAspect);
    aspectRefreshTimer_->start();

    exportTimer_ = new QTimer(this);
    exportTimer_->setInterval(1000);
    connect(exportTimer_, &QTimer::timeout, this, &MainWindow::pollExportProgress);

    timelineSeekTimer_ = new QTimer(this);
    // Recreate the SDK playback stream at a controlled rate while the user
    // drags. This is slower than PLAYSETTIME, but reliably discards all old
    // decoder packets and makes the picture itself follow the timeline.
    timelineSeekTimer_->setInterval(450);
    connect(timelineSeekTimer_, &QTimer::timeout,
            this, &MainWindow::performQueuedTimelineSeek);
}

void MainWindow::showConfigured()
{
    if (config_.fullscreen) {
        setFullscreenMode(true);
    } else {
        resize(1440, 900);
        show();
    }
}

void MainWindow::setFullscreenMode(bool enabled)
{
    fullscreenMode_ = enabled;
    setWindowFlag(Qt::FramelessWindowHint, enabled);

    if (!enabled) {
        showNormal();
        resize(1440, 900);
        show();
        return;
    }

    show();
    const auto fitToScreen = [this] {
        QScreen *targetScreen = screen();
        if (!targetScreen) targetScreen = QGuiApplication::primaryScreen();
        if (!targetScreen) return;
        const QRect target = targetScreen->geometry();
        setGeometry(target);
        move(target.topLeft());
        resize(target.size());
        raise();
        for (VideoPane *pane : panes_) client_.notifyWindowChanged(pane->channel());
    };
    fitToScreen();
    // With a bare Xorg server there is no window manager to process EWMH
    // fullscreen requests, so enforce the root-window geometry after mapping.
    QTimer::singleShot(0, this, fitToScreen);
    QTimer::singleShot(250, this, fitToScreen);
}

bool MainWindow::start(QString *error)
{
    if (!QDir().mkpath(config_.dataPath + "/snapshots") ||
        !QDir().mkpath(config_.logPath)) {
        if (error) *error = QStringLiteral("无法创建数据或日志目录，请检查权限");
        return false;
    }
    if (!client_.initialize(config_, error)) {
        return false;
    }
    attemptLogin();
    return true;
}

void MainWindow::buildUi()
{
    setWindowTitle(config_.title + QStringLiteral("  design by 圭亿科技"));
    setStyleSheet(R"(
        QMainWindow, QWidget { background: #11151b; color: #e9eef5; font-size: 14px; }
        #topBar, #controlBar { background: #1b222c; }
        #videoPane { border: 2px solid #303b49; background: #050608; }
        #videoPane[active="true"] { border: 2px solid #27a7ff; }
        #videoSurface { background: #050608; }
        #videoOverlay { color: #8fa0b4; background: transparent; font-size: 18px; }
        QPushButton { background: #27313e; border: 1px solid #3b4858; border-radius: 4px; padding: 6px 12px; }
        QPushButton:hover { background: #344254; }
        QPushButton:pressed { background: #167bb5; }
        #rebootButton { background: #6e5120; border-color: #9b7533; }
        #powerButton { background: #762b2b; border-color: #a84747; }
        QDateTimeEdit, QComboBox { background: #0e1217; border: 1px solid #3b4858; padding: 6px; }
        QComboBox QAbstractItemView { background: #1b222c; color: #e9eef5; selection-background-color: #167bb5; }
        QSlider::groove:horizontal { height: 8px; background: #303b49; border-radius: 4px; }
        QSlider::sub-page:horizontal { background: #168bd0; border-radius: 4px; }
        QSlider::handle:horizontal { width: 20px; margin: -7px 0; background: #e9eef5; border-radius: 10px; }
    )");

    auto *root = new QWidget(this);
    auto *rootLayout = new QVBoxLayout(root);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    auto *topBar = new QWidget(root);
    topBar->setObjectName("topBar");
    auto *topLayout = new QHBoxLayout(topBar);
    logoLabel_ = new QLabel(topBar);
    logoLabel_->setFixedSize(44, 36);
    logoLabel_->setAlignment(Qt::AlignCenter);
    titleLabel_ = new QLabel(topBar);
    QFont titleFont = titleLabel_->font();
    titleFont.setBold(true);
    titleFont.setPointSize(15);
    titleLabel_->setFont(titleFont);
    statusLabel_ = new QLabel(QStringLiteral("正在初始化…"), topBar);
    topLayout->addWidget(logoLabel_);
    topLayout->addWidget(titleLabel_);
    topLayout->addStretch();
    topLayout->addWidget(statusLabel_);
    auto *settings = button(QStringLiteral("设置"), topBar);
    auto *searchDevice = button(QStringLiteral("搜索设备"), topBar);
    auto *reconnect = button(QStringLiteral("重新连接"), topBar);
    auto *fullScreen = button(QStringLiteral("全屏"), topBar);
    auto *reboot = button(QStringLiteral("重启"), topBar);
    auto *powerOff = button(QStringLiteral("关机"), topBar);
    reboot->setObjectName("rebootButton");
    powerOff->setObjectName("powerButton");
    topLayout->addWidget(settings);
    topLayout->addWidget(searchDevice);
    topLayout->addWidget(reconnect);
    topLayout->addWidget(fullScreen);
    topLayout->addWidget(reboot);
    topLayout->addWidget(powerOff);
    rootLayout->addWidget(topBar);
    updateBranding();

    auto *gridHost = new QWidget(root);
    gridLayout_ = new QGridLayout(gridHost);
    gridLayout_->setContentsMargins(4, 4, 4, 4);
    gridLayout_->setSpacing(4);
    for (int i = 0; i < config_.channels.size(); ++i) {
        auto *pane = new VideoPane(config_.channels.at(i), gridHost);
        panes_.push_back(pane);
        pane->hide();
        connect(pane, &VideoPane::selected, this, &MainWindow::selectPane);
        connect(pane, &VideoPane::doubleClicked, this, &MainWindow::togglePaneSingleView);
        connect(pane, &VideoPane::contextMenuRequested,
                this, &MainWindow::showPaneContextMenu);
        connect(pane, &VideoPane::nativeSizeChanged, this, [this, pane] {
            client_.notifyWindowChanged(pane->channel());
        });
    }
    if (!panes_.isEmpty()) panes_.front()->setActive(true);
    rootLayout->addWidget(gridHost, 1);

    playbackBar_ = new QWidget(root);
    playbackBar_->setObjectName("controlBar");
    auto *timelineLayout = new QHBoxLayout(playbackBar_);
    timelineLayout->setContentsMargins(10, 6, 10, 6);
    auto *returnToLive = button(QStringLiteral("返回多画面"), playbackBar_);
    auto *exportSegment = button(QStringLiteral("导出片段"), playbackBar_);
    playbackStartLabel_ = new QLabel(QStringLiteral("--:--:--"), playbackBar_);
    playbackCurrentLabel_ = new QLabel(QStringLiteral("当前 --:--:--"), playbackBar_);
    playbackEndLabel_ = new QLabel(QStringLiteral("--:--:--"), playbackBar_);
    playbackStartLabel_->setFixedWidth(92);
    playbackCurrentLabel_->setFixedWidth(196);
    playbackEndLabel_->setFixedWidth(92);
    playbackSlider_ = new TimelineSlider(playbackBar_);
    playbackSlider_->setRange(0, 1);
    playbackSlider_->setSingleStep(1);
    playbackSlider_->setPageStep(30);
    auto *stepBack = button(QStringLiteral("◀"), playbackBar_);
    auto *stepForward = button(QStringLiteral("▶"), playbackBar_);
    stepBack->setFixedWidth(42);
    stepForward->setFixedWidth(42);
    auto *stepCombo = new QComboBox(playbackBar_);
    stepCombo->addItem(QStringLiteral("5 秒"), 5);
    stepCombo->addItem(QStringLiteral("10 秒"), 10);
    stepCombo->addItem(QStringLiteral("15 秒"), 15);
    stepCombo->addItem(QStringLiteral("30 秒"), 30);
    stepCombo->addItem(QStringLiteral("1 分钟"), 60);
    stepCombo->addItem(QStringLiteral("3 分钟"), 3 * 60);
    stepCombo->addItem(QStringLiteral("5 分钟"), 5 * 60);
    stepCombo->addItem(QStringLiteral("10 分钟"), 10 * 60);
    stepCombo->addItem(QStringLiteral("15 分钟"), 15 * 60);
    stepCombo->addItem(QStringLiteral("30 分钟"), 30 * 60);
    stepCombo->setCurrentIndex(3);
    stepCombo->setFixedWidth(96);
    timelineLayout->addWidget(returnToLive);
    timelineLayout->addWidget(playbackStartLabel_);
    timelineLayout->addWidget(playbackSlider_, 1);
    timelineLayout->addWidget(playbackEndLabel_);
    timelineLayout->addWidget(stepBack);
    timelineLayout->addWidget(stepCombo);
    timelineLayout->addWidget(stepForward);
    timelineLayout->addWidget(playbackCurrentLabel_);
    timelineLayout->addWidget(exportSegment);
    playbackBar_->hide();
    rootLayout->addWidget(playbackBar_);

    auto *controls = new QWidget(root);
    controls->setObjectName("controlBar");
    auto *controlLayout = new QVBoxLayout(controls);
    controlLayout->setContentsMargins(8, 6, 8, 6);
    controlLayout->setSpacing(4);
    auto *row1 = new QHBoxLayout;
    row1->setSpacing(6);
    auto *liveAll = button(QStringLiteral("布局实时"), controls);
    auto *liveOne = button(QStringLiteral("单路实时"), controls);
    auto *stopOne = button(QStringLiteral("停止"), controls);
    auto *snapshot = button(QStringLiteral("抓图"), controls);
    auto *keyFrame = button(QStringLiteral("刷新"), controls);
    singleStreamButton_ = button(QStringLiteral("流畅子码流"), controls);
    singleStreamButton_->setCheckable(true);
    singleStreamButton_->setToolTip(
        QStringLiteral("单画面预览时切换高清主码流或流畅子码流"));
    singleStreamButton_->hide();
    row1->addWidget(liveAll);
    row1->addWidget(liveOne);
    row1->addWidget(stopOne);
    row1->addWidget(snapshot);
    row1->addWidget(keyFrame);
    row1->addWidget(singleStreamButton_);
    row1->addSpacing(4);

    row1->addWidget(new QLabel(QStringLiteral("布局"), controls));
    layoutCombo_ = new QComboBox(controls);
    layoutCombo_->addItem(QStringLiteral("1 画面"), 1);
    layoutCombo_->addItem(QStringLiteral("4 画面"), 4);
    layoutCombo_->addItem(QStringLiteral("9 画面"), 9);
    layoutCombo_->addItem(QStringLiteral("16 画面"), 16);
    layoutCombo_->setCurrentIndex(std::max(0, layoutCombo_->findData(layoutCount_)));
    auto *previousPage = button(QStringLiteral("上组"), controls);
    auto *nextPage = button(QStringLiteral("下组"), controls);
    pageLabel_ = new QLabel(controls);
    row1->addWidget(layoutCombo_);
    row1->addWidget(previousPage);
    row1->addWidget(nextPage);
    row1->addWidget(pageLabel_);
    row1->addSpacing(4);

    fromEdit_ = new CompactDateTimeEdit(QDateTime::currentDateTime().addSecs(-3600), controls);
    toEdit_ = new CompactDateTimeEdit(QDateTime::currentDateTime(), controls);
    fromEdit_->setDisplayFormat("yyyy-MM-dd HH:mm:ss");
    toEdit_->setDisplayFormat("yyyy-MM-dd HH:mm:ss");
    fromEdit_->setFixedWidth(190);
    toEdit_->setFixedWidth(190);
    auto *playback = button(QStringLiteral("回放"), controls);
    row1->addWidget(new QLabel(QStringLiteral("从"), controls));
    row1->addWidget(fromEdit_);
    row1->addWidget(new QLabel(QStringLiteral("到"), controls));
    row1->addWidget(toEdit_);
    row1->addWidget(playback);
    row1->addWidget(new QLabel(QStringLiteral("快速"), controls));
    auto *quickPlaybackCombo = new QComboBox(controls);
    quickPlaybackCombo->addItem(QStringLiteral("1 天"), 24 * 3600);
    quickPlaybackCombo->addItem(QStringLiteral("12 小时"), 12 * 3600);
    quickPlaybackCombo->addItem(QStringLiteral("6 小时"), 6 * 3600);
    quickPlaybackCombo->addItem(QStringLiteral("3 小时"), 3 * 3600);
    quickPlaybackCombo->addItem(QStringLiteral("1 小时"), 3600);
    quickPlaybackCombo->addItem(QStringLiteral("30 分钟"), 30 * 60);
    quickPlaybackCombo->addItem(QStringLiteral("15 分钟"), 15 * 60);
    quickPlaybackCombo->setCurrentIndex(4);
    quickPlaybackCombo->setFixedWidth(92);
    auto *quickPlayback = button(QStringLiteral("快速回放"), controls);
    row1->addWidget(quickPlaybackCombo);
    row1->addWidget(quickPlayback);
    controlLayout->addLayout(row1);

    auto *row2 = new QHBoxLayout;
    pauseButton_ = button(QStringLiteral("暂停"), controls);
    resumeButton_ = button(QStringLiteral("继续"), controls);
    pauseButton_->setEnabled(false);
    resumeButton_->setEnabled(false);
    row2->addWidget(pauseButton_);
    row2->addWidget(resumeButton_);
    row2->addWidget(new QLabel(QStringLiteral("回放速度"), controls));
    playbackSpeedCombo_ = new QComboBox(controls);
    playbackSpeedCombo_->addItem(QStringLiteral("0.25×"), -2);
    playbackSpeedCombo_->addItem(QStringLiteral("0.5×"), -1);
    playbackSpeedCombo_->addItem(QStringLiteral("1×"), 0);
    playbackSpeedCombo_->addItem(QStringLiteral("2×"), 1);
    playbackSpeedCombo_->addItem(QStringLiteral("4×"), 2);
    playbackSpeedCombo_->addItem(QStringLiteral("8×"), 3);
    playbackSpeedCombo_->setCurrentIndex(2);
    playbackSpeedCombo_->setEnabled(false);
    row2->addWidget(playbackSpeedCombo_);
    row2->addSpacing(12);
    auto *cycleCheck = new QCheckBox(QStringLiteral("轮巡"), controls);
    cycleCheck->setFocusPolicy(Qt::NoFocus);
    auto *cycleInterval = new QComboBox(controls);
    cycleInterval->addItem(QStringLiteral("5 秒"), 5);
    cycleInterval->addItem(QStringLiteral("10 秒"), 10);
    cycleInterval->addItem(QStringLiteral("15 秒"), 15);
    cycleInterval->addItem(QStringLiteral("30 秒"), 30);
    cycleInterval->addItem(QStringLiteral("60 秒"), 60);
    cycleInterval->setCurrentIndex(1);
    cycleInterval->setFixedWidth(76);
    cycleInterval->setEnabled(false);
    row2->addWidget(cycleCheck);
    row2->addWidget(cycleInterval);
    row2->addStretch();
    networkRateLabel_ = new QLabel(QStringLiteral("IP --   ↓ 0 B/s  ↑ 0 B/s"), controls);
    networkRateLabel_->setFixedWidth(360);
    networkRateLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    networkRateLabel_->setToolTip(QStringLiteral("本机默认路由IPv4地址及实时网络流量"));
    row2->addWidget(networkRateLabel_);
    row2->addSpacing(10);
    row2->addWidget(new QLabel(QStringLiteral("云台"), controls));
    auto *left = button(QStringLiteral("←"), controls);
    auto *up = button(QStringLiteral("↑"), controls);
    auto *down = button(QStringLiteral("↓"), controls);
    auto *right = button(QStringLiteral("→"), controls);
    auto *zoomOut = button(QStringLiteral("缩小"), controls);
    auto *zoomIn = button(QStringLiteral("放大"), controls);
    row2->addWidget(left);
    row2->addWidget(up);
    row2->addWidget(down);
    row2->addWidget(right);
    row2->addWidget(zoomOut);
    row2->addWidget(zoomIn);
    controlLayout->addLayout(row2);
    rootLayout->addWidget(controls);
    setCentralWidget(root);

    connect(liveAll, &QPushButton::clicked, this, &MainWindow::startAllLive);
    connect(layoutCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (liveSingleMode_ && singleViewStreamType_ >= 0 &&
            singleViewStreamType_ != config_.streamType) {
            if (VideoPane *pane = activePane()) {
                client_.stop(pane->channel());
                pane->clearVideoFrame();
            }
        }
        liveSingleMode_ = false;
        singleViewStreamType_ = config_.streamType;
        updateSingleStreamButton();
        channelPage_ = 0;
        applyLayout(layoutCombo_->currentData().toInt());
    });
    connect(previousPage, &QPushButton::clicked, this, [this] { changeChannelPage(-1); });
    connect(nextPage, &QPushButton::clicked, this, [this] { changeChannelPage(1); });
    connect(searchDevice, &QPushButton::clicked, this, &MainWindow::openDeviceSearch);
    connect(settings, &QPushButton::clicked, this, &MainWindow::openSettings);
    connect(reconnect, &QPushButton::clicked, this, &MainWindow::reconnectDevice);
    connect(fullScreen, &QPushButton::clicked, this,
            [this] { setFullscreenMode(!fullscreenMode_); });
    connect(reboot, &QPushButton::clicked, this, [this] { requestPowerAction("reboot"); });
    connect(powerOff, &QPushButton::clicked, this, [this] { requestPowerAction("poweroff"); });
    connect(liveOne, &QPushButton::clicked, this, &MainWindow::startSelectedLive);
    connect(stopOne, &QPushButton::clicked, this, [this] {
        if (auto *pane = activePane()) {
            client_.stop(pane->channel());
            pane->setOverlayText(QStringLiteral("通道 %1\n已停止").arg(pane->channel()));
        }
    });
    connect(snapshot, &QPushButton::clicked, this, &MainWindow::takeSnapshot);
    connect(keyFrame, &QPushButton::clicked, this, &MainWindow::requestKeyFrame);
    connect(singleStreamButton_, &QPushButton::clicked,
            this, [this] { toggleSingleViewStream(); });
    connect(playback, &QPushButton::clicked, this, &MainWindow::startSelectedPlayback);
    connect(quickPlayback, &QPushButton::clicked, this, [this, quickPlaybackCombo] {
        startQuickPlayback(quickPlaybackCombo->currentData().toInt());
    });
    connect(pauseButton_, &QPushButton::clicked, this,
            [this] { playbackControl(NET_DVR_PLAYPAUSE); });
    connect(resumeButton_, &QPushButton::clicked, this,
            [this] { playbackControl(NET_DVR_PLAYRESTART); });
    connect(playbackSpeedCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { setPlaybackSpeed(playbackSpeedCombo_->currentData().toInt()); });
    connect(returnToLive, &QPushButton::clicked, this, &MainWindow::leavePlaybackMode);
    connect(exportSegment, &QPushButton::clicked, this, &MainWindow::exportPlaybackSegment);
    connect(playbackSlider_, &QSlider::sliderPressed, this, [this] {
        playbackSliderPressed_ = true;
    });
    connect(playbackSlider_, &QSlider::sliderMoved, this, [this](int seconds) {
        if (!playbackFrom_.isValid()) return;
        playbackCurrentLabel_->setText(
            QStringLiteral("定位 %1").arg(playbackFrom_.addSecs(seconds).toString("yyyy-MM-dd HH:mm:ss")));
        queueTimelineSeek(seconds);
    });
    connect(playbackSlider_, &QSlider::sliderReleased, this, &MainWindow::seekPlaybackFromTimeline);
    connect(stepBack, &QPushButton::clicked, this, [this, stepCombo] {
        stepPlayback(-stepCombo->currentData().toInt());
    });
    connect(stepForward, &QPushButton::clicked, this, [this, stepCombo] {
        stepPlayback(stepCombo->currentData().toInt());
    });
    connect(cycleCheck, &QCheckBox::toggled, this, [this, cycleInterval](bool enabled) {
        cycleInterval->setEnabled(enabled);
        if (enabled) {
            channelCycleTimer_->start(cycleInterval->currentData().toInt() * 1000);
            statusLabel_->setText(QStringLiteral("通道轮巡已开启"));
        } else {
            channelCycleTimer_->stop();
            statusLabel_->setText(QStringLiteral("通道轮巡已关闭"));
        }
    });
    connect(cycleInterval, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this, cycleInterval](int) {
        if (channelCycleTimer_->isActive()) {
            channelCycleTimer_->start(cycleInterval->currentData().toInt() * 1000);
        }
    });

    const auto bindPtz = [this](QPushButton *control, HikvisionClient::PtzAction action) {
        connect(control, &QPushButton::pressed, this, [this, action] { setPtz(action, false); });
        connect(control, &QPushButton::released, this, [this, action] { setPtz(action, true); });
    };
    bindPtz(left, HikvisionClient::PtzAction::Left);
    bindPtz(up, HikvisionClient::PtzAction::Up);
    bindPtz(down, HikvisionClient::PtzAction::Down);
    bindPtz(right, HikvisionClient::PtzAction::Right);
    bindPtz(zoomOut, HikvisionClient::PtzAction::ZoomOut);
    bindPtz(zoomIn, HikvisionClient::PtzAction::ZoomIn);

    applyLayout(layoutCount_);
}

int MainWindow::frameIntervalForLayout(int layoutCount)
{
    // Older Intel H55/Ironlake hosts hard-lock under sustained multi-channel
    // software decode + RGB conversion. Keep single-pane responsive and drop
    // the publish rate as the visible grid grows.
    if (layoutCount <= 1) return 100;
    if (layoutCount <= 4) return 250;
    if (layoutCount <= 9) return 400;
    return 500;
}

void MainWindow::scheduleRetireHiddenLiveSessions()
{
    if (!retiredLiveStopTimer_) return;
    retiredLiveChannels_.clear();
    for (VideoPane *pane : panes_) {
        if (!pane->isVisible() && client_.isLive(pane->channel())) {
            retiredLiveChannels_.push_back(pane->channel());
        }
    }
    if (!retiredLiveChannels_.isEmpty()) retiredLiveStopTimer_->start(25);
}

void MainWindow::applyLayout(int paneCount)
{
    if (panes_.isEmpty() || !gridLayout_) return;
    const quint64 generation = ++layoutGeneration_;
    layoutCount_ = std::clamp(paneCount, 1, 16);
    const int paneTotal = static_cast<int>(panes_.size());
    const int pageCount = std::max(1, (paneTotal + layoutCount_ - 1) / layoutCount_);
    channelPage_ = std::clamp(channelPage_, 0, pageCount - 1);
    const int first = channelPage_ * layoutCount_;
    const int last = std::min(first + layoutCount_, paneTotal);
    const int columns = std::max(1, static_cast<int>(std::ceil(std::sqrt(layoutCount_))));
    const int frameIntervalMs = frameIntervalForLayout(layoutCount_);

    for (int i = 0; i < panes_.size(); ++i) {
        VideoPane *pane = panes_.at(i);
        gridLayout_->removeWidget(pane);
        if (i < first || i >= last) {
            client_.setFramePublishing(pane->channel(), false);
            pane->setRenderingVisible(false);
            pane->hide();
            continue;
        }
        gridLayout_->addWidget(pane, (i - first) / columns, (i - first) % columns);
        pane->show();
        pane->setRenderingVisible(true);
        client_.setFramePublishing(pane->channel(), true, frameIntervalMs);
    }

    // Page/layout changes used to leave hidden live PlayM4 sessions running.
    // On weak CPUs that gradually accumulated all recorder channels and led to
    // hard freezes recovered only by the hardware watchdog reboot.
    if (!playbackMode_) scheduleRetireHiddenLiveSessions();

    if (activeIndex_ < first || activeIndex_ >= last) selectPane(panes_.at(first));
    if (pageLabel_) {
        pageLabel_->setText(QStringLiteral("%1–%2/%3")
                                .arg(panes_.at(first)->channel())
                                .arg(panes_.at(last - 1)->channel())
                                .arg(panes_.size()));
    }
    gridLayout_->invalidate();
    gridLayout_->activate();
    if (QWidget *host = gridLayout_->parentWidget()) {
        host->updateGeometry();
        host->update();
    }

    QTimer::singleShot(0, this, [this, first, last, generation] {
        if (generation != layoutGeneration_) return;
        if (client_.isLoggedIn() && config_.autoPreview && !playbackMode_) startAllLive();
    });
}

void MainWindow::changeChannelPage(int delta)
{
    if (liveSingleMode_ && singleViewStreamType_ >= 0 &&
        singleViewStreamType_ != config_.streamType) {
        if (VideoPane *pane = activePane()) {
            client_.stop(pane->channel());
            pane->clearVideoFrame();
        }
    }
    liveSingleMode_ = false;
    singleViewStreamType_ = config_.streamType;
    updateSingleStreamButton();
    const int paneTotal = static_cast<int>(panes_.size());
    const int pageCount = std::max(1, (paneTotal + layoutCount_ - 1) / layoutCount_);
    channelPage_ = (channelPage_ + delta + pageCount) % pageCount;
    applyLayout(layoutCount_);
}

void MainWindow::rebuildPanes(const QVector<int> &channels)
{
    if (channels.isEmpty() || !gridLayout_) return;
    QWidget *gridHost = gridLayout_->parentWidget();
    for (VideoPane *pane : panes_) {
        client_.stop(pane->channel());
        gridLayout_->removeWidget(pane);
        delete pane;
    }
    panes_.clear();
    activeIndex_ = 0;
    channelPage_ = 0;

    for (int channel : channels) {
        auto *pane = new VideoPane(channel, gridHost);
        pane->hide();
        panes_.push_back(pane);
        connect(pane, &VideoPane::selected, this, &MainWindow::selectPane);
        connect(pane, &VideoPane::doubleClicked, this, &MainWindow::togglePaneSingleView);
        connect(pane, &VideoPane::contextMenuRequested,
                this, &MainWindow::showPaneContextMenu);
        connect(pane, &VideoPane::nativeSizeChanged, this, [this, pane] {
            client_.notifyWindowChanged(pane->channel());
        });
    }
    panes_.front()->setActive(true);
    applyLayout(layoutCount_);
}

void MainWindow::selectPane(VideoPane *pane)
{
    for (int i = 0; i < panes_.size(); ++i) {
        const bool active = panes_.at(i) == pane;
        panes_.at(i)->setActive(active);
        if (active) activeIndex_ = i;
    }
}

void MainWindow::togglePaneSingleView(VideoPane *pane)
{
    if (!pane || playbackMode_) return;
    selectPane(pane);
    if (liveSingleMode_ && layoutCount_ == 1) {
        if (singleViewStreamType_ >= 0 && singleViewStreamType_ != config_.streamType &&
            client_.isLive(pane->channel())) {
            client_.stop(pane->channel());
            pane->clearVideoFrame();
        }
        liveSingleMode_ = false;
        singleViewStreamType_ = config_.streamType;
        updateSingleStreamButton();
        {
            const QSignalBlocker blocker(layoutCombo_);
            const int index = layoutCombo_->findData(liveSingleReturnLayout_);
            if (index >= 0) layoutCombo_->setCurrentIndex(index);
        }
        channelPage_ = liveSingleReturnPage_;
        applyLayout(liveSingleReturnLayout_);
        return;
    }

    liveSingleReturnLayout_ = layoutCount_;
    liveSingleReturnPage_ = channelPage_;
    liveSingleMode_ = true;
    singleViewStreamType_ = config_.streamType;
    {
        const QSignalBlocker blocker(layoutCombo_);
        const int index = layoutCombo_->findData(1);
        if (index >= 0) layoutCombo_->setCurrentIndex(index);
    }
    channelPage_ = activeIndex_;
    applyLayout(1);
    updateSingleStreamButton();
}

void MainWindow::toggleSingleViewStream()
{
    VideoPane *pane = activePane();
    if (!pane || !liveSingleMode_ || layoutCount_ != 1 || playbackMode_) {
        updateSingleStreamButton();
        return;
    }

    const int previousStreamType = singleViewStreamType_ == 0 ? 0 : 1;
    const int targetStreamType = previousStreamType == 0 ? 1 : 0;
    const QString targetName = targetStreamType == 0
        ? QStringLiteral("高清主码流") : QStringLiteral("流畅子码流");

    client_.stop(pane->channel());
    pane->clearVideoFrame();
    pane->setOverlayText(
        QStringLiteral("通道 %1\n正在切换%2…").arg(pane->channel()).arg(targetName));

    QString error;
    if (client_.startLive(pane->channel(), pane->videoWindowId(), targetStreamType, &error)) {
        singleViewStreamType_ = targetStreamType;
        client_.setFramePublishing(pane->channel(), true, 100);
        pane->setOverlayText({});
        statusLabel_->setText(
            QStringLiteral("通道 %1 当前使用%2").arg(pane->channel()).arg(targetName));
        updateSingleStreamButton();
        return;
    }

    QString fallbackError;
    if (client_.startLive(pane->channel(), pane->videoWindowId(), previousStreamType,
                          &fallbackError)) {
        client_.setFramePublishing(pane->channel(), true, 100);
        pane->setOverlayText({});
    } else {
        pane->setOverlayText(
            QStringLiteral("通道 %1\n通道不可用或无信号").arg(pane->channel()));
    }
    singleViewStreamType_ = previousStreamType;
    updateSingleStreamButton();
    showError(error.isEmpty() ? QStringLiteral("切换码流失败") : error);
}

void MainWindow::updateSingleStreamButton()
{
    if (!singleStreamButton_) return;
    const bool visible = liveSingleMode_ && layoutCount_ == 1 && !playbackMode_;
    singleStreamButton_->setVisible(visible);
    if (!visible) return;

    const bool mainStream = singleViewStreamType_ == 0;
    const QSignalBlocker blocker(singleStreamButton_);
    singleStreamButton_->setChecked(mainStream);
    singleStreamButton_->setText(mainStream
        ? QStringLiteral("高清主码流") : QStringLiteral("流畅子码流"));
}

VideoPane *MainWindow::activePane() const
{
    return activeIndex_ >= 0 && activeIndex_ < panes_.size() ? panes_.at(activeIndex_) : nullptr;
}

void MainWindow::showError(const QString &message)
{
    statusLabel_->setText(message);
    QMessageBox::warning(this, QStringLiteral("操作失败"), message);
}

void MainWindow::attemptLogin()
{
    if (client_.isLoggedIn()) {
        loginRetryTimer_->stop();
        return;
    }

    if (config_.deviceAddress.isEmpty() || config_.password.isEmpty()) {
        loginRetryTimer_->stop();
        statusLabel_->setText(QStringLiteral("尚未配置录像机，请点击“搜索设备”并输入设备密码"));
        for (VideoPane *pane : panes_) {
            pane->setOverlayText(QStringLiteral("通道 %1\n等待选择录像机").arg(pane->channel()));
        }
        return;
    }

    QString error;
    if (!client_.login(config_, &error)) {
        statusLabel_->setText(QStringLiteral("%1；10 秒后重试").arg(error));
        for (VideoPane *pane : panes_) {
            pane->setOverlayText(QStringLiteral("通道 %1\n设备离线，等待重连").arg(pane->channel()));
        }
        if (!loginRetryTimer_->isActive()) loginRetryTimer_->start();
        return;
    }

    loginRetryTimer_->stop();
    const QDateTime deviceNow = client_.deviceDateTime();
    if (deviceNow.isValid()) {
        toEdit_->setDateTime(deviceNow);
        fromEdit_->setDateTime(deviceNow.addSecs(-3600));
    }
    bool rebuiltChannels = false;
    if (config_.autoChannels) {
        const QVector<int> detectedChannels = client_.deviceChannels();
        QVector<int> currentChannels;
        currentChannels.reserve(panes_.size());
        for (VideoPane *pane : panes_) currentChannels.push_back(pane->channel());
        if (!detectedChannels.isEmpty() && detectedChannels != currentChannels) {
            rebuildPanes(detectedChannels);
            rebuiltChannels = true;
        }
    }
    statusLabel_->setText(QStringLiteral("已连接 %1:%2").arg(config_.deviceAddress).arg(config_.devicePort));
    if (config_.autoPreview && !rebuiltChannels) {
        QTimer::singleShot(100, this, &MainWindow::startAllLive);
    }
}

void MainWindow::openDeviceSearch()
{
    DeviceSearchDialog dialog(config_.username, config_.password,
                              config_.verificationCode, this);
    if (dialog.exec() != QDialog::Accepted) return;

    const DiscoveredDevice device = dialog.selectedDevice();
    if (device.address.isEmpty()) return;

    loginRetryTimer_->stop();
    client_.shutdown();
    config_.deviceAddress = device.address;
    config_.devicePort = device.sdkPort;
    config_.username = dialog.username();
    config_.password = dialog.password();
    config_.verificationCode = dialog.verificationCode();

    if (dialog.saveAsDefault()) {
        QString saveError;
        if (!config_.saveDeviceSelection(dialog.savePassword(), &saveError)) {
            QMessageBox::warning(this, QStringLiteral("保存失败"),
                                 saveError + QStringLiteral("\n本次仍将临时连接所选设备。"));
        }
    }

    QString error;
    if (!client_.initialize(config_, &error)) {
        showError(error);
        return;
    }
    statusLabel_->setText(QStringLiteral("正在连接所选设备 %1…").arg(config_.deviceAddress));
    attemptLogin();
}

void MainWindow::requestStreamVerificationCode()
{
    if (verificationPromptOpen_ || !config_.verificationCode.isEmpty()) return;
    verificationPromptOpen_ = true;
    for (VideoPane *pane : panes_) {
        client_.stop(pane->channel());
        if (pane->isVisible()) {
            pane->setOverlayText(QStringLiteral("通道 %1\n等待输入录像机验证码").arg(pane->channel()));
        }
    }
    bool accepted = false;
    const QString code = QInputDialog::getText(
        this, QStringLiteral("输入录像机验证码"),
        QStringLiteral("录像机已开启视频加密。请输入机身标签上的验证码："),
        QLineEdit::Password, {}, &accepted).trimmed();
    verificationPromptOpen_ = false;
    if (!accepted || code.isEmpty()) {
        statusLabel_->setText(QStringLiteral("录像机视频已加密；输入机身标签验证码后才能显示画面"));
        return;
    }
    if (code.toLatin1().size() > 16) {
        QMessageBox::warning(this, QStringLiteral("验证码无效"),
                             QStringLiteral("录像机验证码不能超过 16 个字符，请重新输入。"));
        QTimer::singleShot(0, this, &MainWindow::requestStreamVerificationCode);
        return;
    }

    config_.verificationCode = code;
    QString saveError;
    if (!config_.saveDeviceSelection(true, &saveError)) {
        QMessageBox::warning(this, QStringLiteral("保存失败"),
                             saveError + QStringLiteral("\n本次仍会使用刚输入的验证码。"));
    }
    statusLabel_->setText(QStringLiteral("验证码已保存，正在重新连接并解密视频…"));
    QTimer::singleShot(0, this, &MainWindow::reconnectDevice);
}

void MainWindow::reconnectDevice()
{
    loginRetryTimer_->stop();
    client_.shutdown();
    QString error;
    if (!client_.initialize(config_, &error)) {
        showError(error);
        return;
    }
    statusLabel_->setText(QStringLiteral("正在重新连接 %1…").arg(config_.deviceAddress));
    attemptLogin();
}

void MainWindow::requestKeyFrame()
{
    VideoPane *pane = activePane();
    if (!pane) return;
    QString error;
    if (!client_.requestKeyFrame(pane->channel(), config_.streamType, &error)) {
        showError(error);
        return;
    }
    statusLabel_->setText(QStringLiteral("已请求通道 %1 刷新关键帧").arg(pane->channel()));
}

void MainWindow::requestPowerAction(const QString &action)
{
    const bool reboot = action == QStringLiteral("reboot");
    const QString operation = reboot ? QStringLiteral("重启") : QStringLiteral("关机");
    const auto answer = QMessageBox::question(
        this, operation + QStringLiteral("确认"),
        QStringLiteral("确定要%1当前监控终端吗？当前预览和回放会停止。").arg(operation),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes) return;

    const QString sudoPath = QStandardPaths::findExecutable(QStringLiteral("sudo"));
    const QString helper = QStringLiteral("/usr/local/libexec/hikvision-kiosk-power");
    if (sudoPath.isEmpty() || !QFileInfo::exists(helper)) {
        showError(QStringLiteral("无法执行%1；请检查 sudo 和电源控制辅助程序是否已正确安装。").arg(operation));
        return;
    }

    loginRetryTimer_->stop();
    client_.shutdown();
    if (!QProcess::startDetached(sudoPath, {QStringLiteral("-n"), helper, action})) {
        showError(QStringLiteral("无法执行%1；请检查 sudo 授权配置。").arg(operation));
        reconnectDevice();
    }
}

void MainWindow::updateBranding()
{
    const QString fixedTitle = config_.title + QStringLiteral("  design by 圭亿科技");
    setWindowTitle(fixedTitle);
    if (titleLabel_) titleLabel_->setText(fixedTitle);
    if (!logoLabel_) return;
    QPixmap logo(config_.logoPath);
    if (logo.isNull()) {
        logoLabel_->clear();
        logoLabel_->hide();
    } else {
        logoLabel_->setPixmap(logo.scaled(42, 34, Qt::KeepAspectRatio,
                                          Qt::SmoothTransformation));
        logoLabel_->show();
    }
}

void MainWindow::openSettings()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("终端设置"));
    dialog.resize(560, 520);
    auto *form = new QFormLayout(&dialog);

    auto *title = new QLineEdit(config_.title, &dialog);
    auto *logoPath = new QLineEdit(config_.logoPath, &dialog);
    auto *logoRow = new QWidget(&dialog);
    auto *logoLayout = new QHBoxLayout(logoRow);
    logoLayout->setContentsMargins(0, 0, 0, 0);
    auto *browseLogo = button(QStringLiteral("选择…"), logoRow);
    logoLayout->addWidget(logoPath, 1);
    logoLayout->addWidget(browseLogo);

    auto *address = new QLineEdit(config_.deviceAddress, &dialog);
    auto *port = new QSpinBox(&dialog);
    port->setRange(1, 65535);
    port->setValue(config_.devicePort);
    auto *username = new QLineEdit(config_.username, &dialog);
    auto *password = new QLineEdit(&dialog);
    password->setEchoMode(QLineEdit::Password);
    password->setPlaceholderText(QStringLiteral("留空保持当前密码"));
    auto *verification = new QLineEdit(&dialog);
    verification->setEchoMode(QLineEdit::Password);
    verification->setPlaceholderText(QStringLiteral("留空保持当前验证码"));
    auto *saveCredentials = new QCheckBox(QStringLiteral("保存密码和验证码"), &dialog);
    saveCredentials->setChecked(true);

    auto *stream = new QComboBox(&dialog);
    stream->addItem(QStringLiteral("主码流（高清）"), 0);
    stream->addItem(QStringLiteral("子码流（多画面推荐）"), 1);
    stream->setCurrentIndex(std::max(0, stream->findData(config_.streamType)));
    auto *defaultLayout = new QComboBox(&dialog);
    defaultLayout->addItem(QStringLiteral("1 画面"), 1);
    defaultLayout->addItem(QStringLiteral("4 画面"), 4);
    defaultLayout->addItem(QStringLiteral("9 画面"), 9);
    defaultLayout->addItem(QStringLiteral("16 画面"), 16);
    defaultLayout->setCurrentIndex(
        std::max(0, defaultLayout->findData(config_.defaultLayout)));
    auto *autoPreview = new QCheckBox(QStringLiteral("登录后自动预览"), &dialog);
    autoPreview->setChecked(config_.autoPreview);
    auto *fullscreen = new QCheckBox(QStringLiteral("启动后全屏"), &dialog);
    fullscreen->setChecked(config_.fullscreen);
    auto *showCursor = new QCheckBox(QStringLiteral("显示鼠标指针"), &dialog);
    showCursor->setChecked(config_.showCursor);

    form->addRow(QStringLiteral("主界面标题"), title);
    form->addRow(QStringLiteral("Logo 图片"), logoRow);
    form->addRow(QStringLiteral("录像机 IP"), address);
    form->addRow(QStringLiteral("服务端口"), port);
    form->addRow(QStringLiteral("用户名"), username);
    form->addRow(QStringLiteral("密码"), password);
    form->addRow(QStringLiteral("码流验证码"), verification);
    form->addRow(QString(), saveCredentials);
    form->addRow(QStringLiteral("预览码流"), stream);
    form->addRow(QStringLiteral("默认启动布局"), defaultLayout);
    form->addRow(QString(), autoPreview);
    form->addRow(QString(), fullscreen);
    form->addRow(QString(), showCursor);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel,
                                         Qt::Horizontal, &dialog);
    buttons->button(QDialogButtonBox::Save)->setText(QStringLiteral("保存并应用"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(browseLogo, &QPushButton::clicked, &dialog, [this, logoPath] {
        const QString chosen = QFileDialog::getOpenFileName(
            this, QStringLiteral("选择 Logo 图片"), logoPath->text(),
            QStringLiteral("图片文件 (*.png *.jpg *.jpeg *.bmp *.svg)"));
        if (!chosen.isEmpty()) logoPath->setText(chosen);
    });
    if (dialog.exec() != QDialog::Accepted) return;

    if (title->text().trimmed().isEmpty() || address->text().trimmed().isEmpty() ||
        username->text().trimmed().isEmpty()) {
        showError(QStringLiteral("标题、录像机 IP 和用户名不能为空"));
        return;
    }
    if (!logoPath->text().trimmed().isEmpty() && !QFileInfo::exists(logoPath->text().trimmed())) {
        showError(QStringLiteral("选择的 Logo 图片不存在"));
        return;
    }

    const bool reconnectRequired = config_.deviceAddress != address->text().trimmed() ||
        config_.devicePort != port->value() || config_.username != username->text().trimmed() ||
        !password->text().isEmpty() || !verification->text().isEmpty();
    const bool streamChanged = config_.streamType != stream->currentData().toInt();
    config_.title = title->text().trimmed();
    config_.logoPath = logoPath->text().trimmed();
    config_.deviceAddress = address->text().trimmed();
    config_.devicePort = static_cast<quint16>(port->value());
    config_.username = username->text().trimmed();
    if (!password->text().isEmpty()) config_.password = password->text();
    if (!verification->text().isEmpty()) config_.verificationCode = verification->text();
    config_.streamType = stream->currentData().toInt();
    config_.defaultLayout = defaultLayout->currentData().toInt();
    config_.autoPreview = autoPreview->isChecked();
    config_.fullscreen = fullscreen->isChecked();
    config_.showCursor = showCursor->isChecked();

    QString error;
    if (!config_.saveUiSettings(&error) ||
        !config_.saveDeviceSelection(saveCredentials->isChecked(), &error)) {
        showError(error);
        return;
    }
    updateBranding();
    if (config_.showCursor) QApplication::restoreOverrideCursor();
    else QApplication::setOverrideCursor(Qt::BlankCursor);
    setFullscreenMode(config_.fullscreen);
    if (!playbackMode_ && layoutCount_ != config_.defaultLayout) {
        const QSignalBlocker blocker(layoutCombo_);
        const int index = layoutCombo_->findData(config_.defaultLayout);
        if (index >= 0) layoutCombo_->setCurrentIndex(index);
        applyLayout(config_.defaultLayout);
    }
    statusLabel_->setText(QStringLiteral("设置已保存并应用"));
    if (reconnectRequired) reconnectDevice();
    else if (streamChanged && !playbackMode_) startAllLive();
}

void MainWindow::sampleNetworkTraffic()
{
    QFile file(QStringLiteral("/proc/net/dev"));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return;
    quint64 rxBytes = 0;
    quint64 txBytes = 0;
    // procfs reports a nominal size of zero, so QTextStream::atEnd() may be
    // true before the virtual file is read. readAll() forces the kernel data
    // to be consumed first.
    const QList<QByteArray> lines = file.readAll().split('\n');
    for (const QByteArray &line : lines) {
        const int colon = line.indexOf(':');
        if (colon < 0 || line.left(colon).trimmed() == QByteArray("lo")) continue;
        const QList<QByteArray> fields = line.mid(colon + 1).simplified().split(' ');
        if (fields.size() < 16) continue;
        bool rxOk = false;
        bool txOk = false;
        const quint64 rx = fields.at(0).toULongLong(&rxOk);
        const quint64 tx = fields.at(8).toULongLong(&txOk);
        if (rxOk) rxBytes += rx;
        if (txOk) txBytes += tx;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (networkRateLabel_) {
        QString rxRate = QStringLiteral("0 B/s");
        QString txRate = QStringLiteral("0 B/s");
        if (previousNetworkSampleMs_ > 0 && now > previousNetworkSampleMs_ &&
            rxBytes >= previousRxBytes_ && txBytes >= previousTxBytes_) {
            const double seconds = (now - previousNetworkSampleMs_) / 1000.0;
            rxRate = trafficRate((rxBytes - previousRxBytes_) / seconds);
            txRate = trafficRate((txBytes - previousTxBytes_) / seconds);
        }
        networkRateLabel_->setText(QStringLiteral("IP %1   ↓ %2  ↑ %3")
                                       .arg(primaryIpv4Address(), rxRate, txRate));
    }
    previousRxBytes_ = rxBytes;
    previousTxBytes_ = txBytes;
    previousNetworkSampleMs_ = now;
}

void MainWindow::startAllLive()
{
    if (playbackMode_) {
        leavePlaybackMode();
        return;
    }
    int active = 0;
    const int frameIntervalMs = frameIntervalForLayout(layoutCount_);
    const int liveStreamType = liveSingleMode_ && singleViewStreamType_ >= 0
        ? singleViewStreamType_ : config_.streamType;
    for (VideoPane *pane : panes_) {
        if (!pane->isVisible()) continue;
        if (client_.isLive(pane->channel())) {
            client_.setFramePublishing(pane->channel(), true, frameIntervalMs);
            ++active;
            continue;
        }
        QString error;
        pane->clearVideoFrame();
        pane->setOverlayText(QStringLiteral("通道 %1\n正在连接…").arg(pane->channel()));
        if (client_.startLive(pane->channel(), pane->videoWindowId(), liveStreamType, &error)) {
            client_.setFramePublishing(pane->channel(), true, frameIntervalMs);
            pane->setOverlayText({});
            ++active;
        } else {
            qWarning().noquote() << error;
            pane->setOverlayText(
                QStringLiteral("通道 %1\n通道不可用或无信号").arg(pane->channel()));
            statusLabel_->setText(
                QStringLiteral("通道 %1 不可用或无信号").arg(pane->channel()));
        }
        // A recorder with many channels may take longer than the watchdog
        // interval to start in aggregate. Keep timers and frame delivery alive
        // between channels without accepting layout-changing user input.
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 5);
    }
    if (active > 0) {
        statusLabel_->setText(QStringLiteral("当前布局正在实时预览（%1 路）").arg(active));
    }
}

void MainWindow::startSelectedLive()
{
    if (playbackMode_) {
        leavePlaybackMode();
        return;
    }
    VideoPane *pane = activePane();
    if (!pane) return;
    pane->clearVideoFrame();
    QString error;
    const int liveStreamType = liveSingleMode_ && singleViewStreamType_ >= 0
        ? singleViewStreamType_ : config_.streamType;
    if (!client_.startLive(pane->channel(), pane->videoWindowId(), liveStreamType, &error)) {
        qWarning().noquote() << error;
        pane->setOverlayText(
            QStringLiteral("通道 %1\n通道不可用或无信号").arg(pane->channel()));
        statusLabel_->setText(
            QStringLiteral("通道 %1 不可用或无信号").arg(pane->channel()));
    } else {
        client_.setFramePublishing(pane->channel(), true,
                                   frameIntervalForLayout(layoutCount_));
        pane->setOverlayText({});
        statusLabel_->setText(QStringLiteral("通道 %1 正在实时预览").arg(pane->channel()));
    }
}

void MainWindow::startSelectedPlayback()
{
    VideoPane *pane = activePane();
    if (!pane) return;
    if (!fromEdit_->dateTime().isValid() || !toEdit_->dateTime().isValid() ||
        fromEdit_->dateTime() >= toEdit_->dateTime()) {
        showError(QStringLiteral("回放起止时间无效"));
        return;
    }
    enterPlaybackMode(pane);
    pane->clearVideoFrame();
    QString error;
    if (!client_.startPlayback(pane->channel(), pane->videoWindowId(), fromEdit_->dateTime(),
                               toEdit_->dateTime(), &error)) {
        showError(error);
        leavePlaybackMode();
    } else {
        pane->setOverlayText({});
        playbackChannel_ = pane->channel();
        playbackFrom_ = fromEdit_->dateTime();
        playbackTo_ = toEdit_->dateTime();
        const qint64 duration = playbackFrom_.secsTo(playbackTo_);
        playbackSlider_->setRange(0, static_cast<int>(std::min<qint64>(duration, 2147483647)));
        playbackSlider_->setValue(0);
        playbackStartLabel_->setText(playbackFrom_.toString("MM-dd HH:mm:ss"));
        playbackEndLabel_->setText(playbackTo_.toString("MM-dd HH:mm:ss"));
        playbackCurrentLabel_->setText(
            QStringLiteral("当前 %1").arg(playbackFrom_.toString("yyyy-MM-dd HH:mm:ss")));
        playbackBar_->show();
        playbackUiTimer_->start();
        const QSignalBlocker blocker(playbackSpeedCombo_);
        playbackSpeedCombo_->setCurrentIndex(2);
        statusLabel_->setText(QStringLiteral("通道 %1 正在回放").arg(pane->channel()));
    }
}

void MainWindow::startQuickPlayback(int seconds)
{
    if (seconds <= 0) return;
    QString error;
    const QDateTime end = client_.currentDeviceDateTime(&error);
    if (!end.isValid()) {
        showError(error.isEmpty() ? QStringLiteral("无法读取录像机当前时间") : error);
        return;
    }
    fromEdit_->setDateTime(end.addSecs(-seconds));
    toEdit_->setDateTime(end);
    startSelectedPlayback();
}

void MainWindow::enterPlaybackMode(VideoPane *pane)
{
    if (!pane) return;
    if (!playbackMode_) {
        previousLayoutCount_ = layoutCount_;
        previousChannelPage_ = channelPage_;
    }
    selectPane(pane);
    playbackMode_ = true;
    singleViewStreamType_ = config_.streamType;
    updateSingleStreamButton();
    layoutCombo_->setEnabled(false);
    pauseButton_->setEnabled(true);
    resumeButton_->setEnabled(true);
    playbackSpeedCombo_->setEnabled(true);
    {
        const QSignalBlocker blocker(layoutCombo_);
        const int onePaneIndex = layoutCombo_->findData(1);
        if (onePaneIndex >= 0) layoutCombo_->setCurrentIndex(onePaneIndex);
    }
    channelPage_ = activeIndex_;
    applyLayout(1);
    // applyLayout skips retirement while playbackMode_ is already true, so
    // explicitly drain the other live sessions after the single pane is shown.
    scheduleRetireHiddenLiveSessions();
}

void MainWindow::leavePlaybackMode()
{
    if (!playbackMode_) return;
    retiredLiveStopTimer_->stop();
    retiredLiveChannels_.clear();
    const int channel = playbackChannel_;
    if (channel >= 0) client_.stop(channel);
    playbackMode_ = false;
    playbackChannel_ = -1;
    playbackFrom_ = {};
    playbackTo_ = {};
    playbackSliderPressed_ = false;
    pendingSeekSeconds_ = -1;
    timelineSeekTimer_->stop();
    playbackUiTimer_->stop();
    playbackBar_->hide();
    layoutCombo_->setEnabled(true);
    pauseButton_->setEnabled(false);
    resumeButton_->setEnabled(false);
    playbackSpeedCombo_->setEnabled(false);
    {
        const QSignalBlocker blocker(layoutCombo_);
        const int restoredIndex = layoutCombo_->findData(previousLayoutCount_);
        if (restoredIndex >= 0) layoutCombo_->setCurrentIndex(restoredIndex);
    }
    channelPage_ = previousChannelPage_;
    applyLayout(previousLayoutCount_);
    updateSingleStreamButton();
}

void MainWindow::updatePlaybackTimeline()
{
    if (!playbackMode_ || playbackChannel_ < 0 || playbackSliderPressed_) return;
    const QDateTime current = client_.playbackDateTime(playbackChannel_);
    if (!current.isValid() || current < playbackFrom_ || current > playbackTo_) return;
    playbackSlider_->setValue(static_cast<int>(playbackFrom_.secsTo(current)));
    playbackCurrentLabel_->setText(
        QStringLiteral("当前 %1").arg(current.toString("yyyy-MM-dd HH:mm:ss")));
}

bool MainWindow::restartPlaybackAt(int seconds, bool showDialog)
{
    if (!playbackMode_ || playbackChannel_ < 0 || !playbackFrom_.isValid() ||
        !playbackTo_.isValid()) {
        return false;
    }
    VideoPane *pane = activePane();
    if (!pane) return false;

    // The SDK requires begin < end. Keep an end-of-range click inside the
    // requested interval so the last second can still be displayed.
    const int maximum = std::max(playbackSlider_->minimum(), playbackSlider_->maximum() - 1);
    seconds = std::clamp(seconds, playbackSlider_->minimum(), maximum);
    const QDateTime target = playbackFrom_.addSecs(seconds);
    pane->clearVideoFrame();
    pane->setOverlayText(QStringLiteral("通道 %1\n正在定位…").arg(playbackChannel_));

    QString error;
    if (!client_.startPlayback(playbackChannel_, pane->videoWindowId(), target,
                               playbackTo_, &error)) {
        pane->setOverlayText(QStringLiteral("通道 %1\n%2").arg(playbackChannel_).arg(error));
        if (showDialog) showError(error);
        else statusLabel_->setText(error);
        return false;
    }
    pane->setOverlayText({});

    // A newly created playback handle starts at 1x. Preserve the speed chosen
    // by the user across timeline clicks, dragging and step operations.
    const int speedStep = playbackSpeedCombo_->currentData().toInt();
    QString speedError;
    if (!client_.playbackCommand(playbackChannel_, NET_DVR_PLAYNORMAL, &speedError)) {
        statusLabel_->setText(speedError);
    } else {
        const unsigned int command = speedStep > 0 ? NET_DVR_PLAYFAST : NET_DVR_PLAYSLOW;
        for (int step = 0; step < std::abs(speedStep); ++step) {
            if (!client_.playbackCommand(playbackChannel_, command, &speedError)) {
                statusLabel_->setText(speedError);
                break;
            }
        }
    }

    playbackSlider_->setValue(seconds);
    playbackCurrentLabel_->setText(
        QStringLiteral("当前 %1").arg(target.toString("yyyy-MM-dd HH:mm:ss")));
    return true;
}

void MainWindow::seekPlaybackFromTimeline()
{
    playbackSliderPressed_ = false;
    pendingSeekSeconds_ = -1;
    timelineSeekTimer_->stop();
    if (!playbackMode_ || playbackChannel_ < 0) return;
    const int seconds = playbackSlider_->value();
    const QDateTime target = playbackFrom_.addSecs(seconds);
    QString error;
    if (!client_.seekPlayback(playbackChannel_, target, &error) &&
        !restartPlaybackAt(seconds, true)) return;
    playbackSlider_->setValue(seconds);
    playbackCurrentLabel_->setText(
        QStringLiteral("当前 %1").arg(target.toString("yyyy-MM-dd HH:mm:ss")));
    statusLabel_->setText(QStringLiteral("通道 %1 已定位到 %2")
                              .arg(playbackChannel_)
                              .arg(target.toString("yyyy-MM-dd HH:mm:ss")));
}

void MainWindow::stepPlayback(int seconds)
{
    if (!playbackMode_ || playbackChannel_ < 0 || seconds == 0) return;
    const int target = std::clamp(playbackSlider_->value() + seconds,
                                  playbackSlider_->minimum(), playbackSlider_->maximum());
    playbackSlider_->setValue(target);
    playbackSliderPressed_ = false;
    seekPlaybackFromTimeline();
}

void MainWindow::queueTimelineSeek(int seconds)
{
    if (!playbackMode_ || playbackChannel_ < 0 || !playbackSliderPressed_) return;
    pendingSeekSeconds_ = seconds;
    if (!timelineSeekTimer_->isActive()) timelineSeekTimer_->start();
}

void MainWindow::performQueuedTimelineSeek()
{
    if (!playbackMode_ || playbackChannel_ < 0 || pendingSeekSeconds_ < 0) {
        if (!playbackSliderPressed_) timelineSeekTimer_->stop();
        return;
    }
    const int seconds = pendingSeekSeconds_;
    pendingSeekSeconds_ = -1;
    const QDateTime target = playbackFrom_.addSecs(seconds);
    QString error;
    if (client_.seekPlayback(playbackChannel_, target, &error)) {
        playbackCurrentLabel_->setText(
            QStringLiteral("预览 %1").arg(target.toString("yyyy-MM-dd HH:mm:ss")));
    } else if (!error.isEmpty()) {
        statusLabel_->setText(error);
    }
    if (!playbackSliderPressed_ && pendingSeekSeconds_ < 0) timelineSeekTimer_->stop();
}

bool MainWindow::canSelectPaneChannel() const
{
    return !playbackMode_
        && channelCycleTimer_
        && !channelCycleTimer_->isActive()
        && panes_.size() > layoutCount_;
}

void MainWindow::assignPaneChannel(VideoPane *pane, int channel)
{
    if (!pane || !canSelectPaneChannel() || pane->channel() == channel) return;

    const int from = panes_.indexOf(pane);
    int to = -1;
    for (int i = 0; i < panes_.size(); ++i) {
        if (panes_.at(i)->channel() == channel) {
            to = i;
            break;
        }
    }
    if (from < 0 || to < 0 || from == to) return;

    // Swap pane slots so the clicked grid cell shows the chosen channel while
    // the displaced channel moves to the other pane's page/slot.
    std::swap(panes_[from], panes_[to]);
    activeIndex_ = from;
    if (liveSingleMode_ && layoutCount_ == 1) channelPage_ = from;
    selectPane(panes_.at(from));
    applyLayout(layoutCount_);
    statusLabel_->setText(QStringLiteral("画面已切换为%1").arg(client_.channelTitle(channel)));
}

void MainWindow::showPaneContextMenu(VideoPane *pane, const QPoint &globalPosition)
{
    if (!pane) return;
    selectPane(pane);
    QMenu menu(this);
    QAction *live = menu.addAction(QStringLiteral("实时预览"));
    QAction *singleView = menu.addAction(layoutCount_ == 1 && liveSingleMode_
        ? QStringLiteral("返回多画面") : QStringLiteral("切换为单画面"));

    QVector<QPair<QAction *, int>> channelActions;
    if (canSelectPaneChannel()) {
        QMenu *channelMenu = menu.addMenu(QStringLiteral("选择通道"));
        QVector<int> channels;
        channels.reserve(panes_.size());
        for (VideoPane *candidate : panes_) channels.push_back(candidate->channel());
        std::sort(channels.begin(), channels.end());
        for (int channel : channels) {
            QAction *action = channelMenu->addAction(client_.channelTitle(channel));
            action->setCheckable(true);
            action->setChecked(channel == pane->channel());
            action->setEnabled(channel != pane->channel());
            channelActions.push_back({action, channel});
        }
    }

    QMenu *recent = menu.addMenu(QStringLiteral("回放最近时间"));
    QVector<QPair<QAction *, int>> recentActions;
    const QVector<QPair<QString, int>> recentRanges = {
        {QStringLiteral("最近 15 分钟"), 15 * 60},
        {QStringLiteral("最近 30 分钟"), 30 * 60},
        {QStringLiteral("最近 1 小时"), 3600},
        {QStringLiteral("最近 3 小时"), 3 * 3600},
        {QStringLiteral("最近 6 小时"), 6 * 3600},
        {QStringLiteral("最近 12 小时"), 12 * 3600},
        {QStringLiteral("最近 1 天"), 24 * 3600},
    };
    for (const auto &range : recentRanges) {
        recentActions.push_back({recent->addAction(range.first), range.second});
    }
    QAction *customPlayback = menu.addAction(QStringLiteral("按界面起止时间回放"));
    menu.addSeparator();
    QAction *pause = menu.addAction(QStringLiteral("暂停回放"));
    QAction *resume = menu.addAction(QStringLiteral("继续回放"));
    QMenu *speed = menu.addMenu(QStringLiteral("回放速度"));
    QVector<QAction *> speedActions;
    for (int index = 0; index < playbackSpeedCombo_->count(); ++index) {
        QAction *action = speed->addAction(playbackSpeedCombo_->itemText(index));
        action->setData(playbackSpeedCombo_->itemData(index));
        speedActions.push_back(action);
    }
    QAction *exportAction = menu.addAction(QStringLiteral("导出时间段到外部存储"));
    QAction *snapshotAction = menu.addAction(QStringLiteral("抓取当前画面"));
    QAction *returnAction = menu.addAction(QStringLiteral("停止回放并返回多画面"));
    singleView->setEnabled(!playbackMode_);
    pause->setEnabled(playbackMode_ && pane->channel() == playbackChannel_);
    resume->setEnabled(pause->isEnabled());
    speed->setEnabled(pause->isEnabled());
    exportAction->setEnabled(pause->isEnabled());
    returnAction->setEnabled(playbackMode_);

    QAction *chosen = menu.exec(globalPosition);
    if (!chosen) return;
    if (chosen == live) {
        if (playbackMode_) leavePlaybackMode();
        else startSelectedLive();
    } else if (chosen == singleView) {
        togglePaneSingleView(pane);
    } else if (chosen == customPlayback) {
        startSelectedPlayback();
    } else if (chosen == pause) {
        playbackControl(NET_DVR_PLAYPAUSE);
    } else if (chosen == resume) {
        playbackControl(NET_DVR_PLAYRESTART);
    } else if (chosen == exportAction) {
        exportPlaybackSegment();
    } else if (chosen == snapshotAction) {
        takeSnapshot();
    } else if (chosen == returnAction) {
        leavePlaybackMode();
    } else if (speedActions.contains(chosen)) {
        const int comboIndex = playbackSpeedCombo_->findData(chosen->data());
        if (comboIndex >= 0) playbackSpeedCombo_->setCurrentIndex(comboIndex);
    } else {
        for (const auto &channelAction : channelActions) {
            if (chosen == channelAction.first) {
                assignPaneChannel(pane, channelAction.second);
                return;
            }
        }
        for (const auto &range : recentActions) {
            if (chosen == range.first) {
                startQuickPlayback(range.second);
                break;
            }
        }
    }
}

void MainWindow::exportPlaybackSegment()
{
    if (!playbackMode_ || playbackChannel_ < 0) {
        showError(QStringLiteral("请先进入单画面回放，再选择要导出的时间段"));
        return;
    }

    struct StorageChoice { QString label; QString root; };
    QVector<StorageChoice> choices;
    for (const QStorageInfo &storage : QStorageInfo::mountedVolumes()) {
        const QString root = QDir::cleanPath(storage.rootPath());
        const bool externalPath = root.startsWith("/media/") || root.startsWith("/run/media/") ||
                                  root == "/mnt" || root.startsWith("/mnt/");
        if (!externalPath || !storage.isReady() || storage.isReadOnly()) continue;
        const QString name = storage.displayName().isEmpty() ? root : storage.displayName();
        const double freeGb = static_cast<double>(storage.bytesAvailable()) /
                              (1024.0 * 1024.0 * 1024.0);
        choices.push_back({QStringLiteral("%1（%2，可用 %3 GB）")
                               .arg(name, root).arg(freeGb, 0, 'f', 1), root});
    }
    if (choices.isEmpty()) {
        QMessageBox::information(
            this, QStringLiteral("未发现外部存储"),
            QStringLiteral("请插入并挂载 U 盘或移动硬盘。程序支持写入 /media、/run/media 或 /mnt 下的可写设备。"));
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("导出时间线录像"));
    auto *layout = new QFormLayout(&dialog);
    auto *start = new CompactDateTimeEdit(QDateTime::currentDateTime(), &dialog);
    auto *end = new CompactDateTimeEdit(QDateTime::currentDateTime(), &dialog);
    start->setDisplayFormat("yyyy-MM-dd HH:mm:ss");
    end->setDisplayFormat("yyyy-MM-dd HH:mm:ss");
    const QDateTime current = playbackFrom_.addSecs(playbackSlider_->value());
    start->setDateTime(current);
    end->setDateTime(std::min(current.addSecs(300), playbackTo_));
    start->setMinimumDateTime(playbackFrom_);
    start->setMaximumDateTime(playbackTo_);
    end->setMinimumDateTime(playbackFrom_);
    end->setMaximumDateTime(playbackTo_);
    auto *storageCombo = new QComboBox(&dialog);
    for (const StorageChoice &choice : choices) storageCombo->addItem(choice.label, choice.root);
    layout->addRow(QStringLiteral("开始时间"), start);
    layout->addRow(QStringLiteral("结束时间"), end);
    layout->addRow(QStringLiteral("外部存储"), storageCombo);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel,
                                         Qt::Horizontal, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("开始导出"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addRow(buttons);
    if (dialog.exec() != QDialog::Accepted) return;
    if (start->dateTime() >= end->dateTime()) {
        showError(QStringLiteral("导出结束时间必须晚于开始时间"));
        return;
    }

    const QString baseName = QStringLiteral("ch%1_%2-%3.ps")
        .arg(playbackChannel_)
        .arg(start->dateTime().toString("yyyyMMdd_HHmmss"))
        .arg(end->dateTime().toString("yyyyMMdd_HHmmss"));
    QString output = QDir(storageCombo->currentData().toString()).filePath(baseName);
    for (int suffix = 1; QFileInfo::exists(output); ++suffix) {
        output = QDir(storageCombo->currentData().toString())
                     .filePath(QFileInfo(baseName).completeBaseName() +
                               QStringLiteral("_%1.ps").arg(suffix));
    }
    QString error;
    if (!client_.startExport(playbackChannel_, start->dateTime(), end->dateTime(), output, &error)) {
        showError(error);
        return;
    }
    exportFileName_ = output;
    exportProgressDialog_ = new QProgressDialog(
        QStringLiteral("正在从录像机导出录像到外部存储…"), QStringLiteral("取消导出"),
        0, 0, this);
    exportProgressDialog_->setWindowTitle(QStringLiteral("录像导出"));
    exportProgressDialog_->setWindowModality(Qt::WindowModal);
    exportProgressDialog_->setAutoClose(false);
    exportProgressDialog_->show();
    connect(exportProgressDialog_, &QProgressDialog::canceled, this, [this] {
        exportTimer_->stop();
        client_.stopExport();
        statusLabel_->setText(QStringLiteral("录像导出已取消"));
        if (exportProgressDialog_) {
            exportProgressDialog_->deleteLater();
            exportProgressDialog_ = nullptr;
        }
    });
    exportTimer_->start();
    statusLabel_->setText(QStringLiteral("正在导出录像：%1").arg(output));
}

void MainWindow::pollExportProgress()
{
    QString error;
    const int progress = client_.exportProgress(&error);
    // Older devices may report only 0/100/200, while newer firmware can
    // provide a normal 1..99 percentage. Support both behaviours.
    if (progress >= 0 && progress < 100) {
        if (progress > 0 && exportProgressDialog_) {
            exportProgressDialog_->setRange(0, 100);
            exportProgressDialog_->setValue(progress);
            exportProgressDialog_->setLabelText(
                QStringLiteral("正在从录像机导出录像到外部存储… %1%").arg(progress));
        }
        return;
    }
    exportTimer_->stop();
    client_.stopExport();
    if (exportProgressDialog_) {
        disconnect(exportProgressDialog_, nullptr, this, nullptr);
        exportProgressDialog_->close();
        exportProgressDialog_->deleteLater();
        exportProgressDialog_ = nullptr;
    }
    if (progress == 100) {
        // HCNetSDK creates files with owner-only permissions on Linux. Relax
        // the completed export so it remains readable when the removable
        // drive is opened on another Linux account or computer.
        QFile::setPermissions(exportFileName_, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                                   QFileDevice::ReadGroup | QFileDevice::ReadOther);
        statusLabel_->setText(QStringLiteral("录像已导出：%1").arg(exportFileName_));
        QMessageBox::information(this, QStringLiteral("导出完成"),
                                 QStringLiteral("录像已保存到：\n%1").arg(exportFileName_));
    } else {
        if (error.isEmpty()) error = QStringLiteral("录像机报告导出失败（状态 %1）").arg(progress);
        showError(error);
    }
}

void MainWindow::refreshNextVisibleAspect()
{
    if (!client_.isLoggedIn() || panes_.isEmpty()) return;
    for (int checked = 0; checked < panes_.size(); ++checked) {
        aspectRefreshIndex_ %= panes_.size();
        VideoPane *pane = panes_.at(aspectRefreshIndex_++);
        if (!pane->isVisible()) continue;
        client_.refreshChannelDisplayAspect(
            pane->channel(), playbackMode_ && pane->channel() == playbackChannel_
                                 ? 0 : config_.streamType);
        break;
    }
}

void MainWindow::setPlaybackSpeed(int speedStep)
{
    if (!playbackMode_ || playbackChannel_ < 0) return;
    QString error;
    if (!client_.playbackCommand(playbackChannel_, NET_DVR_PLAYNORMAL, &error)) {
        showError(error);
        return;
    }
    const unsigned int command = speedStep > 0 ? NET_DVR_PLAYFAST : NET_DVR_PLAYSLOW;
    for (int step = 0; step < std::abs(speedStep); ++step) {
        if (!client_.playbackCommand(playbackChannel_, command, &error)) {
            showError(error);
            return;
        }
    }
    statusLabel_->setText(QStringLiteral("通道 %1 回放速度：%2")
                              .arg(playbackChannel_)
                              .arg(playbackSpeedCombo_->currentText()));
}

void MainWindow::playbackControl(unsigned int command)
{
    if (!playbackMode_ || playbackChannel_ < 0) return;
    QString error;
    if (!client_.playbackCommand(playbackChannel_, command, &error)) {
        showError(error);
        return;
    }
    statusLabel_->setText(command == NET_DVR_PLAYPAUSE
        ? QStringLiteral("通道 %1 回放已暂停").arg(playbackChannel_)
        : QStringLiteral("通道 %1 继续回放").arg(playbackChannel_));
}

void MainWindow::setPtz(HikvisionClient::PtzAction action, bool stopAction)
{
    VideoPane *pane = activePane();
    if (!pane) return;
    QString error;
    if (!client_.setPtz(pane->channel(), action, stopAction, &error)) showError(error);
}

void MainWindow::takeSnapshot()
{
    VideoPane *pane = activePane();
    if (!pane) return;
    const QString fileName = datedFilePath("snapshots", "jpg");
    QString error;
    if (!client_.snapshot(pane->channel(), fileName, &error)) {
        showError(error);
    } else {
        statusLabel_->setText(QStringLiteral("抓图已保存：%1").arg(fileName));
    }
}

QString MainWindow::datedFilePath(const QString &subdir, const QString &extension) const
{
    const int channel = activePane() ? activePane()->channel() : 0;
    const QString name = QStringLiteral("ch%1_%2.%3")
                             .arg(channel)
                             .arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss"))
                             .arg(extension);
    return QDir(config_.dataPath + '/' + subdir).filePath(name);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    client_.shutdown();
    QMainWindow::closeEvent(event);
}

void MainWindow::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_F11) {
        setFullscreenMode(!fullscreenMode_);
        return;
    }
    if (event->key() == Qt::Key_Escape && !config_.fullscreen) {
        close();
        return;
    }
    QMainWindow::keyPressEvent(event);
}
