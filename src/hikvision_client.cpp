#include "hikvision_client.h"

#include <HCNetSDK.h>
#include <LinuxPlayM4.h>

extern "C" {
#include <libavutil/pixfmt.h>
#include <libswscale/swscale.h>
}

#include <QByteArray>
#include <QDir>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QPointer>
#include <QStringDecoder>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>

namespace {
template <size_t N>
bool copyField(char (&destination)[N], const QByteArray &source)
{
    if (source.size() >= static_cast<int>(N)) {
        return false;
    }
    std::memcpy(destination, source.constData(), static_cast<size_t>(source.size()));
    destination[source.size()] = '\0';
    return true;
}

QString decodeSdkText(const BYTE *data, int maxLen)
{
    if (!data || maxLen <= 0) return {};
    QByteArray bytes(reinterpret_cast<const char *>(data), maxLen);
    const int terminator = bytes.indexOf('\0');
    if (terminator >= 0) bytes.truncate(terminator);
    bytes = bytes.trimmed();
    if (bytes.isEmpty()) return {};

    // Chinese NVRs usually store channel titles as GBK/GB18030. Some GBK
    // sequences are also technically valid UTF-8 (e.g. "前台" -> "ǰ̨"), so
    // prefer GB18030 before UTF-8.
    const auto looksValid = [](const QString &text) {
        return !text.isEmpty() && !text.contains(QChar::ReplacementCharacter);
    };

    QStringDecoder gb18030("GB18030");
    if (gb18030.isValid()) {
        const QString decoded = gb18030.decode(bytes);
        if (looksValid(decoded)) return decoded.trimmed();
    }
    QStringDecoder gbk("GBK");
    if (gbk.isValid()) {
        const QString decoded = gbk.decode(bytes);
        if (looksValid(decoded)) return decoded.trimmed();
    }
    const QString utf8 = QString::fromUtf8(bytes);
    if (looksValid(utf8)) return utf8.trimmed();
    return QString::fromLocal8Bit(bytes).trimmed();
}

NET_DVR_TIME toSdkTime(const QDateTime &dateTime)
{
    const QDateTime local = dateTime.toLocalTime();
    const QDate date = local.date();
    const QTime time = local.time();
    NET_DVR_TIME result{};
    result.dwYear = static_cast<DWORD>(date.year());
    result.dwMonth = static_cast<DWORD>(date.month());
    result.dwDay = static_cast<DWORD>(date.day());
    result.dwHour = static_cast<DWORD>(time.hour());
    result.dwMinute = static_cast<DWORD>(time.minute());
    result.dwSecond = static_cast<DWORD>(time.second());
    return result;
}

QSize resolutionSize(BYTE code)
{
    // NET_DVR_COMPRESSION_INFO_V30::byResolution. The selected entries cover
    // common NVR main/substream modes; unknown modes safely fall back to the
    // dimensions reported by the decoder.
    switch (code) {
    case 0: return {528, 384};
    case 1: return {352, 288};
    case 2: return {176, 144};
    case 3: return {704, 576};
    case 4: return {704, 288};
    case 6: return {320, 240};
    case 7: return {160, 120};
    case 12: return {384, 288};
    case 13: return {576, 576};
    case 16: return {640, 480};
    case 17: return {1600, 1200};
    case 18: return {800, 600};
    case 19: return {1280, 720};
    case 20: return {1280, 960};
    case 21: return {1600, 900};
    case 22: return {1360, 1024};
    case 23: return {1536, 1536};
    case 24: return {1920, 1920};
    case 27: return {1920, 1080};
    case 28: return {2560, 1920};
    case 30: return {2048, 1536};
    case 34: return {1024, 768};
    case 35: return {1280, 1024};
    case 36: return {16, 9}; // WD1 is normally anamorphic widescreen.
    case 37: return {1920, 1080};
    case 38: return {1440, 900};
    case 39: case 40: case 41: return {16, 9};
    case 46: return {1376, 768};
    case 47: return {1366, 768};
    case 48: return {1360, 768};
    case 49: return {1680, 1050};
    case 50: return {720, 720};
    case 51: return {1280, 1280};
    case 56: return {2304, 1296};
    case 57: return {1280, 800};
    case 59: return {1600, 900};
    case 63: return {4096, 2160};
    case 64: return {3840, 2160};
    case 65: return {4000, 2250};
    case 66: return {3072, 1728};
    case 67: return {2592, 1944};
    case 70: return {2560, 1440};
    case 71: return {1024, 1024};
    case 79: return {384, 216};
    case 81: return {320, 180};
    case 83: return {512, 384};
    case 86: return {640, 360};
    case 88: return {1936, 1092};
    case 91: return {1920, 1200};
    case 102: return {960, 720};
    case 111: case 112: return {16, 9}; // 1080p/720p half-width modes.
    case 121: return {768, 480};
    case 123: return {512, 320};
    case 127: return {480, 272};
    case 128: return {512, 272};
    case 133: return {2048, 1536};
    case 134: return {2560, 1944};
    case 155: return {800, 450};
    case 156: return {480, 270};
    case 169: return {2944, 1656};
    case 170: return {432, 240};
    case 179: return {1536, 864};
    case 197: return {848, 480};
    case 202: return {2688, 1512};
    case 208: return {1280, 960};
    case 213: return {3264, 1836};
    case 217: return {1440, 812};
    default: return {};
    }
}

double aspectValue(const QSize &size)
{
    return size.isValid() && size.height() > 0
        ? static_cast<double>(size.width()) / size.height() : 0.0;
}

DWORD ptzCommand(HikvisionClient::PtzAction action)
{
    switch (action) {
    case HikvisionClient::PtzAction::Up: return TILT_UP;
    case HikvisionClient::PtzAction::Down: return TILT_DOWN;
    case HikvisionClient::PtzAction::Left: return PAN_LEFT;
    case HikvisionClient::PtzAction::Right: return PAN_RIGHT;
    case HikvisionClient::PtzAction::ZoomIn: return ZOOM_IN;
    case HikvisionClient::PtzAction::ZoomOut: return ZOOM_OUT;
    }
    return 0;
}

struct FrameMailbox {
    std::mutex mutex;
    QImage latestFrame;
    bool deliveryQueued = false;
    bool active = true;
};

struct DecoderContext {
    DecoderContext(HikvisionClient *owner, int sourceChannel, PLAYM4_HWND targetWindow,
                   QByteArray aesKey, std::atomic<bool> *promptSent, bool realTime)
        : client(owner), channel(sourceChannel), displayWindow(targetWindow),
          secretKey(std::move(aesKey)), verificationPromptSent(promptSent),
          realTimeStream(realTime)
    {
    }

