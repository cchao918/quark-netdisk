#include "config.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QJsonArray>

QString AppConfig::configDir() {
    return QDir::homePath() + "/.config/quark-netdisk";
}

QString AppConfig::configFile() {
    return configDir() + "/config.json";
}

QString AppConfig::defaultCacheDir() {
    return QDir::homePath() + "/.cache/quark-netdisk/cache";
}

AppConfig &AppConfig::instance() {
    static AppConfig cfg;
    return cfg;
}

void AppConfig::load() {
    cacheDir = defaultCacheDir();
    downloadDir = QDir::homePath() + "/Downloads";
    QFile f(configFile());
    if (!f.open(QIODevice::ReadOnly)) return;
    QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (o.contains("cacheDir")) cacheDir = o.value("cacheDir").toString(cacheDir);
    if (o.contains("useCache")) useCache = o.value("useCache").toBool(true);
    if (o.contains("parallelFiles")) parallelFiles = qBound(1, o.value("parallelFiles").toInt(8), 32);
    if (o.contains("parallelParts")) parallelParts = qBound(1, o.value("parallelParts").toInt(4), 32);
    if (o.contains("downloadConnections")) downloadConnections = qBound(1, o.value("downloadConnections").toInt(4), 16);
    if (o.contains("downloadDir")) downloadDir = o.value("downloadDir").toString(downloadDir);
    if (o.contains("openlistConfigPath")) openlistConfigPath = o.value("openlistConfigPath").toString(openlistConfigPath);
    if (o.contains("lastPathJson")) lastPathJson = o.value("lastPathJson").toString();
    if (o.contains("autoSync")) autoSync = o.value("autoSync").toBool(false);
    if (o.contains("closeToTray")) closeToTray = o.value("closeToTray").toBool(true);
    syncGroups.clear();
    if (o.contains("syncGroups")) {
        for (const QJsonValue &v : o.value("syncGroups").toArray()) {
            QJsonObject g = v.toObject();
            SyncGroup sg;
            sg.id = g.value("id").toString();
            sg.localDir = g.value("localDir").toString();
            sg.remotePath = g.value("remotePath").toString();
            sg.enabled = g.value("enabled").toBool(true);
            if (!sg.id.isEmpty() && !sg.localDir.isEmpty() && !sg.remotePath.isEmpty()) syncGroups.append(sg);
        }
    }
}

void AppConfig::save() const {
    QDir().mkpath(configDir());
    QJsonObject o;
    o["cacheDir"] = cacheDir;
    o["useCache"] = useCache;
    o["parallelFiles"] = parallelFiles;
    o["parallelParts"] = parallelParts;
    o["downloadConnections"] = downloadConnections;
    o["downloadDir"] = downloadDir;
    o["openlistConfigPath"] = openlistConfigPath;
    o["lastPathJson"] = lastPathJson;
    o["autoSync"] = autoSync;
    o["closeToTray"] = closeToTray;
    QJsonArray arr;
    for (const SyncGroup &g : syncGroups) {
        QJsonObject go;
        go["id"] = g.id;
        go["localDir"] = g.localDir;
        go["remotePath"] = g.remotePath;
        go["enabled"] = g.enabled;
        arr.append(go);
    }
    o["syncGroups"] = arr;
    QFile f(configFile());
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
    }
}
