#include "syncmanager.h"
#include "quarkapi.h"
#include "transfer.h"
#include "threadprio.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QCryptographicHash>
#include <QMetaObject>
#include <QThread>
#include <QMutex>
#include <algorithm>
#include <QUuid>
#include <functional>

namespace {

struct FileState { qint64 size = 0; qint64 mtime = 0; };

QString stateFilePath(const SyncGroup &g) {
    QString key = g.localDir + "|" + g.remotePath;
    QString h = QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Md5).toHex());
    return AppConfig::configDir() + "/sync_state_" + h + ".json";
}

QHash<QString, FileState> loadState(const SyncGroup &g) {
    QHash<QString, FileState> out;
    QFile f(stateFilePath(g));
    if (!f.open(QIODevice::ReadOnly)) return out;
    QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    QJsonObject files = root.value("files").toObject();
    for (auto it = files.begin(); it != files.end(); ++it) {
        QJsonArray a = it.value().toArray();
        if (a.size() >= 2) {
            FileState s;
            s.size = (qint64)a.at(0).toDouble();
            s.mtime = (qint64)a.at(1).toDouble();
            out.insert(it.key(), s);
        }
    }
    return out;
}

void saveState(const SyncGroup &g, const QHash<QString, FileState> &st) {
    QDir().mkpath(AppConfig::configDir());
    QJsonObject files;
    for (auto it = st.begin(); it != st.end(); ++it) {
        QJsonArray a;
        a.append((double)it.value().size);
        a.append((double)it.value().mtime);
        files.insert(it.key(), a);
    }
    QJsonObject root;
    root["files"] = files;
    QFile f(stateFilePath(g));
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
}

QStringList splitRemotePath(const QString &p) {
    return p.split('/', Qt::SkipEmptyParts);
}

struct PlanUpload {
    QString relPath;
    QString localPath;
    QString dirRel;
    QString name;
    qint64 size = 0;
    qint64 mtime = 0;
};

struct SyncJobResult {
    bool ok = false;
    QString error;
    bool executed = false;
    bool changed = false;
    int toUpload = 0;
    int toDelete = 0;
    int toMkdir = 0;
    qint64 uploadBytes = 0;
    int doneUploads = 0;
    int failedUploads = 0;
    int skippedUnreadable = 0;
};

class SyncJob : public QRunnable {
public:
    SyncGroup g;
    bool execute = false;
    std::shared_ptr<std::atomic<bool>> abortFlag;