    HikvisionClient *client = nullptr;
    int channel = -1;
    PLAYM4_HWND displayWindow = 0;
    int port = -1;
    bool ownsPort = false;
    QByteArray secretKey;
    std::atomic<bool> *verificationPromptSent = nullptr;
    std::mutex decoderMutex;
    std::shared_ptr<FrameMailbox> frameMailbox = std::make_shared<FrameMailbox>();
    SwsContext *scaler = nullptr;
    std::atomic<qint64> lastPublishedMs{0};
    std::atomic<int> frameIntervalMs{200};
    std::atomic<unsigned int> streamPackets{0};
    std::atomic<unsigned int> inputFailures{0};
    std::atomic<bool> encryptionWarningSent{false};
    std::atomic<bool> encryptedWithoutKey{false};
    std::atomic<bool> renderStopped{false};
    std::atomic<bool> publishFrames{true};
    bool realTimeStream = true;
    bool playbackPaused = false;
};

void publishLatestFrame(DecoderContext *context, QImage frame)
{
    if (!context || !context->client || frame.isNull()) return;

    const std::shared_ptr<FrameMailbox> mailbox = context->frameMailbox;
    bool scheduleDelivery = false;
    {
        const std::lock_guard<std::mutex> lock(mailbox->mutex);
        if (!mailbox->active) return;
        mailbox->latestFrame = std::move(frame);
        if (!mailbox->deliveryQueued) {
            mailbox->deliveryQueued = true;
            scheduleDelivery = true;
        }
    }
    if (!scheduleDelivery) return;

    QPointer<HikvisionClient> client(context->client);
    const int channel = context->channel;
    const bool queued = QMetaObject::invokeMethod(
        context->client,
        [client, mailbox, channel] {
            QImage newest;
            {
                const std::lock_guard<std::mutex> lock(mailbox->mutex);
                if (!mailbox->active) {
                    mailbox->latestFrame = {};
                    mailbox->deliveryQueued = false;
                    return;
                }
                newest = std::move(mailbox->latestFrame);
                mailbox->deliveryQueued = false;
            }
            if (client && !newest.isNull()) {
                Q_EMIT client->videoFrame(channel, std::move(newest));
            }
        },
        Qt::QueuedConnection);
    if (!queued) {
        const std::lock_guard<std::mutex> lock(mailbox->mutex);
        mailbox->deliveryQueued = false;
        mailbox->latestFrame = {};
    }
}

QByteArray normalizedAesKey(QByteArray key)
{
    key = key.trimmed();
    if (key.isEmpty()) return {};
    if (key.size() > 16) key.truncate(16);
    key.append(QByteArray(16 - key.size(), '\0'));
    return key;
}

void CALLBACK decodedFrameCallback(int, char *buffer, int size, FRAME_INFO *info,
                                   void *user, int)
{
    auto *context = static_cast<DecoderContext *>(user);
    if (!context || !context->client || !buffer || !info ||
        context->renderStopped.load(std::memory_order_relaxed) ||
        !context->publishFrames.load(std::memory_order_relaxed) ||
        info->nType != T_YV12 || info->nWidth <= 0 || info->nHeight <= 0) {
        return;
    }

    const qint64 now = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now().time_since_epoch()).count();
    const qint64 interval = context->frameIntervalMs.load(std::memory_order_relaxed);
    qint64 previous = context->lastPublishedMs.load(std::memory_order_relaxed);
    if (now - previous < interval ||
        !context->lastPublishedMs.compare_exchange_strong(previous, now,
                                                           std::memory_order_relaxed)) {
        return;
    }

    const int width = static_cast<int>(info->nWidth);
    const int height = static_cast<int>(info->nHeight);
    const qsizetype ySize = static_cast<qsizetype>(width) * height;
    if (size < ySize + ySize / 2) return;

    QImage frame(width, height, QImage::Format_RGB32);
    if (frame.isNull()) return;
    const auto *y = reinterpret_cast<const unsigned char *>(buffer);
    const auto *v = y + ySize;
    const auto *u = v + ySize / 4;
    const unsigned char *source[] = {y, u, v, nullptr};
    const int sourceLines[] = {width, width / 2, width / 2, 0};
    unsigned char *destination[] = {frame.bits(), nullptr, nullptr, nullptr};
    const int destinationLines[] = {static_cast<int>(frame.bytesPerLine()), 0, 0, 0};

    context->scaler = sws_getCachedContext(
        context->scaler, width, height, AV_PIX_FMT_YUV420P,
        width, height, AV_PIX_FMT_BGRA, SWS_FAST_BILINEAR,
        nullptr, nullptr, nullptr);
    if (!context->scaler ||
        sws_scale(context->scaler, source, sourceLines, 0, height,
                  destination, destinationLines) <= 0) {
        return;
    }
    publishLatestFrame(context, std::move(frame));
}

void reportDecoderError(DecoderContext *context, const QString &operation, int port)
{
    if (!context || !context->client) return;
    const QString message = QStringLiteral("通道 %1 %2失败：PlayM4 错误码 %3")
                                .arg(context->channel)
                                .arg(operation)
                                .arg(PlayM4_GetLastError(port));
    qWarning().noquote() << message;
    Q_EMIT context->client->sdkEvent(message);
}

void CALLBACK encryptionTypeCallback(int, ENCRYPT_INFO *info, void *user, int)
{
    auto *context = static_cast<DecoderContext *>(user);
    if (!context || !context->client || !info) return;
    qInfo() << "PlayM4 encrypted stream" << context->channel
            << "video type" << info->nVideoEncryptType
            << "audio type" << info->nAudioEncryptType
            << "key configured" << !context->secretKey.isEmpty();
    if (context->secretKey.isEmpty() &&
        !context->encryptionWarningSent.exchange(true, std::memory_order_relaxed)) {
        context->encryptedWithoutKey.store(true, std::memory_order_relaxed);
        Q_EMIT context->client->previewFailed(
            context->channel,
            QStringLiteral("通道 %1 码流已加密，请在“搜索设备”中填写录像机的码流验证码")
                .arg(context->channel));
        if (context->verificationPromptSent &&
            !context->verificationPromptSent->exchange(true, std::memory_order_relaxed)) {
            Q_EMIT context->client->streamVerificationRequired();
        }
    }
}

