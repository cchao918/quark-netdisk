#include <QApplication>
#include <QGuiApplication>
#include <QIcon>
#include <QDir>
#include <QMessageBox>
#include <QLockFile>
#include "mainwindow.h"
#include "config.h"

int main(int argc, char **argv) {
    // Treeland(Wayland) 下 deepin 会话环境默认 QT_QPA_PLATFORM=wayland;xcb，
    // 而 Qt5 的 "wayland" 被 deepin 定制的 dwayland 插件接管，其 text-input
    // 光标坐标上报为负值，输入法候选框错位；XWayland(xcb) 坐标与缩放均正常。
    // Wayland 会话下首选平台为 wayland/dwayland 时强制 xcb。
    const QByteArray qpaList = qgetenv("QT_QPA_PLATFORM");
    const QString firstPlatform =
        QString::fromLatin1(qpaList.split(';').value(0)).trimmed().toLower();
    if (qgetenv("XDG_SESSION_TYPE") == QByteArrayLiteral("wayland")
        && (firstPlatform.isEmpty() || firstPlatform == QLatin1String("wayland")
            || firstPlatform == QLatin1String("dwayland")))
        qputenv("QT_QPA_PLATFORM", "xcb");
    QApplication app(argc, argv);
    app.setApplicationName("夸克网盘");
    app.setOrganizationName("QuarkNetdisk");
    QGuiApplication::setDesktopFileName("quark-netdisk");
    app.setStyle("Fusion");
    app.setWindowIcon(QIcon(":/quark-netdisk.png"));
    app.setStyleSheet(appStyleSheet());
    AppConfig::instance().load();

    QDir().mkpath(AppConfig::configDir());
    QLockFile lock(AppConfig::configDir() + "/app.lock");
    lock.setStaleLockTime(0);
    if (!lock.tryLock(100)) {
        QMessageBox::information(nullptr, "夸克网盘", "夸克网盘已经在运行了。");
        return 0;
    }

    bool minimized = false;
    for (int i = 1; i < argc; ++i) {
        if (QString::fromLocal8Bit(argv[i]) == "--minimized") minimized = true;
    }
    MainWindow w;
    if (minimized) w.startMinimized();
    else w.show();
    return app.exec();
}