    void run() override {
        lowerCurrentThreadPriority();
        SyncJobResult res = doWork();
        SyncGroup grp = g;
        QMetaObject::invokeMethod(&SyncManager::instance(), [grp, res]() {
            SyncManager::instance().onJobFinished(grp.id, res.ok, res.error, res.executed, res.changed,
                                                  res.toUpload, res.toDelete, res.toMkdir, res.uploadBytes,
                                                  res.doneUploads, res.failedUploads, res.skippedUnreadable);
        }, Qt::QueuedConnection);
    }

private:
    bool walkLocal(const QString &abs, const QString &rel, QMap<QString, FileState> &files,
                   QSet<QString> &dirs, QSet<QString> &skippedUnreadable, QString &err) {
        QDir d(abs);
        if (!d.exists()) { err = QString("本地目录不可访问：%1").arg(abs); return false; }
        QFileInfoList entries = d.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden, QDir::Name);
        for (const QFileInfo &e : entries) {
            if (e.isSymLink()) continue;
            QString childRel = rel.isEmpty() ? e.fileName() : rel + "/" + e.fileName();
            if (e.isDir()) {
                dirs.insert(childRel);
                if (!walkLocal(e.absoluteFilePath(), childRel, files, dirs, skippedUnreadable, err)) return false;
            } else if (e.isFile()) {
                if (!e.isReadable()) {
                    // root-only 元数据等文件当前用户无读权限，跳过而不是让整组同步报错。
                    skippedUnreadable.insert(childRel);
                    continue;
                }
                FileState s;
                s.size = e.size();
                s.mtime = e.lastModified().toMSecsSinceEpoch();
                files.insert(childRel, s);
            }
        }
        return true;
    }

    bool aborted() const { return abortFlag && abortFlag->load(); }

    bool walkRemote(const QString &fid, const QString &rel, QMap<QString, QString> &dirs,
                    QMap<QString, QPair<QString, qint64>> &files, QString &err) {
        if (aborted()) { err = "已退出"; return false; }
        QVector<QuarkFile> lst;
        if (!QuarkApi::instance().listDir(fid, lst, err)) {
            err = "读取网盘目录失败：" + err;
            return false;
        }
        for (const QuarkFile &f : lst) {
            if (aborted()) { err = "已退出"; return false; }
            QString childRel = rel.isEmpty() ? f.name : rel + "/" + f.name;
            if (f.dir) {
                dirs.insert(childRel, f.fid);
                if (!walkRemote(f.fid, childRel, dirs, files, err)) return false;
            } else {
                files.insert(childRel, qMakePair(f.fid, f.size));
            }
        }
        return true;
    }

    SyncJobResult doWork() {
        SyncJobResult r;
        if (aborted()) { r.error = "已退出"; return r; }
        QuarkApi &api = QuarkApi::instance();
        TransferManager &mgr = TransferManager::instance();
        QString err;

        QFileInfo lf(g.localDir);
        if (!lf.exists() || !lf.isDir()) {
            r.error = "本地目录不存在或未挂载：" + g.localDir;
            return r;
        }
        QStringList segs = splitRemotePath(g.remotePath);
        if (segs.isEmpty()) { r.error = "网盘目录不能为空"; return r; }

        QMap<QString, FileState> localFiles;
        QSet<QString> localDirs;
        QSet<QString> skippedRels;
        if (!walkLocal(g.localDir, "", localFiles, localDirs, skippedRels, err)) { r.error = err; return r; }
        r.skippedUnreadable = skippedRels.size();

        QString rootFid;
        bool remoteRootOk = true;
        QString cur = "0";
        for (int i = 0; i < segs.size(); ++i) {
            if (aborted()) { r.error = "已退出"; return r; }
            QVector<QuarkFile> lst;
            QString e;
            if (!api.listDir(cur, lst, e)) { r.error = "读取网盘目录失败：" + e; return r; }
            bool found = false;
            for (const QuarkFile &f : lst) {
                if (f.name == segs.at(i)) {
                    if (!f.dir) { r.error = QString("网盘路径中的“%1”不是文件夹").arg(segs.at(i)); return r; }
                    cur = f.fid;
                    found = true;
                    break;
                }
            }
            if (!found) { remoteRootOk = false; rootFid.clear(); break; }
            if (i == segs.size() - 1) rootFid = cur;
        }
        QMap<QString, QString> remoteDirs;
        QMap<QString, QPair<QString, qint64>> remoteFiles;
        if (remoteRootOk && !rootFid.isEmpty()) {
            if (!walkRemote(rootFid, "", remoteDirs, remoteFiles, err)) { r.error = err; return r; }
        } else {
            remoteRootOk = false;
        }

        if (localFiles.isEmpty() && localDirs.isEmpty() && (!remoteFiles.isEmpty() || !remoteDirs.isEmpty())) {
            r.error = "本地目录为空，为防止误删远程文件已跳过（请确认本地目录已挂载）";
            return r;
        }

        QHash<QString, FileState> oldState = loadState(g);
        QStringList deleteFids;
        QSet<QString> mkdirRels;
        QVector<PlanUpload> uploads;

        for (const QString &d : localDirs) {
            if (remoteFiles.contains(d)) {
                deleteFids << remoteFiles.value(d).first;
                remoteFiles.remove(d);
            }
            if (!remoteDirs.contains(d)) mkdirRels.insert(d);
        }

        for (auto it = localFiles.begin(); it != localFiles.end(); ++it) {
            const QString rel = it.key();
            const FileState ls = it.value();
            if (remoteDirs.contains(rel)) {
                deleteFids << remoteDirs.value(rel);
                remoteDirs.remove(rel);
                QString prefix = rel + "/";
                for (auto rit = remoteDirs.begin(); rit != remoteDirs.end();) {
                    if (rit.key().startsWith(prefix)) rit = remoteDirs.erase(rit);
                    else ++rit;
                }
                for (auto rit = remoteFiles.begin(); rit != remoteFiles.end();) {
                    if (rit.key().startsWith(prefix)) rit = remoteFiles.erase(rit);
                    else ++rit;
                }
            }
            QString dirRel = rel.contains('/') ? rel.section('/', 0, -2) : QString();
            QString name = rel.section('/', -1);
            bool needUpload = false;
            QString existingFid;
            if (remoteFiles.contains(rel)) {
                QPair<QString, qint64> rf = remoteFiles.value(rel);
                if (rf.second != ls.size) {
                    needUpload = true;
                    existingFid = rf.first;
                } else if (oldState.contains(rel) &&
                           (oldState.value(rel).size != ls.size || oldState.value(rel).mtime != ls.mtime)) {
                    needUpload = true;
                    existingFid = rf.first;
                }
            } else {
                needUpload = true;
            }
            if (needUpload) {
                PlanUpload u;
                u.relPath = rel;
                u.localPath = g.localDir + "/" + rel;
                u.dirRel = dirRel;
                u.name = name;
                u.size = ls.size;
                u.mtime = ls.mtime;
                uploads.append(u);
                if (!existingFid.isEmpty()) deleteFids << existingFid;
            }
        }

        for (auto it = remoteFiles.begin(); it != remoteFiles.end(); ++it) {
            if (!localFiles.contains(it.key()) && !skippedRels.contains(it.key()))
                deleteFids << it.value().first;
        }
        for (auto it = remoteDirs.begin(); it != remoteDirs.end(); ++it) {
            const QString rel = it.key();
            if (localDirs.contains(rel)) continue;
            bool ancestorMissing = false;
            QString p = rel;
            while (p.contains('/')) {
                p = p.section('/', 0, -2);
                if (!localDirs.contains(p)) { ancestorMissing = true; break; }
            }
            if (!ancestorMissing) deleteFids << it.value();
        }
        deleteFids.removeDuplicates();

        QSet<QString> uploadRels;
        for (const PlanUpload &u : uploads) uploadRels.insert(u.relPath);
        QHash<QString, FileState> newState;
        for (auto it = localFiles.begin(); it != localFiles.end(); ++it) {
            if (uploadRels.contains(it.key())) {
                if (oldState.contains(it.key())) newState.insert(it.key(), oldState.value(it.key()));
            } else {
                newState.insert(it.key(), it.value());
            }
        }

        r.toUpload = uploads.size();
        r.toDelete = deleteFids.size();
        r.toMkdir = mkdirRels.size();
        r.uploadBytes = 0;
        for (const PlanUpload &u : uploads) r.uploadBytes += u.size;
        r.changed = (r.toUpload + r.toDelete + r.toMkdir) > 0;

        if (!execute) {
            saveState(g, newState);
            r.ok = true;
            return r;
        }
        if (!r.changed) {
            saveState(g, newState);
            r.ok = true;
            r.executed = true;
            return r;
        }

        auto ensureChildDir = [&](const QString &parentFid, const QString &name, QString &outFid, QString &outErr) -> bool {
            QVector<QuarkFile> lst;
            QString e;
            if (api.listDir(parentFid, lst, e)) {
                for (const QuarkFile &f : lst) {
                    if (f.name == name && f.dir) { outFid = f.fid; return true; }
                }
            }
            QString fid;
            e.clear();
            if (api.makeDir(parentFid, name, fid, e) && !fid.isEmpty()) {
                outFid = fid;
                return true;
            }
            // 列表存在延迟或目录已存在导致“同名冲突”：重试列表查找
            for (int attempt = 0; attempt < 6; ++attempt) {
                QThread::msleep(500);
                QVector<QuarkFile> lst2;
                QString e2;
                if (api.listDir(parentFid, lst2, e2)) {
                    for (const QuarkFile &f : lst2) {
                        if (f.name == name && f.dir) { outFid = f.fid; return true; }
                    }
                }
            }
            outErr = e.isEmpty() ? "创建文件夹失败" : e;
            return false;
        };

        // 确保网盘目录路径存在
        cur = "0";
        for (int i = 0; i < segs.size(); ++i) {
            QString fid, e;
            if (!ensureChildDir(cur, segs.at(i), fid, e)) {
                r.error = "创建网盘目录失败：" + e;
                return r;
            }
            cur = fid;
        }
        rootFid = cur;

        // 先删除（远程多余项 + 被覆盖的旧文件）
        for (int i = 0; i < deleteFids.size(); i += 100) {
            if (aborted()) { r.error = "已退出"; return r; }
            QStringList chunk = deleteFids.mid(i, 100);
            if (!api.removeItems(chunk, err)) { r.error = "删除远程文件失败：" + err; return r; }
        }
        if (!deleteFids.isEmpty()) QThread::msleep(900);

        QMap<QString, QString> dirMap;
        dirMap.insert("", rootFid);
        for (auto it = remoteDirs.begin(); it != remoteDirs.end(); ++it) {
            if (localDirs.contains(it.key())) dirMap.insert(it.key(), it.value());
        }
        QStringList mkList = mkdirRels.values();
        std::sort(mkList.begin(), mkList.end(), [](const QString &a, const QString &b) {
            int da = a.count('/'), db = b.count('/');
            if (da != db) return da < db;
            return a < b;
        });
        for (const QString &rel : mkList) {
            if (aborted()) { r.error = "已退出"; return r; }
            QString parentRel = rel.contains('/') ? rel.section('/', 0, -2) : QString();
            QString parentFid = dirMap.value(parentRel, QString());
            if (parentFid.isEmpty()) { r.error = QString("找不到父目录：%1").arg(parentRel); return r; }
            QString fid, e;
            if (!ensureChildDir(parentFid, rel.section('/', -1), fid, e)) {
                r.error = "创建网盘目录失败：" + e;
                return r;
            }
            dirMap.insert(rel, fid);
        }

        struct PendingTask { int taskId; int uploadIndex; };
        QVector<PendingTask> pending;
        for (int i = 0; i < uploads.size(); ++i) {
            const PlanUpload &u = uploads.at(i);
            QString parentFid = dirMap.value(u.dirRel, QString());
            if (parentFid.isEmpty()) { parentFid = rootFid; }
            int tid = mgr.enqueueUploadFileExact(u.localPath, parentFid, u.name, u.relPath);
            if (tid < 0) {
                r.failedUploads++;
                if (r.error.isEmpty()) r.error = "无法读取本地文件：" + u.relPath;
                continue;
            }
            pending.append({tid, i});
        }
        QString firstErr;
        while (!pending.isEmpty()) {
            QThread::msleep(200);
            if (aborted()) {
                r.failedUploads += pending.size();
                if (r.error.isEmpty()) r.error = "已退出";
                saveState(g, newState);
                return r;
            }
            QVector<PendingTask> remain;
            for (const PendingTask &pt : pending) {
                TransferTask t = mgr.taskCopy(pt.taskId);
                if (t.id == 0) {
                    r.failedUploads++;
                    if (firstErr.isEmpty()) firstErr = "上传任务被移除";
                    continue;
                }
                if (t.state == TransferTask::Done) {
                    r.doneUploads++;
                    const PlanUpload &u = uploads.at(pt.uploadIndex);
                    FileState s;
                    s.size = u.size;
                    s.mtime = u.mtime;
                    newState.insert(u.relPath, s);
                } else if (t.state == TransferTask::Failed || t.state == TransferTask::Canceled) {
                    r.failedUploads++;
                    if (firstErr.isEmpty()) firstErr = t.error.isEmpty() ? "上传失败" : t.error;
                } else {
                    remain.append(pt);
                }
            }
            pending = remain;
        }
        saveState(g, newState);
        r.ok = (r.failedUploads == 0);
        r.executed = true;
        if (!r.ok && r.error.isEmpty()) {
            r.error = QString("%1 个文件上传失败：%2").arg(r.failedUploads).arg(firstErr);
        }
        return r;
    }
};

} // namespace