void consumeStreamData(DecoderContext *context, DWORD dataType, BYTE *buffer, DWORD size)
{
    if (!context || !buffer || size == 0 ||
        context->renderStopped.load(std::memory_order_relaxed)) return;
    if (dataType == NET_DVR_SYSHEAD) {
        const std::lock_guard<std::mutex> lock(context->decoderMutex);
        if (context->port >= 0) return;
        int port = -1;
        if (!PlayM4_GetPort(&port)) {
            reportDecoderError(context, QStringLiteral("申请解码器"), port);
            return;
        }
        context->port = port;
        context->ownsPort = true;
        qInfo() << "PlayM4 system header" << context->channel << size << "port" << port;
        // Real-time preview and recorded callback streams require different
        // PlayM4 buffering modes. Both render directly to the native X11 child
        // window, avoiding a CPU-heavy YUV-to-RGB copy in the Qt event loop.
        bool ready = PlayM4_SetStreamOpenMode(
            port, context->realTimeStream ? STREAME_REALTIME : STREAME_FILE);
        if (ready) {
            PlayM4_SetEncryptTypeCallBack(port, 1, &encryptionTypeCallback, context);
        }
        if (ready && !context->secretKey.isEmpty()) {
            // Official guide: AES key must be set before OpenStream and length is in bits.
            ready = PlayM4_SetSecretKey(port, ENCRYPT_AES_10R_VIDEO,
                                        context->secretKey.data(), 128);
        }
        if (ready) {
            const unsigned int poolSize = context->realTimeStream
                ? 4U * 1024U * 1024U : 1024U * 1024U;
            ready = PlayM4_OpenStream(port, buffer, size, poolSize);
        }
        if (ready) {
            PlayM4_SetDisplayBuf(port, context->realTimeStream ? 1U : 6U);
            if (context->realTimeStream) {
                PlayM4_SetPicQuality(port, FALSE);
                // The official SDK value 3 decodes temporal layer 0 (roughly
                // half rate when the stream supports temporal layers). It is
                // ideal for multi-pane monitoring and is ignored by codecs
                // that do not expose such a layer.
                PlayM4_SetDecodeFrameType(port, 3U);
            }
        }
        // Rendering through libSuperRender falls back to CPU-only OpenGL on
        // older Intel graphics and can consume two cores for one channel. Use
        // PlayM4 only for decoding and publish throttled frames to Qt instead.
        if (ready) ready = PlayM4_SetDecCallBackMend(port, &decodedFrameCallback, context);
        if (ready) ready = PlayM4_Play(port, 0);
        if (ready && context->playbackPaused) ready = PlayM4_Pause(port, 1);
        if (!ready) {
            reportDecoderError(context, QStringLiteral("初始化软件解码"), port);
            PlayM4_Stop(port);
            PlayM4_CloseStream(port);
            PlayM4_FreePort(port);
            context->port = -1;
            context->ownsPort = false;
        } else {
            qInfo() << "PlayM4 decoder ready" << context->channel << "port" << port;
        }
        return;
    }

    if (dataType != NET_DVR_STREAMDATA || context->port < 0 ||
        context->encryptedWithoutKey.load(std::memory_order_relaxed)) return;
    const unsigned int packetIndex =
        context->streamPackets.fetch_add(1, std::memory_order_relaxed) + 1;
    if (packetIndex == 1) {
        qInfo() << "PlayM4 stream packet" << context->channel << packetIndex << size
                << "buffer" << PlayM4_GetSourceBufferRemain(context->port);
    }
    // Do not hold decoderMutex while applying playback backpressure. The UI
    // queries the playback clock with the same mutex; the old long-held lock
    // made the whole interface freeze whenever the file buffer filled.
    while (!context->realTimeStream) {
        unsigned int remain = 0;
        {
            const std::lock_guard<std::mutex> lock(context->decoderMutex);
            if (context->port < 0) return;
            remain = PlayM4_GetSourceBufferRemain(context->port);
        }
        if (remain <= 512U * 1024U) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        if (context->renderStopped.load(std::memory_order_relaxed)) return;
    }
    bool accepted = false;
    unsigned int code = 0;
    {
        const std::lock_guard<std::mutex> lock(context->decoderMutex);
        if (context->port < 0) return;
        accepted = PlayM4_InputData(context->port, buffer, size);
        code = accepted ? 0 : PlayM4_GetLastError(context->port);
    }
    // The official PlayM4 sample retries error 11 instead of dropping the
    // packet. Dropping packets here makes file playback jump far ahead when a
    // speed level drains a previously full source buffer.
    while (!context->realTimeStream && !accepted && code == PLAYM4_BUF_OVER) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        if (context->renderStopped.load(std::memory_order_relaxed)) return;
        const std::lock_guard<std::mutex> lock(context->decoderMutex);
        if (context->port < 0) return;
        accepted = PlayM4_InputData(context->port, buffer, size);
        code = accepted ? 0 : PlayM4_GetLastError(context->port);
    }
    if (!accepted) {
        if (context->inputFailures.fetch_add(1, std::memory_order_relaxed) == 0) {
            qWarning() << "PlayM4 first input failure" << context->channel << code << size;
        }
        if (code != PLAYM4_BUF_OVER && code != PLAYM4_NEED_MORE_DATA) {
            reportDecoderError(context, QStringLiteral("输入码流"), context->port);
        }
    } else if (packetIndex == 100 || packetIndex == 500) {
        int width = 0;
        int height = 0;
        const std::lock_guard<std::mutex> lock(context->decoderMutex);
        if (context->port < 0) return;
        const int hasPicture = PlayM4_GetPictureSize(context->port, &width, &height);
        qInfo() << "PlayM4 decoder state" << context->channel << packetIndex
                << "error" << PlayM4_GetLastError(context->port)
                << "picture" << hasPicture << width << height
                << "source" << PlayM4_GetBufferValue(context->port, BUF_VIDEO_SRC)
                << "decoded" << PlayM4_GetBufferValue(context->port, BUF_VIDEO_DECODED);
    }
}

void CALLBACK realDataCallback(LONG, DWORD dataType, BYTE *buffer, DWORD size, void *user)
{
    consumeStreamData(static_cast<DecoderContext *>(user), dataType, buffer, size);
}

