#include "app_config.h"
#include "main_window.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QFile>
#include <QFont>
#include <QMessageBox>
#include <QTextStream>
#include <QTimer>

#ifdef Q_OS_UNIX
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cstddef>
#include <cstring>
#endif

namespace {
bool notifySystemd(const QByteArray &message)
{
#ifdef Q_OS_UNIX
    const QByteArray socketName = qgetenv("NOTIFY_SOCKET");
    if (socketName.isEmpty() || message.isEmpty() ||
        socketName.size() >= static_cast<qsizetype>(sizeof(sockaddr_un::sun_path))) {
        return false;
    }

    const int descriptor = ::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (descriptor < 0) return false;

    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (socketName.front() == '@') {
        address.sun_path[0] = '\0';
        std::memcpy(address.sun_path + 1, socketName.constData() + 1,
                    static_cast<size_t>(socketName.size() - 1));
    } else {
        std::memcpy(address.sun_path, socketName.constData(),
                    static_cast<size_t>(socketName.size()));
        address.sun_path[socketName.size()] = '\0';
    }

    const socklen_t addressLength = static_cast<socklen_t>(
        offsetof(sockaddr_un, sun_path) + socketName.size() + 1);
    const bool sent = ::sendto(descriptor, message.constData(),
                               static_cast<size_t>(message.size()), MSG_NOSIGNAL,
                               reinterpret_cast<const sockaddr *>(&address),
                               addressLength) == message.size();
    ::close(descriptor);
    return sent;
#else
    Q_UNUSED(message);
    return false;
#endif
}
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("hikvision-kiosk");
    QApplication::setApplicationVersion(HIKVISION_KIOSK_VERSION);
    QApplication::setFont(QFont(QStringLiteral("Noto Sans CJK SC"), 11));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("海康威视 Linux 录像监控终端"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption configOption({"c", "config"}, QStringLiteral("INI 配置文件"),
                                    QStringLiteral("path"), "/etc/hikvision-kiosk/config.ini");
    parser.addOption(configOption);
    parser.process(app);

    QString configError;
    const AppConfig config = AppConfig::load(parser.value(configOption), &configError);
    if (!configError.isEmpty()) {
        QTextStream(stderr) << configError << Qt::endl;
        QMessageBox::critical(nullptr, QStringLiteral("配置错误"), configError);
        return 2;
    }

    if (!config.showCursor) {
        QApplication::setOverrideCursor(Qt::BlankCursor);
    }

    MainWindow window(config);
    window.showConfigured();

    QString startError;
    if (!window.start(&startError)) {
        QTextStream(stderr) << startError << Qt::endl;
        QMessageBox::critical(&window, QStringLiteral("启动失败"), startError);
        return 3;
    }

    QTimer watchdogTimer;
    const QByteArray readyMessage =
        QByteArrayLiteral("READY=1\nSTATUS=Preview client is running");
    notifySystemd(QByteArrayLiteral("STATUS=Initializing recorder previews"));
    // After a forced restart the recorder can take several seconds to release
    // its previous multi-channel sessions. Keep this one-time warm-up outside
    // the runtime watchdog window; once READY is sent the GUI must continue to
    // service its 5-second heartbeat under the 15-second systemd deadline.
    QTimer::singleShot(25000, &app, [&watchdogTimer, readyMessage] {
        if (!notifySystemd(readyMessage)) return;
        watchdogTimer.setInterval(5000);
        QObject::connect(&watchdogTimer, &QTimer::timeout, [] {
            notifySystemd(QByteArrayLiteral("WATCHDOG=1"));
        });
        watchdogTimer.start();
    });

    const int result = app.exec();
    notifySystemd(QByteArrayLiteral("STOPPING=1\nSTATUS=Preview client is stopping"));
    return result;
}