namespace {
QString humanBytes(qint64 b) {
    if (b < 0) return "-";
    static const char *units[] = {"B", "KB", "MB", "GB", "TB"};
    double v = (double)b;
    int u = 0;
    while (v >= 1024.0 && u < 4) { v /= 1024.0; ++u; }
    if (u == 0) return QString::number(b) + " B";
    return QString::number(v, 'f', v >= 100 ? 1 : 2) + " " + units[u];
}
} // namespace

SyncManager &SyncManager::instance() {
    static SyncManager *mgr = new SyncManager();
    return *mgr;
}

SyncManager::SyncManager() {
    m_pool.setMaxThreadCount(1);
}

QString SyncManager::normalizeRemotePath(const QString &p) {
    QStringList parts = p.split('/', Qt::SkipEmptyParts);
    QStringList out;
    for (QString s : parts) {
        s = s.trimmed();
        if (s.isEmpty() || s == ".") continue;
        out << s;
    }
    return out.join('/');
}

void SyncManager::applyGroupsFromConfig() {
    m_groups = AppConfig::instance().syncGroups;
    QSet<QString> ids;
    for (const SyncGroup &g : m_groups) {
        ids.insert(g.id);
        if (!m_status.contains(g.id)) {
            SyncGroupStatus st;
            st.enabled = g.enabled;
            st.state = g.enabled ? "idle" : "disabled";
            st.text = g.enabled ? "尚未检查" : "已停用";
            m_status.insert(g.id, st);
        }
    }
    for (auto it = m_status.begin(); it != m_status.end();) {
        if (!ids.contains(it.key())) it = m_status.erase(it);
        else ++it;
    }
}