void CALLBACK playbackDataCallback(LONG, DWORD dataType, BYTE *buffer, DWORD size, void *user)
{
    consumeStreamData(static_cast<DecoderContext *>(user), dataType, buffer, size);
}

void destroyDecoder(void *opaque)
{
    auto *context = static_cast<DecoderContext *>(opaque);
    if (!context) return;
    context->renderStopped.store(true, std::memory_order_relaxed);
    {
        const std::lock_guard<std::mutex> lock(context->frameMailbox->mutex);
        context->frameMailbox->active = false;
        context->frameMailbox->latestFrame = {};
    }
    {
        const std::lock_guard<std::mutex> lock(context->decoderMutex);
        if (context->ownsPort && context->port >= 0) {
            PlayM4_Stop(context->port);
            PlayM4_CloseStream(context->port);
            PlayM4_FreePort(context->port);
            context->port = -1;
        }
        if (context->scaler) {
            sws_freeContext(context->scaler);
            context->scaler = nullptr;
        }
    }
    delete context;
}
}

HikvisionClient::HikvisionClient(QObject *parent) : QObject(parent) {}

HikvisionClient::~HikvisionClient()
{
    shutdown();
}

bool HikvisionClient::initialize(const AppConfig &config, QString *error)
{
    if (initialized_) {
        return true;
    }

    const QByteArray sdkPathBytes = QDir::toNativeSeparators(config.sdkPath).toLocal8Bit();
    NET_DVR_LOCAL_SDK_PATH sdkPath{};
    if (!copyField(sdkPath.sPath, sdkPathBytes)) {
        if (error) *error = QStringLiteral("SDK 路径过长：%1").arg(config.sdkPath);
        return false;
    }
    if (!NET_DVR_SetSDKInitCfg(NET_SDK_INIT_CFG_SDK_PATH, &sdkPath)) {
        if (error) *error = lastError(QStringLiteral("设置 SDK 路径"));
        return false;
    }

    QByteArray cryptoBytes;
    QByteArray sslBytes;
    if (!config.cryptoPath.isEmpty()) {
        cryptoBytes = config.cryptoPath.toLocal8Bit();
        if (!NET_DVR_SetSDKInitCfg(NET_SDK_INIT_CFG_LIBEAY_PATH, cryptoBytes.data())) {
            if (error) *error = lastError(QStringLiteral("设置 libcrypto 路径"));
            return false;
        }
    }
    if (!config.sslPath.isEmpty()) {
        sslBytes = config.sslPath.toLocal8Bit();
        if (!NET_DVR_SetSDKInitCfg(NET_SDK_INIT_CFG_SSLEAY_PATH, sslBytes.data())) {
            if (error) *error = lastError(QStringLiteral("设置 libssl 路径"));
            return false;
        }
    }

    if (!NET_DVR_Init()) {
        if (error) *error = lastError(QStringLiteral("初始化 HCNetSDK"));
        return false;
    }
    initialized_ = true;
    NET_DVR_SetConnectTime(3000, 2);
    NET_DVR_SetReconnect(10000, TRUE);
    NET_DVR_SetExceptionCallBack_V30(0, nullptr, &HikvisionClient::exceptionCallback, this);

    QDir().mkpath(config.logPath);
    QByteArray logPath = (QDir(config.logPath).absolutePath() + '/').toLocal8Bit();
    NET_DVR_SetLogToFile(2, logPath.data(), TRUE);
    return true;
}

bool HikvisionClient::login(const AppConfig &config, QString *error)
{
    if (!initialized_) {
        if (error) *error = QStringLiteral("SDK 尚未初始化");
        return false;
    }
    if (userId_ >= 0) {
        return true;
    }

    NET_DVR_USER_LOGIN_INFO loginInfo{};
    NET_DVR_DEVICEINFO_V40 deviceInfo{};
    if (!copyField(loginInfo.sDeviceAddress, config.deviceAddress.toLocal8Bit()) ||
        !copyField(loginInfo.sUserName, config.username.toLocal8Bit()) ||
        !copyField(loginInfo.sPassword, config.password.toLocal8Bit())) {
        if (error) *error = QStringLiteral("设备地址、用户名或密码超过 SDK 字段长度限制");
        return false;
    }
    loginInfo.wPort = config.devicePort;
    loginInfo.bUseAsynLogin = FALSE;
    loginInfo.byLoginMode = 0;

    userId_ = NET_DVR_Login_V40(&loginInfo, &deviceInfo);
    if (userId_ < 0) {
        if (error) *error = lastError(QStringLiteral("登录设备"));
        return false;
    }

    streamKey_ = config.verificationCode.toLatin1().trimmed();
    verificationPromptSent_.store(false, std::memory_order_relaxed);
    if (streamKey_.size() > 16) {
        NET_DVR_Logout(userId_);
        userId_ = -1;
        if (error) *error = QStringLiteral("码流验证码不能超过 16 个字节");
        return false;
    }

    deviceChannels_.clear();
    const NET_DVR_DEVICEINFO_V30 &basic = deviceInfo.struDeviceV30;
    const int analogCount = static_cast<int>(basic.byChanNum);
    const int analogStart = static_cast<int>(basic.byStartChan);
    const int digitalCount = static_cast<int>(basic.byIPChanNum) +
                             (static_cast<int>(basic.byHighDChanNum) << 8);
    const int digitalStart = static_cast<int>(basic.byStartDChan);
    for (int index = 0; index < analogCount; ++index) {
        deviceChannels_.push_back(analogStart + index);
    }
    if (digitalStart > 0) {
        for (int index = 0; index < digitalCount; ++index) {
            deviceChannels_.push_back(digitalStart + index);
        }
    }
    refreshChannelNames();

    NET_DVR_TIME deviceTime{};
    DWORD deviceTimeSize = 0;
    if (NET_DVR_GetDVRConfig(userId_, NET_DVR_GET_TIMECFG, 0, &deviceTime,
                             sizeof(deviceTime), &deviceTimeSize)) {
        deviceDateTime_ = QDateTime(
            QDate(static_cast<int>(deviceTime.dwYear), static_cast<int>(deviceTime.dwMonth),
                  static_cast<int>(deviceTime.dwDay)),
            QTime(static_cast<int>(deviceTime.dwHour), static_cast<int>(deviceTime.dwMinute),
                  static_cast<int>(deviceTime.dwSecond)));
        qInfo() << "Device time available:" << deviceDateTime_.isValid();
    } else {
        deviceDateTime_ = {};
        qInfo() << "Device time unavailable, SDK error" << NET_DVR_GetLastError();
    }

    if (streamKey_.isEmpty()) {
        NET_DVR_EZVIZ_ACCESS_CFG ezviz{};
        ezviz.dwSize = sizeof(ezviz);
        DWORD ezvizSize = 0;
        if (NET_DVR_GetDVRConfig(userId_, NET_DVR_GET_EZVIZ_ACCESS_CFG, 0,
                                 &ezviz, sizeof(ezviz), &ezvizSize)) {
            streamKey_ = QByteArray(reinterpret_cast<const char *>(ezviz.byVerificationCode),
                                    NET_SDK_MAX_VERIFICATION_CODE_LEN);
            const int terminator = streamKey_.indexOf('\0');
            if (terminator >= 0) streamKey_.truncate(terminator);
            streamKey_ = streamKey_.trimmed();
        } else {
            qInfo() << "Device stream verification key unavailable, SDK error"
                    << NET_DVR_GetLastError();
        }
    }
    qInfo() << "Stream decryption key configured:" << !streamKey_.isEmpty();

    Q_EMIT sdkEvent(QStringLiteral("设备登录成功：模拟通道 %1 路，数字通道 %2 路（起始 %3）")
                        .arg(analogCount)
                        .arg(digitalCount)
                        .arg(digitalStart));
    return true;
}

