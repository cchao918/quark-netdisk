#include <QApplication>
#include <QGuiApplication>
#include <QIcon>
#include <QDir>
#include <QMessageBox>
#include <QLockFile>
#include "mainwindow.h"
#include "config.h"

int main(int argc, char **argv) {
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