void SyncManager::start() {
    if (m_started) return;
    m_started = true;
    applyGroupsFromConfig();
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this](const QString &path) {
        const auto ids = m_watchToGroups.value(path);
        for (const QString &id : ids) m_dirtyGroups.insert(id);
        if (!m_dirtyGroups.isEmpty() && !m_debounceTimer.isActive()) m_debounceTimer.start();
    });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this](const QString &path) {
        const auto ids = m_watchToGroups.value(path);
        for (const QString &id : ids) m_dirtyGroups.insert(id);
        if (!m_dirtyGroups.isEmpty() && !m_debounceTimer.isActive()) m_debounceTimer.start();
    });
    m_periodicTimer.setInterval(5 * 60 * 1000);
    connect(&m_periodicTimer, &QTimer::timeout, this, [this]() {
        if (AppConfig::instance().autoSync) checkAndSyncAll();
    });
    m_periodicTimer.start();
    m_debounceTimer.setSingleShot(true);
    m_debounceTimer.setInterval(8000);
    connect(&m_debounceTimer, &QTimer::timeout, this, [this]() {
        QStringList ids = m_dirtyGroups.values();
        m_dirtyGroups.clear();
        if (!AppConfig::instance().autoSync) return;
        for (const QString &id : ids) {
            SyncGroup g = groupById(id);
            if (!g.id.isEmpty() && g.enabled) enqueueJob(id, true);
        }
    });
    refreshWatcher();
    if (AppConfig::instance().autoSync) scheduleAutoCheck(4000);
}