void HikvisionClient::shutdown()
{
    stopExport();
    const QList<int> channels = sessions_.keys();
    for (int channel : channels) {
        stop(channel);
    }
    if (userId_ >= 0) {
        NET_DVR_Logout(userId_);
        userId_ = -1;
    }
    if (initialized_) {
        NET_DVR_Cleanup();
        initialized_ = false;
    }
    deviceChannels_.clear();
    channelNames_.clear();
    deviceDateTime_ = {};
    streamKey_.clear();
    displayAspects_.clear();
    verificationPromptSent_.store(false, std::memory_order_relaxed);
}

void HikvisionClient::refreshChannelNames()
{
    channelNames_.clear();
    if (userId_ < 0) return;

    for (int channel : deviceChannels_) {
        NET_DVR_PICCFG_V30 picture{};
        DWORD returned = 0;
        if (!NET_DVR_GetDVRConfig(userId_, NET_DVR_GET_PICCFG_V30, channel, &picture,
                                  sizeof(picture), &returned)) {
            qInfo() << "Channel name unavailable" << channel << "SDK error"
                    << NET_DVR_GetLastError();
            continue;
        }
        const QString name = decodeSdkText(picture.sChanName, NAME_LEN);
        if (!name.isEmpty()) {
            channelNames_.insert(channel, name);
            qInfo() << "Channel title" << channel << name;
        }
    }
}

QString HikvisionClient::channelName(int channel) const
{
    return channelNames_.value(channel);
}

QString HikvisionClient::channelTitle(int channel) const
{
    const QString name = channelNames_.value(channel).trimmed();
    if (name.isEmpty()) return QStringLiteral("通道 %1").arg(channel);
    return QStringLiteral("通道 %1（%2）").arg(channel).arg(name);
}

bool HikvisionClient::startLive(int channel, quintptr windowId, int streamType, QString *error)
{
    if (userId_ < 0) {
        if (error) *error = QStringLiteral("设备尚未登录");
        return false;
    }
    stop(channel);
    if (!deviceChannels_.contains(channel)) {
        if (error) *error = QStringLiteral("通道 %1 不在当前录像机通道表中").arg(channel);
        return false;
    }
    // Read the camera/NVR encoding geometry when the stream starts. This also
    // handles legacy anamorphic CIF/VGA substreams without hard-coded channel
    // exceptions.
    refreshChannelDisplayAspect(channel, streamType);

    NET_DVR_PREVIEWINFO preview{};
    preview.lChannel = channel;
    preview.dwStreamType = static_cast<DWORD>(streamType);
    preview.dwLinkMode = 0;
    preview.hPlayWnd = 0;
    // Non-blocking startup keeps multi-channel layout changes responsive. The
    // stream callback and PlayM4 decoder become ready asynchronously.
    preview.bBlocked = FALSE;
    preview.byProtoType = 0;

    Session &current = session(channel);
    auto *decoder = new DecoderContext(this, channel, static_cast<PLAYM4_HWND>(windowId),
                                       normalizedAesKey(streamKey_), &verificationPromptSent_, true);
    current.decoder = decoder;
    current.liveHandle =
        NET_DVR_RealPlay_V40(userId_, &preview, &realDataCallback, decoder);
    if (current.liveHandle < 0) {
        destroyDecoder(current.decoder);
        current.decoder = nullptr;
        if (error) *error = lastError(QStringLiteral("启动通道 %1 预览").arg(channel));
        return false;
    }
    QTimer::singleShot(8000, this, [this, channel, decoder] {
        const auto it = sessions_.constFind(channel);
        if (it == sessions_.cend() || it->decoder != decoder) return;
        int width = 0;
        int height = 0;
        bool hasPicture = false;
        {
            const std::lock_guard<std::mutex> lock(decoder->decoderMutex);
            hasPicture = decoder->port >= 0 &&
                         PlayM4_GetPictureSize(decoder->port, &width, &height);
        }
        if (decoder->streamPackets.load(std::memory_order_relaxed) > 0 && !hasPicture) {
            const QString hint = decoder->secretKey.isEmpty()
                ? QStringLiteral("请填写录像机的码流验证码")
                : QStringLiteral("请核对码流验证码是否正确");
            Q_EMIT previewFailed(
                channel, QStringLiteral("通道 %1 已收到码流但未能解密，%2").arg(channel).arg(hint));
        }
    });
    return true;
}

