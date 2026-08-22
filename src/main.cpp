#include "app_config.h"
#include "main_window.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QFile>
#include <QFont>
#include <QMessageBox>
#include <QTextStream>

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
    return app.exec();
}