void SyncManager::shutdown() {
    if (m_currentAbort) m_currentAbort->store(true);
    m_periodicTimer.stop();
    m_debounceTimer.stop();
    ++m_watchGen;
    m_watchPool.clear();
    m_watchPool.waitForDone(1000);
    if (!m_watcher.directories().isEmpty()) m_watcher.removePaths(m_watcher.directories());
    if (!m_watcher.files().isEmpty()) m_watcher.removePaths(m_watcher.files());
    m_watchToGroups.clear();
    m_pool.clear();
    m_pool.waitForDone(3000);
}

QVector<SyncGroup> SyncManager::groups() const {
    return m_groups;
}

SyncGroup SyncManager::groupById(const QString &id) const {
    for (const SyncGroup &g : m_groups) if (g.id == id) return g;
    return SyncGroup();
}

SyncGroupStatus SyncManager::status(const QString &id) const {
    return m_status.value(id);
}

bool SyncManager::autoSync() const {
    return AppConfig::instance().autoSync;
}

void SyncManager::setAutoSync(bool on) {
    AppConfig &cfg = AppConfig::instance();
    if (cfg.autoSync == on) return;
    cfg.autoSync = on;
    saveConfig();
    refreshWatcher();
    if (on) scheduleAutoCheck(1000);
    emit statusChanged();
    emit statusMessage(on ? "已开启自动同步（启动检查 + 每 5 分钟检查 + 本地变化监控）" : "已关闭自动同步");
}