bool HikvisionClient::startPlayback(int channel, quintptr windowId, const QDateTime &from,
                                    const QDateTime &to, QString *error)
{
    if (userId_ < 0) {
        if (error) *error = QStringLiteral("设备尚未登录");
        return false;
    }
    if (!from.isValid() || !to.isValid() || from >= to) {
        if (error) *error = QStringLiteral("回放起止时间无效");
        return false;
    }
    refreshChannelDisplayAspect(channel, 0);
    stop(channel);
    NET_DVR_VOD_PARA vod{};
    vod.dwSize = sizeof(vod);
    vod.struIDInfo.dwSize = sizeof(vod.struIDInfo);
    vod.struIDInfo.dwChannel = static_cast<DWORD>(channel);
    vod.struBeginTime = toSdkTime(from);
    vod.struEndTime = toSdkTime(to);
    vod.hWnd = 0;
    vod.byStreamType = 0;

    Session &current = session(channel);
    auto *decoder = new DecoderContext(this, channel, static_cast<PLAYM4_HWND>(windowId),
                                       normalizedAesKey(streamKey_), &verificationPromptSent_, false);
    decoder->frameIntervalMs.store(100, std::memory_order_relaxed);
    current.decoder = decoder;
    current.playbackHandle = NET_DVR_PlayBackByTime_V40(userId_, &vod);
    if (current.playbackHandle < 0) {
        destroyDecoder(current.decoder);
        current.decoder = nullptr;
        if (error) *error = lastError(QStringLiteral("启动通道 %1 回放").arg(channel));
        return false;
    }
    if (!NET_DVR_SetPlayDataCallBack_V40(current.playbackHandle,
                                         &playbackDataCallback, decoder)) {
        const QString message = lastError(QStringLiteral("注册通道 %1 回放码流").arg(channel));
        NET_DVR_StopPlayBack(current.playbackHandle);
        current.playbackHandle = -1;
        destroyDecoder(current.decoder);
        current.decoder = nullptr;
        if (error) *error = message;
        return false;
    }
    DWORD offset = 0;
    if (!NET_DVR_PlayBackControl_V40(current.playbackHandle, NET_DVR_PLAYSTART,
                                     &offset, sizeof(offset), nullptr, nullptr)) {
        const QString message = lastError(QStringLiteral("开始回放"));
        NET_DVR_StopPlayBack(current.playbackHandle);
        current.playbackHandle = -1;
        destroyDecoder(current.decoder);
        current.decoder = nullptr;
        if (error) *error = message;
        return false;
    }
    return true;
}

void HikvisionClient::stop(int channel)
{
    auto it = sessions_.find(channel);
    if (it == sessions_.end()) {
        return;
    }
    if (auto *decoder = static_cast<DecoderContext *>(it->decoder)) {
        decoder->renderStopped.store(true, std::memory_order_relaxed);
    }
    if (it->liveHandle >= 0) {
        NET_DVR_StopRealPlay(it->liveHandle);
        it->liveHandle = -1;
    }
    if (it->playbackHandle >= 0) {
        NET_DVR_StopPlayBack(it->playbackHandle);
        it->playbackHandle = -1;
    }
    destroyDecoder(it->decoder);
    it->decoder = nullptr;
}

bool HikvisionClient::isLive(int channel) const
{
    const auto it = sessions_.constFind(channel);
    return it != sessions_.cend() && it->liveHandle >= 0;
}

void HikvisionClient::setFramePublishing(int channel, bool enabled, int intervalMs)
{
    const auto it = sessions_.find(channel);
    if (it == sessions_.end()) return;
    if (auto *decoder = static_cast<DecoderContext *>(it->decoder)) {
        decoder->publishFrames.store(enabled, std::memory_order_relaxed);
        decoder->frameIntervalMs.store(std::clamp(intervalMs, 50, 1000),
                                       std::memory_order_relaxed);
        if (!enabled) {
            const std::lock_guard<std::mutex> lock(decoder->frameMailbox->mutex);
            decoder->frameMailbox->latestFrame = {};
        }
    }
}

bool HikvisionClient::playbackCommand(int channel, unsigned int command, QString *error)
{
    Session &current = session(channel);
    if (current.playbackHandle < 0) {
        if (error) *error = QStringLiteral("当前通道未在回放");
        return false;
    }
    DWORD output = 0;
    // HCNetSDK defines each NET_DVR_PLAYFAST/PLAYSLOW call as one recorder-side
    // 2x step. Do not duplicate those commands in PlayM4: this Linux PlayM4
    // build reports SYS_NOT_SUPPORT for local callback-stream speed control.
    const bool recorderOk = NET_DVR_PlayBackControl(
        current.playbackHandle, command, 0, &output);
    const unsigned long recorderError = recorderOk ? 0 : NET_DVR_GetLastError();

    bool playerOk = true;
    unsigned int playerError = 0;
    if (auto *decoder = static_cast<DecoderContext *>(current.decoder)) {
        const std::lock_guard<std::mutex> lock(decoder->decoderMutex);
        if (command == NET_DVR_PLAYPAUSE) {
            decoder->playbackPaused = true;
            if (decoder->port >= 0) playerOk = PlayM4_Pause(decoder->port, 1);
        } else if (command == NET_DVR_PLAYRESTART) {
            decoder->playbackPaused = false;
            if (decoder->port >= 0) playerOk = PlayM4_Pause(decoder->port, 0);
        }
        if (!playerOk && decoder->port >= 0) playerError = PlayM4_GetLastError(decoder->port);
    }

    if (!recorderOk) {
        qWarning() << "Recorder playback control failed" << channel << command << recorderError;
        if (error) *error = QStringLiteral("控制回放失败：HCNetSDK %1").arg(recorderError);
        return false;
    }
    if (!playerOk) {
        if (error) *error = QStringLiteral("本地播放控制失败：PlayM4 错误码 %1").arg(playerError);
        return false;
    }
    return true;
}

bool HikvisionClient::seekPlayback(int channel, const QDateTime &time, QString *error)
{
    Session &current = session(channel);
    if (current.playbackHandle < 0) {
        if (error) *error = QStringLiteral("当前通道未在回放");
        return false;
    }
    NET_DVR_TIME sdkTime = toSdkTime(time);
    if (!NET_DVR_PlayBackControl_V40(current.playbackHandle, NET_DVR_PLAYSETTIME,
                                     &sdkTime, sizeof(sdkTime), nullptr, nullptr)) {
        if (error) *error = lastError(QStringLiteral("定位回放时间"));
        return false;
    }
    if (auto *decoder = static_cast<DecoderContext *>(current.decoder)) {
        const std::lock_guard<std::mutex> lock(decoder->decoderMutex);
        if (decoder->port >= 0) {
            // Discard frames queued before the recorder changes its delivery
            // point. This lets timeline dragging update the visible image
            // without repeatedly destroying and rebuilding the playback port.
            PlayM4_ResetSourceBuffer(decoder->port);
            PlayM4_ResetBuffer(decoder->port, BUF_VIDEO_DECODED);
            PlayM4_ResetBuffer(decoder->port, BUF_VIDEO_RENDER);
        }
    }
    return true;
}

