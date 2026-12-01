#pragma once

#include "app_config.h"
#include "hikvision_client.h"

#include <QMainWindow>
#include <QString>
#include <QVector>

class QDateTimeEdit;
class QComboBox;
class QGridLayout;
class QLabel;
class QProgressDialog;
class QPushButton;
class QSlider;
class QTimer;
class QWidget;
class VideoPane;

class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(AppConfig config, QWidget *parent = nullptr);
    void showConfigured();
    bool start(QString *error);

protected:
    void closeEvent(QCloseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    void buildUi();
    void setFullscreenMode(bool enabled);
    void selectPane(VideoPane *pane);
    void togglePaneSingleView(VideoPane *pane);
    void toggleSingleViewStream();
    void updateSingleStreamButton();
    VideoPane *activePane() const;
    void showError(const QString &message);
    void attemptLogin();
    void requestStreamVerificationCode();
    void openDeviceSearch();
    void reconnectDevice();
    void requestKeyFrame();
    void requestPowerAction(const QString &action);
    void openSettings();
    void updateBranding();
    void sampleNetworkTraffic();
    void applyLayout(int paneCount);
    void changeChannelPage(int delta);
    void rebuildPanes(const QVector<int> &channels);
    void scheduleRetireHiddenLiveSessions();
    static int frameIntervalForLayout(int layoutCount);
    void startAllLive();
    void startSelectedLive();
    void startSelectedPlayback();
    void startQuickPlayback(int seconds);
    void enterPlaybackMode(VideoPane *pane);
    void leavePlaybackMode();
    void updatePlaybackTimeline();
    bool restartPlaybackAt(int seconds, bool showDialog);
    void seekPlaybackFromTimeline();
    void stepPlayback(int seconds);
    void queueTimelineSeek(int seconds);
    void performQueuedTimelineSeek();
    void showPaneContextMenu(VideoPane *pane, const QPoint &globalPosition);
    bool canSelectPaneChannel() const;
    void assignPaneChannel(VideoPane *pane, int channel);
    void exportPlaybackSegment();
    void pollExportProgress();
    void refreshNextVisibleAspect();
    void playbackControl(unsigned int command);
    void setPlaybackSpeed(int speedStep);
    void setPtz(HikvisionClient::PtzAction action, bool stop);
    void takeSnapshot();
    QString datedFilePath(const QString &subdir, const QString &extension) const;

    AppConfig config_;
    HikvisionClient client_;
    QVector<VideoPane *> panes_;
    int activeIndex_ = 0;
    int layoutCount_ = 4;
    int channelPage_ = 0;
    quint64 layoutGeneration_ = 0;
    QGridLayout *gridLayout_ = nullptr;
    QComboBox *layoutCombo_ = nullptr;
    QComboBox *playbackSpeedCombo_ = nullptr;
    QPushButton *pauseButton_ = nullptr;
    QPushButton *resumeButton_ = nullptr;
    QPushButton *singleStreamButton_ = nullptr;
    QLabel *pageLabel_ = nullptr;
    QLabel *statusLabel_ = nullptr;
    QLabel *titleLabel_ = nullptr;
    QLabel *logoLabel_ = nullptr;
    QLabel *networkRateLabel_ = nullptr;
    QWidget *playbackBar_ = nullptr;
    QLabel *playbackStartLabel_ = nullptr;
    QLabel *playbackCurrentLabel_ = nullptr;
    QLabel *playbackEndLabel_ = nullptr;
    QSlider *playbackSlider_ = nullptr;
    QDateTimeEdit *fromEdit_ = nullptr;
    QDateTimeEdit *toEdit_ = nullptr;
    QTimer *loginRetryTimer_ = nullptr;
    QTimer *playbackUiTimer_ = nullptr;
    QTimer *aspectRefreshTimer_ = nullptr;
    QTimer *exportTimer_ = nullptr;
    QTimer *timelineSeekTimer_ = nullptr;
    QTimer *channelCycleTimer_ = nullptr;
    QTimer *networkTimer_ = nullptr;
    QTimer *retiredLiveStopTimer_ = nullptr;
    QProgressDialog *exportProgressDialog_ = nullptr;
    QDateTime playbackFrom_;
    QDateTime playbackTo_;
    QString exportFileName_;
    int playbackChannel_ = -1;
    int previousLayoutCount_ = 4;
    int previousChannelPage_ = 0;
    int liveSingleReturnLayout_ = 4;
    int liveSingleReturnPage_ = 0;
    int singleViewStreamType_ = -1;
    int aspectRefreshIndex_ = 0;
    int pendingSeekSeconds_ = -1;
    quint64 previousRxBytes_ = 0;
    quint64 previousTxBytes_ = 0;
    qint64 previousNetworkSampleMs_ = 0;
    bool playbackMode_ = false;
    bool playbackSliderPressed_ = false;
    bool liveSingleMode_ = false;
    bool fullscreenMode_ = false;
    bool verificationPromptOpen_ = false;
    QVector<int> retiredLiveChannels_;
};