void SyncManager::saveConfig() {
    AppConfig &cfg = AppConfig::instance();
    cfg.syncGroups = m_groups;
    cfg.save();
}

bool SyncManager::addGroup(const SyncGroup &in, QString *err) {
    SyncGroup g = in;
    g.remotePath = normalizeRemotePath(g.remotePath);
    if (g.localDir.trimmed().isEmpty()) { if (err) *err = "请填写本地目录"; return false; }
    QFileInfo lf(g.localDir);
    if (!lf.exists() || !lf.isDir()) { if (err) *err = "本地目录不存在或不是文件夹"; return false; }
    if (g.remotePath.isEmpty() || g.remotePath.split('/', Qt::SkipEmptyParts).contains("..")) {
        if (err) *err = "请填写网盘内的相对目录（例如：图片 或 备份恢复/deepin备份）";
        return false;
    }
    for (const SyncGroup &o : m_groups) {
        if (normalizeRemotePath(o.localDir) == normalizeRemotePath(g.localDir) && o.remotePath == g.remotePath) {
            if (err) *err = "已存在相同的同步组";
            return false;
        }
    }
    if (g.id.isEmpty()) g.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_groups.append(g);
    SyncGroupStatus st;
    st.enabled = g.enabled;
    st.state = g.enabled ? "idle" : "disabled";
    st.text = g.enabled ? "尚未检查" : "已停用";
    m_status.insert(g.id, st);
    saveConfig();
    refreshWatcher();
    emit groupsChanged();
    if (g.enabled && AppConfig::instance().autoSync) scheduleAutoCheck(1000);
    return true;
}

bool SyncManager::updateGroup(const SyncGroup &in, QString *err) {
    SyncGroup g = in;
    g.remotePath = normalizeRemotePath(g.remotePath);
    if (g.localDir.trimmed().isEmpty()) { if (err) *err = "请填写本地目录"; return false; }
    QFileInfo lf(g.localDir);
    if (!lf.exists() || !lf.isDir()) { if (err) *err = "本地目录不存在或不是文件夹"; return false; }
    if (g.remotePath.isEmpty() || g.remotePath.split('/', Qt::SkipEmptyParts).contains("..")) {
        if (err) *err = "请填写网盘内的相对目录（例如：图片 或 备份恢复/deepin备份）";
        return false;
    }
    for (int i = 0; i < m_groups.size(); ++i) {
        if (m_groups.at(i).id == g.id) continue;
        if (normalizeRemotePath(m_groups.at(i).localDir) == normalizeRemotePath(g.localDir) && m_groups.at(i).remotePath == g.remotePath) {
            if (err) *err = "已存在相同的同步组";
            return false;
        }
    }
    bool found = false;
    for (int i = 0; i < m_groups.size(); ++i) {
        if (m_groups.at(i).id == g.id) { m_groups[i] = g; found = true; break; }
    }
    if (!found) { if (err) *err = "同步组不存在"; return false; }
    SyncGroupStatus st;
    st.enabled = g.enabled;
    st.state = g.enabled ? "idle" : "disabled";
    st.text = g.enabled ? "尚未检查" : "已停用";
    m_status.insert(g.id, st);
    saveConfig();
    refreshWatcher();
    emit groupsChanged();
    if (g.enabled && AppConfig::instance().autoSync) scheduleAutoCheck(1000);
    return true;
}