QDateTime HikvisionClient::playbackDateTime(int channel) const
{
    const auto it = sessions_.constFind(channel);
    if (it == sessions_.cend() || it->playbackHandle < 0) return {};
    auto *decoder = static_cast<DecoderContext *>(it->decoder);
    if (!decoder) return {};
    const std::lock_guard<std::mutex> lock(decoder->decoderMutex);
    if (decoder->port < 0) return {};
    const unsigned int packed = PlayM4_GetSpecialData(decoder->port);
    if (packed == 0 || packed == 0xffffffffU) return {};
    const int year = static_cast<int>((packed >> 26) & 0x3fU) + 2000;
    const int month = static_cast<int>((packed >> 22) & 0x0fU);
    const int day = static_cast<int>((packed >> 17) & 0x1fU);
    const int hour = static_cast<int>((packed >> 12) & 0x1fU);
    const int minute = static_cast<int>((packed >> 6) & 0x3fU);
    const int second = static_cast<int>(packed & 0x3fU);
    const QDateTime result(QDate(year, month, day), QTime(hour, minute, second));
    return result.isValid() ? result : QDateTime{};
}

bool HikvisionClient::refreshChannelDisplayAspect(int channel, int streamType, QString *error)
{
    if (userId_ < 0) return false;
    NET_DVR_COMPRESSIONCFG_V30 config{};
    config.dwSize = sizeof(config);
    DWORD returned = 0;
    if (!NET_DVR_GetDVRConfig(userId_, NET_DVR_GET_COMPRESSCFG_V30,
                              static_cast<LONG>(channel), &config, sizeof(config), &returned)) {
        if (error) *error = lastError(QStringLiteral("读取通道 %1 编码参数").arg(channel));
        return false;
    }

    const BYTE mainCode = config.struNormHighRecordPara.byResolution;
    const BYTE selectedCode = streamType == 0
        ? mainCode : config.struNetPara.byResolution;
    const QSize mainAspect = resolutionSize(mainCode);
    const QSize selectedAspect = resolutionSize(selectedCode);
    QSize displayAspect = selectedAspect;
    const double selectedRatio = aspectValue(selectedAspect);
    const double mainRatio = aspectValue(mainAspect);
    // Some NVRs encode a 16:9 camera into a nominally 4:3 CIF/VGA substream
    // with non-square pixels. In that case inherit the main-stream aspect.
    // A genuinely 4:3 main stream remains 4:3 instead of being stretched.
    if (streamType != 0 && selectedRatio > 0.0 && selectedRatio < 1.5 && mainRatio >= 1.5) {
        displayAspect = mainAspect;
    }
    if (!displayAspect.isValid() && mainAspect.isValid()) displayAspect = mainAspect;
    const quint64 aspectKey = (static_cast<quint64>(static_cast<quint32>(channel)) << 32) |
                              static_cast<quint32>(streamType);
    if (displayAspect.isValid() && displayAspects_.value(aspectKey) != displayAspect) {
        displayAspects_.insert(aspectKey, displayAspect);
        Q_EMIT channelDisplayAspectChanged(channel, displayAspect);
        qInfo() << "Channel aspect changed" << channel << "stream" << streamType
                << "main code" << mainCode << mainAspect
                << "selected code" << selectedCode << selectedAspect
                << "display" << displayAspect;
    }
    return displayAspect.isValid();
}

QDateTime HikvisionClient::currentDeviceDateTime(QString *error)
{
    if (userId_ < 0) {
        if (error) *error = QStringLiteral("设备尚未登录");
        return {};
    }
    NET_DVR_TIME deviceTime{};
    DWORD returned = 0;
    if (!NET_DVR_GetDVRConfig(userId_, NET_DVR_GET_TIMECFG, 0, &deviceTime,
                              sizeof(deviceTime), &returned)) {
        if (error) *error = lastError(QStringLiteral("读取录像机当前时间"));
        return {};
    }
    const QDateTime result(
        QDate(static_cast<int>(deviceTime.dwYear), static_cast<int>(deviceTime.dwMonth),
              static_cast<int>(deviceTime.dwDay)),
        QTime(static_cast<int>(deviceTime.dwHour), static_cast<int>(deviceTime.dwMinute),
              static_cast<int>(deviceTime.dwSecond)));
    if (!result.isValid() && error) *error = QStringLiteral("录像机返回了无效时间");
    if (result.isValid()) deviceDateTime_ = result;
    return result;
}

bool HikvisionClient::startExport(int channel, const QDateTime &from, const QDateTime &to,
                                  const QString &fileName, QString *error)
{
    if (userId_ < 0) {
        if (error) *error = QStringLiteral("设备尚未登录");
        return false;
    }
    if (!from.isValid() || !to.isValid() || from >= to) {
        if (error) *error = QStringLiteral("导出起止时间无效");
        return false;
    }
    const QFileInfo target(fileName);
    if (!target.isAbsolute() || !target.dir().exists()) {
        if (error) *error = QStringLiteral("导出目录不存在或不是绝对路径");
        return false;
    }
    stopExport();
    NET_DVR_PLAYCOND condition{};
    condition.dwChannel = static_cast<DWORD>(channel);
    condition.struStartTime = toSdkTime(from);
    condition.struStopTime = toSdkTime(to);
    condition.byStreamType = 0;
    condition.byDownload = 1;
    condition.byOptimalStreamType = 1;
    condition.byVODFileType = 0; // Original PS recording format.
    QByteArray nativeName = QFile::encodeName(QDir::toNativeSeparators(fileName));
    downloadHandle_ = NET_DVR_GetFileByTime_V40(userId_, nativeName.data(), &condition);
    if (downloadHandle_ < 0) {
        if (error) *error = lastError(QStringLiteral("建立录像导出任务"));
        return false;
    }
    DWORD offset = 0;
    if (!NET_DVR_PlayBackControl_V40(downloadHandle_, NET_DVR_PLAYSTART,
                                     &offset, sizeof(offset), nullptr, nullptr)) {
        const QString message = lastError(QStringLiteral("开始录像导出"));
        NET_DVR_StopGetFile(downloadHandle_);
        downloadHandle_ = -1;
        if (error) *error = message;
        return false;
    }
    return true;
}

