#pragma once
#include <QString>
#include <QStringList>
#include <QVector>

struct SyncGroup {
    QString id;
    QString localDir;
    QString remotePath; // 相对“夸克网盘”根目录的路径，例如 图片、备份恢复/deepin备份
    bool enabled = true;
};

struct AppConfig {
    QString cacheDir;
    bool useCache = true;
    int parallelFiles = 8;
    int parallelParts = 1;
    int downloadConnections = 4;
    QString downloadDir;
    QString openlistConfigPath;
    QString lastPathJson;
    QVector<SyncGroup> syncGroups;
    bool autoSync = false;
    bool closeToTray = true;

    static AppConfig &instance();
    void load();
    void save() const;
    static QString configDir();
    static QString configFile();
    static QString defaultCacheDir();
};