void SyncManager::removeGroup(const QString &id) {
    for (int i = 0; i < m_groups.size(); ++i) {
        if (m_groups.at(i).id == id) { m_groups.removeAt(i); break; }
    }
    m_status.remove(id);
    saveConfig();
    refreshWatcher();
    emit groupsChanged();
}

void SyncManager::setGroupEnabled(const QString &id, bool enabled) {
    for (int i = 0; i < m_groups.size(); ++i) {
        if (m_groups.at(i).id == id) {
            if (m_groups[i].enabled == enabled) return;
            m_groups[i].enabled = enabled;
            SyncGroupStatus st;
            st.enabled = enabled;
            st.state = enabled ? "idle" : "disabled";
            st.text = enabled ? "尚未检查" : "已停用";
            m_status.insert(id, st);
            saveConfig();
            refreshWatcher();
            emit groupsChanged();
            emit statusChanged();
            if (enabled && AppConfig::instance().autoSync) scheduleAutoCheck(1000);
            return;
        }
    }
}

void SyncManager::updateStatus(const QString &id, const QString &state, const QString &text) {
    SyncGroupStatus st;
    st.state = state;
    st.text = text;
    SyncGroup g = groupById(id);
    st.enabled = g.id.isEmpty() ? true : g.enabled;
    m_status.insert(id, st);
    emit statusChanged();
}

void SyncManager::scheduleAutoCheck(int delayMs) {
    QTimer::singleShot(delayMs, this, [this]() {
        if (AppConfig::instance().autoSync) checkAndSyncAll();
    });
}

void SyncManager::enqueueJob(const QString &id, bool execute) {
    SyncGroup g = groupById(id);
    if (g.id.isEmpty() || !g.enabled) return;
    for (QueuedJob &q : m_queue) {
        if (q.id == id) {
            if (execute) q.execute = true;
            return;
        }
    }
    QueuedJob q;
    q.id = id;
    q.execute = execute;
    m_queue.append(q);
    if (!m_running) startNextJob();
}

void SyncManager::startNextJob() {
    while (!m_queue.isEmpty()) {
        QueuedJob job = m_queue.takeFirst();
        SyncGroup g = groupById(job.id);
        if (g.id.isEmpty() || !g.enabled) continue;
        m_running = true;
        updateStatus(g.id, job.execute ? "syncing" : "checking", job.execute ? "同步中..." : "检查中...");
        SyncJob *w = new SyncJob();
        w->g = g;
        w->execute = job.execute;
        w->abortFlag = std::make_shared<std::atomic<bool>>(false);
        m_currentAbort = w->abortFlag;
        m_pool.start(w);
        return;
    }
    m_running = false;
}

void SyncManager::checkAll() {
    for (const SyncGroup &g : m_groups) {
        if (g.enabled) enqueueJob(g.id, false);
    }
    if (m_queue.isEmpty() && !m_running) emit statusMessage("没有已启用的同步组");
}

void SyncManager::checkAndSyncAll() {
    for (const SyncGroup &g : m_groups) {
        if (g.enabled) enqueueJob(g.id, true);
    }
}

void SyncManager::syncGroups(const QStringList &ids) {
    for (const QString &id : ids) {
        SyncGroup g = groupById(id);
        if (g.id.isEmpty()) continue;
        if (!g.enabled) {
            emit statusMessage("已停用，跳过：" + g.localDir);
            continue;
        }
        enqueueJob(id, true);
    }
}