int HikvisionClient::exportProgress(QString *error)
{
    if (downloadHandle_ < 0) return -1;
    DWORD progress = 0;
    DWORD returned = 0;
    if (!NET_DVR_PlayBackControl_V40(downloadHandle_, NET_DVR_PLAYGETPOS,
                                     nullptr, 0, &progress, &returned)) {
        if (error) *error = lastError(QStringLiteral("查询录像导出状态"));
        return -1;
    }
    return static_cast<int>(progress);
}

void HikvisionClient::stopExport()
{
    if (downloadHandle_ >= 0) {
        NET_DVR_StopGetFile(downloadHandle_);
        downloadHandle_ = -1;
    }
}

bool HikvisionClient::notifyWindowChanged(int channel)
{
    Session &current = session(channel);
    if (auto *decoder = static_cast<DecoderContext *>(current.decoder)) {
        const std::lock_guard<std::mutex> lock(decoder->decoderMutex);
        if (decoder->port >= 0) return PlayM4_WndResolutionChange(decoder->port);
    }
    return true;
}

bool HikvisionClient::setPtz(int channel, PtzAction action, bool stopAction, QString *error)
{
    if (userId_ < 0) {
        if (error) *error = QStringLiteral("设备尚未登录");
        return false;
    }
    if (!NET_DVR_PTZControl_Other(userId_, channel, ptzCommand(action), stopAction ? 1 : 0)) {
        if (error) *error = lastError(QStringLiteral("云台控制"));
        return false;
    }
    return true;
}

bool HikvisionClient::snapshot(int channel, const QString &fileName, QString *error)
{
    Session &current = session(channel);
    auto *context = static_cast<DecoderContext *>(current.decoder);
    if (!context) {
        if (error) *error = QStringLiteral("抓图要求当前通道处于预览或回放");
        return false;
    }
    const std::lock_guard<std::mutex> lock(context->decoderMutex);
    if (context->port < 0) {
        if (error) *error = QStringLiteral("尚未收到可抓取的视频帧，请稍后重试");
        return false;
    }
    int width = 0;
    int height = 0;
    if (!PlayM4_GetPictureSize(context->port, &width, &height) || width <= 0 || height <= 0) {
        if (error) *error = QStringLiteral("尚未收到可抓取的视频帧，请稍后重试");
        return false;
    }
    QByteArray jpeg(std::max(1024 * 1024, width * height * 3), Qt::Uninitialized);
    unsigned int jpegSize = 0;
    PlayM4_SetJpegQuality(90);
    if (!PlayM4_GetJPEG(context->port,
                        reinterpret_cast<unsigned char *>(jpeg.data()),
                        static_cast<unsigned int>(jpeg.size()), &jpegSize) || jpegSize == 0) {
        if (error) *error = QStringLiteral("抓取当前画面失败：PlayM4 错误码 %1")
                                .arg(PlayM4_GetLastError(context->port));
        return false;
    }
    QFile output(fileName);
    if (!output.open(QIODevice::WriteOnly) ||
        output.write(jpeg.constData(), static_cast<qint64>(jpegSize)) !=
            static_cast<qint64>(jpegSize)) {
        if (error) *error = QStringLiteral("无法写入抓图文件：%1").arg(fileName);
        return false;
    }
    return true;
}

bool HikvisionClient::requestKeyFrame(int channel, int streamType, QString *error)
{
    if (userId_ < 0) {
        if (error) *error = QStringLiteral("设备尚未登录");
        return false;
    }
    const BOOL ok = streamType == 0 ? NET_DVR_MakeKeyFrame(userId_, static_cast<DWORD>(channel))
                                    : NET_DVR_MakeKeyFrameSub(userId_, static_cast<DWORD>(channel));
    if (!ok) {
        if (error) *error = lastError(QStringLiteral("请求关键帧"));
        return false;
    }
    return true;
}

QString HikvisionClient::errorText(unsigned long code)
{
    LONG sdkCode = static_cast<LONG>(code);
    const char *message = NET_DVR_GetErrorMsg(&sdkCode);
    if (message && *message) {
        return QStringLiteral("HCNetSDK 错误码 %1：%2")
            .arg(code)
            .arg(QString::fromLocal8Bit(message));
    }
    return QStringLiteral("HCNetSDK 错误码 %1").arg(code);
}

void HikvisionClient::exceptionCallback(quint32 type, qint32 userId, qint32 handle, void *user)
{
    auto *client = static_cast<HikvisionClient *>(user);
    if (!client) return;
    if (type == EXCEPTION_PREVIEW) {
        QMetaObject::invokeMethod(client, [client, handle] {
            int channel = -1;
            for (auto it = client->sessions_.cbegin(); it != client->sessions_.cend(); ++it) {
                if (it->liveHandle == handle) {
                    channel = it.key();
                    break;
                }
            }
            const QString message = channel > 0
                ? QStringLiteral("通道 %1 无可用预览码流（摄像机离线或通道未接入）").arg(channel)
                : QStringLiteral("某个通道无可用预览码流（句柄 %1）").arg(handle);
            Q_EMIT client->previewFailed(channel, message);
        }, Qt::QueuedConnection);
        return;
    }

    QString eventName;
    if (type == EXCEPTION_RECONNECT) {
        eventName = QStringLiteral("设备重新连接");
    } else if (type == EXCEPTION_PLAYBACK) {
        eventName = QStringLiteral("回放链路异常");
    } else if (type == PREVIEW_RECONNECTSUCCESS) {
        eventName = QStringLiteral("预览连接已恢复");
    } else if (type == ALARM_RECONNECTSUCCESS) {
        eventName = QStringLiteral("报警连接已恢复");
    } else if (type == RESUME_EXCHANGE) {
        eventName = QStringLiteral("设备交互已恢复");
    } else {
        eventName = QStringLiteral("SDK 事件");
    }
    const QString message = QStringLiteral("%1 0x%2（用户 %3，句柄 %4）")
                                .arg(eventName)
                                .arg(type, 0, 16)
                                .arg(userId)
                                .arg(handle);
    QMetaObject::invokeMethod(client, [client, message] { Q_EMIT client->sdkEvent(message); },
                              Qt::QueuedConnection);
}

QString HikvisionClient::lastError(const QString &operation) const
{
    const DWORD code = NET_DVR_GetLastError();
    return QStringLiteral("%1失败：%2").arg(operation, errorText(code));
}

HikvisionClient::Session &HikvisionClient::session(int channel)
{
    return sessions_[channel];
}