void SyncManager::refreshWatcher() {
    const int gen = ++m_watchGen;
    const bool enabled = AppConfig::instance().autoSync;
    const QVector<SyncGroup> groupsCopy = m_groups;
    if (m_watchPool.maxThreadCount() != 1) m_watchPool.setMaxThreadCount(1);
    m_watchPool.start([this, gen, enabled, groupsCopy]() {
        lowerCurrentThreadPriority();
        QStringList dirs;
        QHash<QString, QSet<QString>> map;
        if (enabled) {
            int count = 0;
            const int maxPaths = 2000;
            for (const SyncGroup &g : groupsCopy) {
                if (!g.enabled) continue;
                std::function<void(const QString &)> addDir = [&](const QString &abs) {
                    if (count >= maxPaths) return;
                    QFileInfo fi(abs);
                    if (!fi.isDir()) return;
                    if (!map.contains(abs)) {
                        dirs << abs;
                        map.insert(abs, QSet<QString>());
                        ++count;
                    }
                    map[abs].insert(g.id);
                    QDir d(abs);
                    const QFileInfoList subs = d.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
                    for (const QFileInfo &e : subs) {
                        if (e.isSymLink()) continue;
                        addDir(e.absoluteFilePath());
                    }
                };
                addDir(g.localDir);
            }
        }
        if (gen != m_watchGen.load()) return;
        QMetaObject::invokeMethod(this, [this, gen, dirs, map]() {
            if (gen != m_watchGen.load()) return;
            QStringList oldDirs = m_watcher.directories();
            if (!oldDirs.isEmpty()) m_watcher.removePaths(oldDirs);
            if (!m_watcher.files().isEmpty()) m_watcher.removePaths(m_watcher.files());
            m_watchToGroups = map;
            if (!dirs.isEmpty()) m_watcher.addPaths(dirs);
        }, Qt::QueuedConnection);
    });
}

void SyncManager::onWatcherFired() {
    if (!m_dirtyGroups.isEmpty() && !m_debounceTimer.isActive()) m_debounceTimer.start();
}

void SyncManager::onJobFinished(const QString &groupId, bool ok, const QString &error, bool executed,
                                bool changed, int toUpload, int toDelete, int toMkdir,
                                qint64 uploadBytes, int doneUploads, int failedUploads,
                                int skippedUnreadable) {
    SyncGroup g = groupById(groupId);
    if (g.id.isEmpty()) { startNextJob(); return; }
    const QString skipNote = skippedUnreadable > 0
                                 ? QString("（跳过 %1 个无权限文件）").arg(skippedUnreadable)
                                 : QString();
    if (!ok) {
        updateStatus(groupId, "error", "错误：" + error + skipNote);
        emit statusMessage(QString("同步组出错（%1）：%2%3").arg(g.remotePath, error, skipNote));
    } else if (failedUploads > 0) {
        updateStatus(groupId, "error", QString("部分失败：%1 个文件上传失败%2").arg(failedUploads).arg(skipNote));
        emit statusMessage(QString("同步部分失败：%1 个文件上传失败%2").arg(failedUploads).arg(skipNote));
    } else if (executed) {
        updateStatus(groupId, "uptodate", "已是最新" + skipNote);
        if (changed) {
            emit statusMessage(QString("同步完成（%1）：上传 %2 项，删除 %3 项，新建目录 %4 个%5")
                                   .arg(g.remotePath).arg(doneUploads).arg(toDelete).arg(toMkdir).arg(skipNote));
        }
    } else if (toUpload + toDelete + toMkdir == 0) {
        updateStatus(groupId, "uptodate", "已是最新" + skipNote);
    } else {
        updateStatus(groupId, "pending",
                     QString("待同步：上传 %1 项、删除 %2 项（%3）%4")
                         .arg(toUpload).arg(toDelete).arg(humanBytes(uploadBytes)).arg(skipNote));
    }
    if (executed && ok) refreshWatcher();
    startNextJob();
}
