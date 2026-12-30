#include "transfer.h"
#include "config.h"
#include "threadprio.h"
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QDateTime>
#include <QMimeDatabase>
#include <QCryptographicHash>
#include <QThread>
#include <QMetaObject>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSet>
#include <sys/statvfs.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <cstring>
#include <mutex>
#include <QElapsedTimer>
#include <QTimer>

struct UploadSession {
    QString sourcePath;
    qint64 sourceSize = 0;
    qint64 sourceMtimeMs = 0;
    QString remoteParentFid;
    QString remoteName;
    qint64 size = 0;
    QString md5;
    QString sha1;
    QString mime;
    QString cachePath;
    bool hasPre = false;
    PreInfo pre;
    QStringList etags;
    bool committed = false;
};

static QString uploadSessionPath(const QString &cachePath) {
    return cachePath + ".session.json";
}

static QString directSessionDir() {
    return AppConfig::configDir() + "/upload_sessions";
}

static QString directSessionPath(const QString &sourcePath, const QString &parentFid,
                                 const QString &remoteName) {
    const QString key = sourcePath + "|" + parentFid + "|" + remoteName;
    const QString h = QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Md5).toHex());
    return directSessionDir() + "/" + h + ".json";
}

static QJsonObject preToJson(const PreInfo &p) {
    QJsonObject o;
    o["taskId"] = p.taskId; o["uploadId"] = p.uploadId; o["objKey"] = p.objKey;
    o["uploadUrl"] = p.uploadUrl; o["bucket"] = p.bucket; o["authInfo"] = p.authInfo;
    o["callbackUrl"] = p.callbackUrl; o["callbackBody"] = p.callbackBody;
    o["fid"] = p.fid; o["partSize"] = p.partSize; o["finish"] = p.finish;
    return o;
}

static PreInfo preFromJson(const QJsonObject &o) {
    PreInfo p;
    p.taskId = o.value("taskId").toString(); p.uploadId = o.value("uploadId").toString();
    p.objKey = o.value("objKey").toString(); p.uploadUrl = o.value("uploadUrl").toString();
    p.bucket = o.value("bucket").toString(); p.authInfo = o.value("authInfo").toString();
    p.callbackUrl = o.value("callbackUrl").toString(); p.callbackBody = o.value("callbackBody").toString();
    p.fid = o.value("fid").toString(); p.partSize = o.value("partSize").toInt(4 * 1024 * 1024);
    p.finish = o.value("finish").toBool(false);
    return p;
}

static bool saveUploadSessionTo(const QString &filePath, const UploadSession &s) {
    if (filePath.isEmpty()) return false;
    QJsonObject o;
    o["version"] = 1;
    o["sourcePath"] = s.sourcePath;
    o["sourceSize"] = s.sourceSize;
    o["sourceMtimeMs"] = s.sourceMtimeMs;
    o["remoteParentFid"] = s.remoteParentFid;
    o["remoteName"] = s.remoteName;
    o["size"] = s.size;
    o["md5"] = s.md5;
    o["sha1"] = s.sha1;
    o["mime"] = s.mime;
    o["cachePath"] = s.cachePath;
    o["hasPre"] = s.hasPre;
    o["pre"] = preToJson(s.pre);
    QJsonArray arr;
    for (const QString &e : s.etags) arr.append(e);
    o["etags"] = arr;
    o["committed"] = s.committed;
    QDir().mkpath(QFileInfo(filePath).absolutePath());
    QSaveFile f(filePath);
    if (!f.open(QIODevice::WriteOnly)) return false;
    f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
    return f.commit();
}

static bool saveUploadSession(const UploadSession &s) {
    if (s.cachePath.isEmpty()) return false;
    return saveUploadSessionTo(uploadSessionPath(s.cachePath), s);
}

static bool loadUploadSession(const QString &filePath, UploadSession &s) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) return false;
    QJsonParseError pe;
    QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) return false;
    QJsonObject o = doc.object();
    if (o.value("version").toInt() != 1) return false;
    s = UploadSession();
    s.sourcePath = o.value("sourcePath").toString();
    s.sourceSize = (qint64)o.value("sourceSize").toDouble();
    s.sourceMtimeMs = (qint64)o.value("sourceMtimeMs").toDouble();
    s.remoteParentFid = o.value("remoteParentFid").toString();
    s.remoteName = o.value("remoteName").toString();
    s.size = (qint64)o.value("size").toDouble();
    s.md5 = o.value("md5").toString();
    s.sha1 = o.value("sha1").toString();
    s.mime = o.value("mime").toString();
    s.cachePath = o.value("cachePath").toString();
    s.hasPre = o.value("hasPre").toBool(false);
    s.pre = preFromJson(o.value("pre").toObject());
    s.etags.clear();
    for (const QJsonValue &v : o.value("etags").toArray()) s.etags << v.toString();
    s.committed = o.value("committed").toBool(false);
    return true;
}

static bool sessionErrorInvalid(const QString &e) {
    return e.contains("HTTP 403") || e.contains("HTTP 404") || e.contains("NoSuchUpload")
        || e.contains("uploadId", Qt::CaseInsensitive) || e.contains("上传授权")
        || e.contains("已过期") || e.contains("task 不存在") || e.contains("任务不存在");
}

class UploadJob : public QRunnable {
public:
    int id;
    explicit UploadJob(int id) : id(id) { setAutoDelete(true); }

    void run() override {
        lowerCurrentThreadPriority();
        TransferManager &mgr = TransferManager::instance();
        QuarkApi &api = QuarkApi::instance();
        auto flag = mgr.cancelFlag(id);
        if (!flag) return;
        {
            auto cur = mgr.cancelFlag(id);
            if (cur != flag) return;
        }
        TransferTask t = mgr.taskCopy(id);
        if (t.state == TransferTask::Canceled || t.state == TransferTask::Done ||
            t.state == TransferTask::Paused) return;
        AppConfig cfg = AppConfig::instance();
        QString err;
        QString uploadPath;
        UploadSession session;
        bool sessionLoaded = false;
        auto canceled = [&]() { return flag->load(); };
        auto pausedNow = [&]() { return mgr.isPaused(id); };
        auto directSessionFile = [&]() {
            return directSessionPath(QFileInfo(t.sourcePath).absoluteFilePath(),
                                     t.remoteParentFid, t.remoteName);
        };
        auto saveSession = [&]() -> bool {
            if (cfg.useCache) {
                if (session.cachePath.isEmpty()) session.cachePath = t.cachePath;
                return saveUploadSession(session);
            }
            return saveUploadSessionTo(directSessionFile(), session);
        };
        auto removeSessionFile = [&]() {
            if (cfg.useCache) {
                if (!session.cachePath.isEmpty()) QFile::remove(uploadSessionPath(session.cachePath));
                return;
            }
            QFile::remove(directSessionFile());
        };
        auto cleanupCache = [&]() {
            if (!cfg.useCache) {
                QFile::remove(directSessionFile());
                return;
            }
            if (!uploadPath.isEmpty() && t.cachePath.isEmpty()) QFile::remove(uploadPath);
            if (!t.cachePath.isEmpty()) {
                QFile::remove(uploadSessionPath(t.cachePath));
                QFile::remove(t.cachePath);
                mgr.updateTask(id, [](TransferTask &tt) { tt.cachePath.clear(); });
                t.cachePath.clear();
            }
        };
        auto cancelNow = [&]() {
            cleanupCache();
            mgr.setCanceled(id);
        };
        auto pauseNow = [&]() {
            if (cfg.useCache && t.cachePath.isEmpty()) {
                cleanupCache();
                if (!uploadPath.isEmpty()) QFile::remove(uploadPath);
            }
            mgr.setPaused(id);
        };
        auto stopped = [&]() -> bool {
            if (!canceled()) return false;
            if (mgr.consumeStalledAbort(id)) {
                mgr.failOrAutoRetry(id, "传输超时，已自动重试");
                return true;
            }
            if (pausedNow()) pauseNow(); else cancelNow();
            return true;
        };
        auto fail = [&](const QString &e) {
            if (canceled()) {
                if (mgr.consumeStalledAbort(id)) {
                    mgr.failOrAutoRetry(id, e.isEmpty() ? "传输超时" : e);
                    return;
                }
                if (pausedNow()) pauseNow(); else cancelNow();
                return;
            }
            mgr.failOrAutoRetry(id, e);
        };

        mgr.setRunning(id);
        if (cfg.useCache) uploadPath = t.cachePath;
        else uploadPath = t.sourcePath;
        bool haveHashes = !t.md5.isEmpty() && !t.sha1.isEmpty();
        bool pathOk = !uploadPath.isEmpty() && QFileInfo(uploadPath).exists() && QFileInfo(uploadPath).size() == t.size;
        if (haveHashes && !pathOk) {
            haveHashes = false;
            uploadPath.clear();
            if (cfg.useCache) mgr.updateTask(id, [](TransferTask &tt) { tt.cachePath.clear(); });
        }

        QString sourceAbs = QFileInfo(t.sourcePath).absoluteFilePath();
        qint64 sourceMtime = QFileInfo(t.sourcePath).lastModified().toMSecsSinceEpoch();

        if (haveHashes && cfg.useCache && !uploadPath.isEmpty()) {
            UploadSession s;
            if (loadUploadSession(uploadSessionPath(uploadPath), s) && s.cachePath == uploadPath
                && s.size == t.size && s.md5 == t.md5 && s.sha1 == t.sha1
                && s.remoteParentFid == t.remoteParentFid && s.remoteName == t.remoteName) {
                session = s;
                sessionLoaded = true;
            }
        } else if (!cfg.useCache) {
            UploadSession s;
            QString dsPath = directSessionPath(sourceAbs, t.remoteParentFid, t.remoteName);
            if (loadUploadSession(dsPath, s) && s.sourcePath == sourceAbs && s.size == t.size
                && s.sourceSize == t.size
                && (s.sourceMtimeMs == 0 || s.sourceMtimeMs == sourceMtime)
                && s.remoteParentFid == t.remoteParentFid && s.remoteName == t.remoteName
                && !s.md5.isEmpty() && !s.sha1.isEmpty()) {
                session = s;
                sessionLoaded = true;
                t.md5 = s.md5;
                t.sha1 = s.sha1;
                haveHashes = true;
                pathOk = true;
                QString m5 = t.md5, s1 = t.sha1;
                mgr.updateTask(id, [&](TransferTask &tt) { tt.md5 = m5; tt.sha1 = s1; });
                if (s.hasPre && s.pre.partSize > 0) {
                    int partsTot = (int)((t.size + s.pre.partSize - 1) / s.pre.partSize);
                    qint64 doneBytes = qMin<qint64>(t.size, (qint64)s.etags.size() * s.pre.partSize);
                    mgr.setDone(id, doneBytes);
                    if (s.etags.size() < partsTot) mgr.setPhase(id, "继续上传");
                }
            }
        }

        if (!haveHashes && cfg.useCache) {
            QDir cd(cfg.cacheDir);
            QSet<QString> activeCaches;
            for (const TransferTask &ot : mgr.snapshot()) {
                if (ot.id == id) continue;
                if ((ot.state == TransferTask::Waiting || ot.state == TransferTask::Running) && !ot.cachePath.isEmpty())
                    activeCaches.insert(ot.cachePath);
            }
            const auto files = cd.entryInfoList(QStringList() << "*.part.session.json", QDir::Files, QDir::Time);
            for (const QFileInfo &sf : files) {
                UploadSession s;
                if (!loadUploadSession(sf.absoluteFilePath(), s)) continue;
                if (s.sourcePath != sourceAbs || s.sourceSize != t.size || s.size != t.size) continue;
                if (s.sourceMtimeMs != sourceMtime) continue;
                if (s.remoteParentFid != t.remoteParentFid || s.remoteName != t.remoteName) continue;
                if (s.cachePath.isEmpty() || activeCaches.contains(s.cachePath)) continue;
                QFileInfo cf(s.cachePath);
                if (!cf.exists() || cf.size() != t.size) continue;
                if (s.md5.isEmpty() || s.sha1.isEmpty()) continue;
                uploadPath = s.cachePath;
                t.cachePath = s.cachePath;
                t.md5 = s.md5;
                t.sha1 = s.sha1;
                session = s;
                sessionLoaded = true;
                haveHashes = true;
                pathOk = true;
                QString cp = t.cachePath, m5 = t.md5, s1 = t.sha1;
                mgr.updateTask(id, [&](TransferTask &tt) { tt.cachePath = cp; tt.md5 = m5; tt.sha1 = s1; });
                mgr.setPhase(id, "继续上传");
                break;
            }
        }

        if (!haveHashes) {
            QCryptographicHash md5(QCryptographicHash::Md5);
            QCryptographicHash sha1(QCryptographicHash::Sha1);
            if (cfg.useCache) {
                QDir().mkpath(cfg.cacheDir);
                qint64 offset = 0;
                QFileInfo partialInfo(uploadPath);
                bool keepPartial = !uploadPath.isEmpty() && partialInfo.exists() && partialInfo.isFile()
                                   && partialInfo.size() > 0 && partialInfo.size() <= t.size;
                if (!keepPartial && !uploadPath.isEmpty() && QFileInfo::exists(uploadPath)) {
                    QFile::remove(uploadPath);
                }
                if (keepPartial) {
                    offset = partialInfo.size();
                } else {
                    uploadPath = QString("%1/upload_%2_%3.part")
                                     .arg(cfg.cacheDir).arg(id).arg(QDateTime::currentMSecsSinceEpoch());
                }
                t.cachePath = uploadPath;
                QString storedCache = uploadPath;
                mgr.updateTask(id, [&](TransferTask &tt) { tt.cachePath = storedCache; });
                struct statvfs sv;
                if (statvfs(cfg.cacheDir.toLocal8Bit().constData(), &sv) == 0) {
                    qint64 freeBytes = (qint64)sv.f_bavail * (qint64)sv.f_frsize;
                    qint64 need = qMax<qint64>(0, t.size - offset) + 64LL * 1024 * 1024;
                    if (freeBytes < need) {
                        auto human = [](qint64 b) {
                            return QString::number(b / 1073741824.0, 'f', 2) + " GB";
                        };
                        cleanupCache();
                        fail(QString("缓存目录剩余空间不足（需要约 %1，可用 %2），请清理磁盘或关闭“中转缓存”后重试")
                                 .arg(human(need), human(freeBytes)));
                        return;
                    }
                }
                if (offset > 0) {
                    mgr.setDone(id, offset);
                    mgr.setPhase(id, "缓存中");
                    QFile existing(uploadPath);
                    if (!existing.open(QIODevice::ReadOnly)) {
                        cleanupCache();
                        fail("无法读取已有缓存文件：" + existing.errorString());
                        return;
                    }
                    QByteArray hbuf;
                    hbuf.resize(1024 * 1024);
                    qint64 hashed = 0;
                    while (hashed < offset) {
                        if (canceled()) { existing.close(); stopped(); return; }
                        qint64 n = existing.read(hbuf.data(), qMin<qint64>(hbuf.size(), offset - hashed));
                        if (n <= 0) { existing.close(); cleanupCache(); fail("读取已有缓存文件失败"); return; }
                        md5.addData(hbuf.constData(), (int)n);
                        sha1.addData(hbuf.constData(), (int)n);
                        hashed += n;
                    }
                    existing.close();
                } else {
                    mgr.setDone(id, 0);
                    mgr.setPhase(id, "缓存中");
                }
                QFile src(t.sourcePath);
                QFile dst(uploadPath);
                if (!src.open(QIODevice::ReadOnly)) { cleanupCache(); fail("无法读取源文件：" + src.errorString()); return; }
                if (offset > 0 && !src.seek(offset)) {
                    src.close();
                    cleanupCache();
                    fail("无法定位源文件断点");
                    return;
                }
                QIODevice::OpenMode dstMode = offset > 0 ? QIODevice::ReadWrite
                                                        : (QIODevice::WriteOnly | QIODevice::Truncate);
                if (!dst.open(dstMode)) {
                    src.close();
                    cleanupCache();
                    fail("无法创建缓存文件：" + dst.errorString());
                    return;
                }
                if (offset > 0) dst.seek(offset);
                QByteArray buf;
                buf.resize(1024 * 1024);
                while (true) {
                    if (canceled()) { src.close(); dst.close(); stopped(); return; }
                    qint64 n = src.read(buf.data(), buf.size());
                    if (n < 0) { src.close(); dst.close(); fail("读取源文件失败"); cleanupCache(); return; }
                    if (n == 0) break;
                    if (dst.write(buf.constData(), n) != n) {
                        src.close(); dst.close();
                        fail("写入缓存文件失败：" + dst.errorString());
                        cleanupCache(); return;
                    }
                    md5.addData(buf.constData(), (int)n);
                    sha1.addData(buf.constData(), (int)n);
                    mgr.addProgress(id, n);
                }
                dst.close();
                src.close();
                if (QFileInfo(uploadPath).size() != t.size) {
                    fail("缓存后文件大小与预期不一致"); cleanupCache(); return;
                }
            } else {
                mgr.setDone(id, 0);
                mgr.setPhase(id, "校验中");
                QFile src(t.sourcePath);
                if (!src.open(QIODevice::ReadOnly)) { fail("无法读取源文件：" + src.errorString()); return; }
                QByteArray buf;
                buf.resize(1024 * 1024);
                while (true) {
                    if (canceled()) { src.close(); stopped(); return; }
                    qint64 n = src.read(buf.data(), buf.size());
                    if (n < 0) { src.close(); fail("读取源文件失败"); return; }
                    if (n == 0) break;
                    md5.addData(buf.constData(), (int)n);
                    sha1.addData(buf.constData(), (int)n);
                    mgr.addProgress(id, n);
                }
                src.close();
            }
            QString md5hex = QString::fromLatin1(md5.result().toHex());
            QString sha1hex = QString::fromLatin1(sha1.result().toHex());
            t.md5 = md5hex;
            t.sha1 = sha1hex;
            t.cachePath = cfg.useCache ? uploadPath : QString();
            QString storedCache = t.cachePath;
            mgr.updateTask(id, [&](TransferTask &tt) {
                tt.md5 = md5hex; tt.sha1 = sha1hex; tt.cachePath = storedCache;
            });
            mgr.setDone(id, 0);
        }

        QString mime = session.mime;
        if (mime.isEmpty()) mime = t.mime.isEmpty() ? QString("application/octet-stream") : t.mime;
        if (!sessionLoaded) {
            session = UploadSession();
            session.sourcePath = sourceAbs;
            session.sourceSize = t.size;
            session.sourceMtimeMs = sourceMtime;
            session.remoteParentFid = t.remoteParentFid;
            session.remoteName = t.remoteName;
            session.size = t.size;
            session.md5 = t.md5;
            session.sha1 = t.sha1;
            session.mime = mime;
            session.cachePath = cfg.useCache ? t.cachePath : QString();
            saveSession();
        } else {
            session.mime = mime;
        }

        bool resumed = false;
        bool committed = false;
        bool finished = false;
        PreInfo pre;
        QStringList etags;
        bool needFreshSetup = true;
        if (session.hasPre && session.pre.partSize > 0
            && !session.pre.taskId.isEmpty() && !session.pre.uploadId.isEmpty()
            && !session.pre.objKey.isEmpty() && !session.pre.uploadUrl.isEmpty() && t.size > 0) {
            pre = session.pre;
            etags = session.etags;
            committed = session.committed;
            int parts = (int)((t.size + pre.partSize - 1) / pre.partSize);
            if (parts > 0 && etags.size() <= parts) {
                resumed = true;
                needFreshSetup = false;
            }
        }

        for (int freshAttempt = 0; freshAttempt < 2; ++freshAttempt) {
            if (needFreshSetup) {
                mgr.setPhase(id, "准备上传");
                pre = PreInfo();
                if (!api.uploadPre(t.remoteParentFid, t.remoteName, t.size, mime, pre, err)) { fail(err); return; }
                if (pre.finish) {
                    cleanupCache();
                    mgr.setDone(id, t.size);
                    mgr.setDoneState(id, "秒传成功");
                    emit mgr.directoryChanged(t.remoteParentFid);
                    return;
                }
                bool hashFinish = false;
                if (!api.uploadHash(pre.taskId, t.md5, t.sha1, hashFinish, err)) { fail(err); return; }
                if (hashFinish) {
                    cleanupCache();
                    mgr.setDone(id, t.size);
                    mgr.setDoneState(id, "秒传成功");
                    emit mgr.directoryChanged(t.remoteParentFid);
                    return;
                }
                etags.clear();
                committed = false;
                resumed = false;
                session.hasPre = true;
                session.pre = pre;
                session.etags.clear();
                session.committed = false;
                saveSession();
                needFreshSetup = false;
            }

            int partSize = pre.partSize;
            int parts = t.size == 0 ? 0 : (int)((t.size + partSize - 1) / partSize);
            if (parts == 0) { fail("空文件未命中秒传，无法上传"); return; }

            if (!committed) {
                qint64 doneBytes = qMin<qint64>(t.size, (qint64)etags.size() * partSize);
                mgr.setDone(id, doneBytes);
                mgr.setPhase(id, resumed && !etags.isEmpty()
                                 ? QString("继续上传（已完成 %1/%2）").arg(etags.size()).arg(parts)
                                 : "上传中");
                bool broke = false;
                for (int partIndex = etags.size(); partIndex < parts; ++partIndex) {
                    if (stopped()) return;
                    int partNumber = partIndex + 1;
                    qint64 off = (qint64)partIndex * partSize;
                    qint64 len = qMin((qint64)partSize, t.size - off);
                    QString etag, partErr;
                    bool ok = false;
                    for (int attempt = 0; attempt < 3; ++attempt) {
                        if (stopped()) return;
                        qint64 reported = 0;
                        if (attempt > 0) QThread::msleep(800);
                        ok = api.uploadPart(pre, mime, partNumber, uploadPath, off, len, flag.get(),
                                            [&](qint64 n) {
                                                reported += n;
                                                mgr.addProgress(id, n);
                                            },
                                            etag, partErr);
                        if (ok) break;
                        if (reported) mgr.addProgress(id, -reported);
                        if (partErr == "已取消" || canceled()) { if (stopped()) return; }
                    }
                    if (!ok) {
                        if (resumed && freshAttempt == 0 && sessionErrorInvalid(partErr)) {
                            broke = true;
                            break;
                        }
                        fail(QString("分片 %1/%2 上传失败：%3").arg(partNumber).arg(parts).arg(partErr));
                        return;
                    }
                    etags << etag;
                    session.etags = etags;
                    saveSession();
                }
                if (broke) {
                    removeSessionFile();
                    resumed = false;
                    needFreshSetup = true;
                    mgr.setDone(id, 0);
                    continue;
                }

                mgr.setPhase(id, "合并中");
                if (!api.uploadCommit(pre, etags, err)) {
                    if (resumed && freshAttempt == 0 && sessionErrorInvalid(err)) {
                        removeSessionFile();
                        resumed = false;
                        needFreshSetup = true;
                        mgr.setDone(id, 0);
                        continue;
                    }
                    fail(err);
                    return;
                }
                committed = true;
                session.etags = etags;
                session.committed = true;
                saveSession();
            }

            if (stopped()) return;
            mgr.setPhase(id, "完成中");
            if (!api.uploadFinish(pre, err)) {
                if (resumed && freshAttempt == 0 && sessionErrorInvalid(err)) {
                    removeSessionFile();
                    resumed = false;
                    committed = false;
                    needFreshSetup = true;
                    mgr.setDone(id, 0);
                    continue;
                }
                fail(err);
                return;
            }
            finished = true;
            break;
        }
        if (!finished) { fail(err.isEmpty() ? "上传失败" : err); return; }
        QThread::msleep(600);
        cleanupCache();
        mgr.setDone(id, t.size);
        mgr.setDoneState(id, "已完成");
        emit mgr.directoryChanged(t.remoteParentFid);
    }
};

class PrepareUploadJob : public QRunnable {
public:
    QString localDir;
    QString parentFid;
    void run() override {
        lowerCurrentThreadPriority();
        TransferManager &mgr = TransferManager::instance();
        QString rootName = QFileInfo(localDir).fileName();
        if (rootName.isEmpty()) rootName = "未命名文件夹";
        QString err;
        QString rootFid = mgr.ensureRemoteDir(parentFid, rootName, err);
        if (rootFid.isEmpty()) {
            emit mgr.statusMessage("创建远程文件夹失败：" + err);
            return;
        }
        QVector<PreparedUpload> out;
        walk(localDir, rootFid, rootName + "/", out, err);
        if (!err.isEmpty()) emit mgr.statusMessage("准备上传时出错：" + err);
        if (out.isEmpty()) {
            emit mgr.statusMessage(QString("文件夹 %1 中没有可上传的文件").arg(rootName));
            return;
        }
        QMetaObject::invokeMethod(&mgr, [out]() {
            TransferManager::instance().enqueuePreparedUploadFiles(out);
        }, Qt::QueuedConnection);
    }
    void walk(const QString &localPath, const QString &remoteFid, const QString &prefix,
              QVector<PreparedUpload> &out, QString &err) {
        TransferManager &mgr = TransferManager::instance();
        QDir d(localPath);
        QFileInfoList entries = d.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden, QDir::Name);
        for (const QFileInfo &e : entries) {
            if (e.isSymLink()) continue;
            if (e.isDir()) {
                QString e2;
                QString childFid = mgr.ensureRemoteDir(remoteFid, e.fileName(), e2);
                if (childFid.isEmpty()) { err = e2; continue; }
                walk(e.absoluteFilePath(), childFid, prefix + e.fileName() + "/", out, err);
            } else {
                PreparedUpload p;
                p.localPath = e.absoluteFilePath();
                p.remoteParentFid = remoteFid;
                p.remoteName = mgr.reserveRemoteFileName(remoteFid, e.fileName());
                p.displayName = prefix + e.fileName();
                out.append(p);
            }
        }
    }
};

class PrepareSingleUploadJob : public QRunnable {
public:
    QString localPath;
    QString parentFid;
    QString displayName;
    PrepareSingleUploadJob() { setAutoDelete(true); }
    void run() override {
        lowerCurrentThreadPriority();
        TransferManager &mgr = TransferManager::instance();
        QFileInfo fi(localPath);
        if (!fi.exists() || !fi.isFile()) return;
        QString lp = fi.absoluteFilePath();
        QString remoteName = mgr.reserveRemoteFileName(parentFid, fi.fileName());
        QString pf = parentFid;
        QString dn = displayName;
        QMetaObject::invokeMethod(&mgr, [lp, pf, remoteName, dn]() {
            TransferManager::instance().enqueueUploadFileExact(lp, pf, remoteName, dn);
        }, Qt::QueuedConnection);
    }
};

class PrepareDownloadJob : public QRunnable {
public:
    QVector<QuarkFile> dirs;
    QString targetDir;
    void run() override {
        lowerCurrentThreadPriority();
        TransferManager &mgr = TransferManager::instance();
        QuarkApi &api = QuarkApi::instance();
        QVector<PreparedDownload> out;
        for (const QuarkFile &d : dirs) {
            QString base = targetDir + "/" + d.name;
            QDir().mkpath(base);
            walk(api, mgr, d.fid, d.name + "/", out);
        }
        if (!out.isEmpty()) {
            const QString td = targetDir;
            QMetaObject::invokeMethod(&mgr, [out, td]() {
                TransferManager::instance().enqueuePreparedDownloadFiles(out, td);
            }, Qt::QueuedConnection);
        } else {
            emit mgr.statusMessage("所选文件夹中没有可下载的文件");
        }
    }
    void walk(QuarkApi &api, TransferManager &mgr, const QString &remoteFid, const QString &prefix,
              QVector<PreparedDownload> &out) {
        QVector<QuarkFile> lst;
        QString err;
        if (!api.listDir(remoteFid, lst, err)) {
            emit mgr.statusMessage("读取远程目录失败：" + err);
            return;
        }
        for (const QuarkFile &f : lst) {
            if (f.dir) {
                QDir().mkpath(targetDir + "/" + prefix + f.name);
                walk(api, mgr, f.fid, prefix + f.name + "/", out);
            } else {
                PreparedDownload p;
                p.fid = f.fid;
                p.name = f.name;
                p.size = f.size;
                p.displayName = prefix + f.name;
                out.append(p);
            }
        }
    }
};

struct DownloadShared {
    std::atomic<int> next{0};
    std::atomic<bool> failed{false};
    std::mutex errMu;
    QString error;
};

class DownloadRangeJob : public QRunnable {
public:
    int taskId;
    QString url;
    qint64 totalSize;
    int fd;
    qint64 chunkSize;
    int chunks;
    QSharedPointer<DownloadShared> shared;
    QSharedPointer<std::atomic<bool>> cancel;

    void run() override {
        lowerCurrentThreadPriority();
        TransferManager &mgr = TransferManager::instance();
        QuarkApi &api = QuarkApi::instance();
        while (!cancel->load() && !shared->failed.load()) {
            int idx = shared->next.fetch_add(1);
            if (idx >= chunks) break;
            if (mgr.isChunkDone(taskId, idx)) continue;
            qint64 off = (qint64)idx * chunkSize;
            qint64 len = qMin(chunkSize, totalSize - off);
            qint64 reported = 0;
            bool ok = false;
            QString err;
            for (int attempt = 0; attempt < 3 && !cancel->load() && !shared->failed.load(); ++attempt) {
                if (reported) { mgr.addProgress(taskId, -reported); reported = 0; }
                err.clear();
                ok = api.downloadRange(url, off, len, fd, cancel.get(), [&](qint64 n) {
                    reported += n;
                    mgr.addProgress(taskId, n);
                }, err);
                if (ok) break;
                if (cancel->load() || err == "已取消") break;
                QThread::msleep(500);
            }
            if (!ok && !cancel->load()) {
                bool expected = false;
                if (shared->failed.compare_exchange_strong(expected, true)) {
                    std::lock_guard<std::mutex> lk(shared->errMu);
                    shared->error = err;
                }
                break;
            }
            if (ok) mgr.markChunkDone(taskId, idx);
        }
    }
};

class DownloadJob : public QRunnable {
public:
    int id;
    explicit DownloadJob(int id) : id(id) { setAutoDelete(true); }

    void run() override {
        lowerCurrentThreadPriority();
        TransferManager &mgr = TransferManager::instance();
        QuarkApi &api = QuarkApi::instance();
        auto flag = mgr.cancelFlag(id);
        if (!flag) return;
        {
            auto cur = mgr.cancelFlag(id);
            if (cur != flag) return;
        }
        TransferTask t = mgr.taskCopy(id);
        if (t.state == TransferTask::Canceled || t.state == TransferTask::Done ||
            t.state == TransferTask::Paused) return;
        AppConfig cfg = AppConfig::instance();
        QString err;
        auto pausedNow = [&]() { return mgr.isPaused(id); };
        auto stopState = [&]() {
            if (pausedNow()) mgr.setPaused(id);
            else mgr.setCanceled(id);
        };
        auto fail = [&](const QString &e) {
            if (flag->load()) {
                if (mgr.consumeStalledAbort(id)) {
                    mgr.failOrAutoRetry(id, e.isEmpty() ? "传输超时" : e);
                    return;
                }
                stopState();
            } else {
                mgr.failOrAutoRetry(id, e);
            }
        };
        mgr.setRunning(id);
        if (t.size == 0) {
            mgr.setDone(id, 0);
            QDir().mkpath(QFileInfo(t.destPath).absolutePath());
            QFile f(t.destPath);
            if (!f.open(QIODevice::WriteOnly)) { fail("无法创建本地文件：" + f.errorString()); return; }
            f.close();
            mgr.setDoneState(id, "已完成");
            return;
        }
        const qint64 chunkSize = 8LL * 1024 * 1024;
        int chunks = (int)((t.size + chunkSize - 1) / chunkSize);
        QString tmpPath = t.destPath + ".qkdownloading";
        QFileInfo tmpInfo(tmpPath);
        bool canResumeTmp = !t.doneChunks.isEmpty() && tmpInfo.exists() && tmpInfo.size() > 0;
        if (!canResumeTmp && !t.doneChunks.isEmpty()) {
            mgr.updateTask(id, [](TransferTask &tt) { tt.doneChunks.clear(); });
            t.doneChunks.clear();
        }
        qint64 already = 0;
        if (canResumeTmp) {
            for (int idx : t.doneChunks) {
                if (idx < 0 || idx >= chunks) continue;
                qint64 off = (qint64)idx * chunkSize;
                already += qMin(chunkSize, t.size - off);
            }
        }
        mgr.setDone(id, already);
        mgr.setPhase(id, t.downloadUrl.isEmpty() ? "获取下载链接"
                                                 : (canResumeTmp && already > 0 ? "继续下载" : "下载中"));
        QString url = t.downloadUrl;
        if (url.isEmpty()) {
            if (!api.downloadUrl(t.remoteFid, url, err)) { fail(err); return; }
            mgr.updateTask(id, [&](TransferTask &tt) { tt.downloadUrl = url; });
        }
        QDir().mkpath(QFileInfo(t.destPath).absolutePath());
        int fd = -1;
        if (canResumeTmp) {
            fd = ::open(tmpPath.toLocal8Bit().constData(), O_CREAT | O_RDWR, 0644);
        } else {
            QFile::remove(tmpPath);
            fd = ::open(tmpPath.toLocal8Bit().constData(), O_CREAT | O_RDWR | O_TRUNC, 0644);
        }
        if (fd < 0) {
            fail("无法创建临时文件：" + QString::fromLocal8Bit(strerror(errno)));
            return;
        }
        if (::ftruncate(fd, (off_t)t.size) != 0) { /* 允许非预分配 */ }
        int conns = qBound(1, cfg.downloadConnections, chunks);
        if (t.size <= 16LL * 1024 * 1024) conns = 1;
        mgr.setPhase(id, canResumeTmp && already > 0 ? "继续下载" : "下载中");
        QSharedPointer<DownloadShared> sh = QSharedPointer<DownloadShared>::create();
        QThreadPool pool;
        pool.setMaxThreadCount(conns);
        for (int i = 0; i < conns; ++i) {
            DownloadRangeJob *rj = new DownloadRangeJob();
            rj->taskId = id;
            rj->url = url;
            rj->totalSize = t.size;
            rj->fd = fd;
            rj->chunkSize = chunkSize;
            rj->chunks = chunks;
            rj->shared = sh;
            rj->cancel = flag;
            pool.start(rj);
        }
        pool.waitForDone();
        ::close(fd);
        if (flag->load()) {
            if (mgr.consumeStalledAbort(id)) {
                mgr.failOrAutoRetry(id, "传输超时，已自动重试");
                return;
            }
            if (pausedNow()) {
                mgr.setPaused(id);
                return;
            }
            QFile::remove(tmpPath);
            mgr.updateTask(id, [](TransferTask &tt) { tt.doneChunks.clear(); });
            mgr.setCanceled(id);
            return;
        }
        if (sh->failed.load()) {
            QString e;
            { std::lock_guard<std::mutex> lk(sh->errMu); e = sh->error; }
            // 保留 .qkdownloading 与已完成分块，自动重试时从断点继续。
            mgr.failOrAutoRetry(id, e.isEmpty() ? "下载失败" : e);
            return;
        }
        QFile::remove(t.destPath);
        if (::rename(tmpPath.toLocal8Bit().constData(), t.destPath.toLocal8Bit().constData()) != 0) {
            QFile::remove(tmpPath);
            mgr.setFailed(id, "保存下载文件失败");
            return;
        }
        mgr.updateTask(id, [](TransferTask &tt) { tt.doneChunks.clear(); });
        mgr.setDone(id, t.size);
        mgr.setDoneState(id, "已完成");
    }
};

TransferManager &TransferManager::instance() {
    static TransferManager *mgr = new TransferManager();
    return *mgr;
}

TransferManager::TransferManager() {
    m_uploadPool.setMaxThreadCount(4);
    m_largeUploadPool.setMaxThreadCount(2);
    m_hugeUploadPool.setMaxThreadCount(1);
    m_downloadPool.setMaxThreadCount(4);
    m_prepPool.setMaxThreadCount(1);
    connect(this, &TransferManager::tasksChanged, this, [this]() { saveTasksState(); },
            Qt::DirectConnection);
    m_watchdogTimer = new QTimer(this);
    m_watchdogTimer->setInterval(5000);
    connect(m_watchdogTimer, &QTimer::timeout, this, &TransferManager::checkStalledTasks);
    m_watchdogTimer->start();
}

static QMutex g_tasksStateSaveMutex;

void TransferManager::saveTasksState() {
    QMutexLocker slk(&g_tasksStateSaveMutex);
    QVector<TransferTask> tasks = snapshot();
    QJsonArray arr;
    for (const TransferTask &t : tasks) {
        if (t.state != TransferTask::Waiting && t.state != TransferTask::Running &&
            t.state != TransferTask::Paused)
            continue;
        QJsonObject o;
        o["id"] = t.id;
        o["kind"] = t.kind;
        o["name"] = t.name;
        o["size"] = (double)t.size;
        o["done"] = (double)t.done;
        o["sourcePath"] = t.sourcePath;
        o["remoteParentFid"] = t.remoteParentFid;
        o["remoteName"] = t.remoteName;
        o["md5"] = t.md5;
        o["sha1"] = t.sha1;
        o["cachePath"] = t.cachePath;
        o["mime"] = t.mime;
        o["remoteFid"] = t.remoteFid;
        o["destPath"] = t.destPath;
        QJsonArray chunks;
        for (int idx : t.doneChunks) chunks.append(idx);
        o["doneChunks"] = chunks;
        arr.append(o);
    }
    QJsonObject root;
    root["version"] = 1;
    root["tasks"] = arr;
    QDir().mkpath(AppConfig::configDir());
    QSaveFile f(AppConfig::configDir() + "/tasks_state.json");
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

int TransferManager::restoreTasksState() {
    AppConfig cfg = AppConfig::instance();
    QVector<TransferTask> restored;
    QSet<QString> seenKeys;
    auto taskKey = [](const TransferTask &t) {
        if (t.kind == TransferTask::Upload) return t.sourcePath + "|" + t.remoteParentFid + "|" + t.remoteName;
        return QString("dl|") + t.destPath;
    };
    const QString stateFile = AppConfig::configDir() + "/tasks_state.json";
    QFile sf(stateFile);
    if (sf.open(QIODevice::ReadOnly)) {
        QJsonDocument doc = QJsonDocument::fromJson(sf.readAll());
        for (const QJsonValue &v : doc.object().value("tasks").toArray()) {
            QJsonObject o = v.toObject();
            TransferTask t;
            t.kind = o.value("kind").toInt(TransferTask::Upload);
            t.id = o.value("id").toInt(0);
            t.name = o.value("name").toString();
            t.size = (qint64)o.value("size").toDouble();
            t.done = (qint64)o.value("done").toDouble();
            t.sourcePath = o.value("sourcePath").toString();
            t.remoteParentFid = o.value("remoteParentFid").toString();
            t.remoteName = o.value("remoteName").toString();
            t.md5 = o.value("md5").toString();
            t.sha1 = o.value("sha1").toString();
            t.cachePath = o.value("cachePath").toString();
            t.mime = o.value("mime").toString();
            t.remoteFid = o.value("remoteFid").toString();
            t.destPath = o.value("destPath").toString();
            t.downloadUrl.clear();
            for (const QJsonValue &cv : o.value("doneChunks").toArray()) {
                int idx = cv.toInt(-1);
                if (idx >= 0) t.doneChunks.insert(idx);
            }
            t.state = TransferTask::Paused;
            t.phase = "已暂停";
            if (t.kind == TransferTask::Upload) {
                QFileInfo srcInfo(t.sourcePath);
                if (!srcInfo.exists() || !srcInfo.isFile() || srcInfo.size() != t.size) continue;
                if (!cfg.useCache) {
                    t.cachePath.clear();
                    const QString srcAbs = srcInfo.absoluteFilePath();
                    const qint64 mtime = srcInfo.lastModified().toMSecsSinceEpoch();
                    UploadSession s;
                    const QString dsPath = directSessionPath(srcAbs, t.remoteParentFid, t.remoteName);
                    if (!t.md5.isEmpty() && !t.sha1.isEmpty() && loadUploadSession(dsPath, s)
                        && s.sourcePath == srcAbs && s.size == t.size
                        && (s.sourceMtimeMs == 0 || s.sourceMtimeMs == mtime)
                        && s.remoteParentFid == t.remoteParentFid && s.remoteName == t.remoteName
                        && s.md5 == t.md5 && s.sha1 == t.sha1) {
                        if (s.hasPre && s.pre.partSize > 0)
                            t.done = qMin<qint64>(t.size, (qint64)s.etags.size() * s.pre.partSize);
                        else
                            t.done = 0;
                        if (!s.mime.isEmpty()) t.mime = s.mime;
                    } else {
                        t.md5.clear();
                        t.sha1.clear();
                        t.done = 0;
                    }
                } else if (!t.cachePath.isEmpty()) {
                    QFileInfo cacheInfo(t.cachePath);
                    if (!cacheInfo.exists() || !cacheInfo.isFile() || cacheInfo.size() <= 0 ||
                        cacheInfo.size() > t.size) {
                        t.cachePath.clear();
                        t.md5.clear();
                        t.sha1.clear();
                        t.done = 0;
                    } else if (cacheInfo.size() < t.size) {
                        t.md5.clear();
                        t.sha1.clear();
                        t.done = cacheInfo.size();
                    } else {
                        UploadSession s;
                        if (!t.md5.isEmpty() && !t.sha1.isEmpty() &&
                            loadUploadSession(uploadSessionPath(t.cachePath), s)) {
                            if (s.hasPre && s.pre.partSize > 0)
                                t.done = qMin<qint64>(t.size, (qint64)s.etags.size() * s.pre.partSize);
                            else
                                t.done = qBound<qint64>(0, t.done, t.size);
                        } else {
                            t.md5.clear();
                            t.sha1.clear();
                            t.done = cacheInfo.size();
                        }
                    }
                } else {
                    t.md5.clear();
                    t.sha1.clear();
                    t.done = 0;
                }
                if (t.name.isEmpty()) t.name = t.remoteName;
            } else {
                if (t.remoteFid.isEmpty() || t.destPath.isEmpty()) continue;
                QString tmpPath = t.destPath + ".qkdownloading";
                QFileInfo tmpInfo(tmpPath);
                if (tmpInfo.exists() && tmpInfo.isFile() && tmpInfo.size() > 0) {
                    const qint64 chunkSize = 8LL * 1024 * 1024;
                    qint64 done = 0;
                    for (int idx : t.doneChunks) {
                        qint64 off = (qint64)idx * chunkSize;
                        if (off < t.size) done += qMin(chunkSize, t.size - off);
                    }
                    t.done = done;
                } else {
                    t.doneChunks.clear();
                    t.done = 0;
                    if (QFileInfo::exists(t.destPath)) continue;
                }
                if (t.name.isEmpty()) t.name = QFileInfo(t.destPath).fileName();
            }
            QString key = taskKey(t);
            if (seenKeys.contains(key)) continue;
            seenKeys.insert(key);
            restored.append(t);
        }
    }
    // 同时接管上次进程遗留的、仍然有效的上传会话（例如异常退出后）
    QDir cd(cfg.cacheDir);
    if (cfg.useCache && cd.exists()) {
        const auto sessionFiles = cd.entryInfoList(QStringList() << "*.part.session.json", QDir::Files);
        for (const QFileInfo &fi : sessionFiles) {
            UploadSession s;
            if (!loadUploadSession(fi.absoluteFilePath(), s)) continue;
            if (s.sourcePath.isEmpty() || s.remoteName.isEmpty() || s.size <= 0) continue;
            QFileInfo srcInfo(s.sourcePath);
            if (!srcInfo.exists() || !srcInfo.isFile() || srcInfo.size() != s.size) continue;
            if (s.sourceSize != s.size) continue;
            if (s.sourceMtimeMs > 0 && srcInfo.lastModified().toMSecsSinceEpoch() != s.sourceMtimeMs) continue;
            QFileInfo cacheInfo(s.cachePath);
            if (!cacheInfo.exists() || !cacheInfo.isFile() || cacheInfo.size() != s.size) continue;
            if (s.md5.isEmpty() || s.sha1.isEmpty()) continue;
            TransferTask t;
            t.kind = TransferTask::Upload;
            t.name = s.remoteName;
            t.sourcePath = s.sourcePath;
            t.remoteParentFid = s.remoteParentFid;
            t.remoteName = s.remoteName;
            t.size = s.size;
            t.md5 = s.md5;
            t.sha1 = s.sha1;
            t.mime = s.mime;
            t.cachePath = s.cachePath;
            if (s.hasPre && s.pre.partSize > 0)
                t.done = qMin<qint64>(t.size, (qint64)s.etags.size() * s.pre.partSize);
            t.state = TransferTask::Paused;
            t.phase = "已暂停";
            QString key = taskKey(t);
            if (seenKeys.contains(key)) continue;
            seenKeys.insert(key);
            restored.append(t);
        }
    }
    if (!cfg.useCache) {
        QDir dsDir(directSessionDir());
        if (dsDir.exists()) {
            const auto sessionFiles = dsDir.entryInfoList(QStringList() << "*.json", QDir::Files);
            for (const QFileInfo &fi : sessionFiles) {
                UploadSession s;
                if (!loadUploadSession(fi.absoluteFilePath(), s)) continue;
                if (s.sourcePath.isEmpty() || s.remoteName.isEmpty() || s.size <= 0) continue;
                QFileInfo srcInfo(s.sourcePath);
                if (!srcInfo.exists() || !srcInfo.isFile() || srcInfo.size() != s.size) continue;
                if (s.sourceSize != s.size) continue;
                if (s.sourceMtimeMs > 0 && srcInfo.lastModified().toMSecsSinceEpoch() != s.sourceMtimeMs) continue;
                if (s.md5.isEmpty() || s.sha1.isEmpty()) continue;
                TransferTask t;
                t.kind = TransferTask::Upload;
                t.name = s.remoteName;
                t.sourcePath = s.sourcePath;
                t.remoteParentFid = s.remoteParentFid;
                t.remoteName = s.remoteName;
                t.size = s.size;
                t.md5 = s.md5;
                t.sha1 = s.sha1;
                t.mime = s.mime;
                if (s.hasPre && s.pre.partSize > 0)
                    t.done = qMin<qint64>(t.size, (qint64)s.etags.size() * s.pre.partSize);
                t.state = TransferTask::Paused;
                t.phase = "已暂停";
                QString key = taskKey(t);
                if (seenKeys.contains(key)) continue;
                seenKeys.insert(key);
                restored.append(t);
            }
        }
    }
    if (restored.isEmpty()) return 0;
    QMutexLocker lk(&m_mutex);
    for (TransferTask &t : restored) {
        int id = (t.id > 0 && !m_tasks.contains(t.id)) ? t.id : m_nextId++;
        if (id >= m_nextId) m_nextId = id + 1;
        t.id = id;
        m_tasks.insert(id, t);
        m_paused.insert(id);
        m_cancel.insert(id, QSharedPointer<std::atomic<bool>>::create(false));
    }
    return restored.size();
}

void TransferManager::waitForRunningStop(int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        bool running = false;
        {
            QMutexLocker lk(&m_mutex);
            for (auto it = m_tasks.begin(); it != m_tasks.end(); ++it) {
                if (it->state == TransferTask::Running) { running = true; break; }
            }
        }
        if (!running) break;
        QThread::msleep(50);
    }
}

void TransferManager::cleanCacheDir() {
    QDir d(AppConfig::instance().cacheDir);
    if (!d.exists()) return;
    QSet<QString> keepParts;
    for (const TransferTask &t : snapshot()) {
        if (t.kind == TransferTask::Upload && !t.cachePath.isEmpty() &&
            (t.state == TransferTask::Paused || t.state == TransferTask::Waiting ||
             t.state == TransferTask::Running)) {
            keepParts.insert(QFileInfo(t.cachePath).absoluteFilePath());
        }
    }
    const auto entries = d.entryInfoList(QStringList() << "upload_*.part", QDir::Files);
    qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (const QFileInfo &fi : entries) {
        QString part = fi.absoluteFilePath();
        bool keep = keepParts.contains(part);
        UploadSession s;
        bool resumable = loadUploadSession(uploadSessionPath(part), s)
                         && s.cachePath == part && s.size == fi.size()
                         && !s.md5.isEmpty() && !s.sha1.isEmpty();
        bool old = now - fi.lastModified().toMSecsSinceEpoch() > 6LL * 3600 * 1000;
        // 保留暂停任务的断点缓存；其余没有有效会话的残留缓存直接清理
        if (!keep && (!resumable || old)) {
            QFile::remove(uploadSessionPath(part));
            QFile::remove(part);
        }
    }
    const auto sessions = d.entryInfoList(QStringList() << "upload_*.part.session.json", QDir::Files);
    for (const QFileInfo &fi : sessions) {
        QString sp = fi.absoluteFilePath();
        QString part = sp.left(sp.size() - QString(".session.json").size());
        bool keep = keepParts.contains(QFileInfo(part).absoluteFilePath());
        if (!QFileInfo::exists(part) || (!keep && now - fi.lastModified().toMSecsSinceEpoch() > 6LL * 3600 * 1000))
            QFile::remove(sp);
    }
}

int TransferManager::enqueueUploadFileExact(const QString &localPath, const QString &parentFid,
                                            const QString &remoteName, const QString &displayName) {
    QFileInfo fi(localPath);
    if (!fi.exists() || !fi.isFile()) return -1;
    const QString srcAbs = fi.absoluteFilePath();
    {
        QMutexLocker lk(&m_mutex);
        for (auto it = m_tasks.begin(); it != m_tasks.end(); ++it) {
            const TransferTask &ot = *it;
            if (ot.kind == TransferTask::Upload && ot.sourcePath == srcAbs &&
                ot.remoteParentFid == parentFid && ot.remoteName == remoteName &&
                (ot.state == TransferTask::Waiting || ot.state == TransferTask::Running ||
                 ot.state == TransferTask::Paused))
                return ot.id;
        }
    }
    TransferTask t;
    t.kind = TransferTask::Upload;
    t.name = displayName.isEmpty() ? remoteName : displayName;
    t.sourcePath = fi.absoluteFilePath();
    t.remoteParentFid = parentFid;
    t.remoteName = remoteName;
    t.size = fi.size();
    t.mime = QMimeDatabase().mimeTypeForFile(fi, QMimeDatabase::MatchExtension).name();
    if (t.mime.isEmpty()) t.mime = "application/octet-stream";
    t.phase = "等待中";
    int id;
    {
        QMutexLocker lk(&m_mutex);
        id = m_nextId++;
        t.id = id;
        m_tasks.insert(id, t);
        m_remoteTaken[parentFid].insert(remoteName);
        m_cancel.insert(id, QSharedPointer<std::atomic<bool>>::create(false));
    }
    emit tasksChanged();
    startJob(id, TransferTask::Upload);
    return id;
}

void TransferManager::ensureRemoteListingLoaded(const QString &parentFid) {
    {
        QMutexLocker lk(&m_mutex);
        if (m_loadedRemote.contains(parentFid)) return;
    }
    QVector<QuarkFile> lst;
    QString err;
    bool ok = QuarkApi::instance().listDir(parentFid, lst, err);
    QMutexLocker lk(&m_mutex);
    if (m_loadedRemote.contains(parentFid)) return;
    m_loadedRemote.insert(parentFid);
    if (!ok) return;
    QSet<QString> &taken = m_remoteTaken[parentFid];
    QHash<QString, QString> &dirs = m_remoteDirs[parentFid];
    for (const QuarkFile &f : lst) {
        taken.insert(f.name);
        if (f.dir) dirs.insert(f.name, f.fid);
    }
}

QString TransferManager::reserveRemoteFileName(const QString &parentFid, const QString &desiredName) {
    ensureRemoteListingLoaded(parentFid);
    QMutexLocker lk(&m_mutex);
    QSet<QString> &taken = m_remoteTaken[parentFid];
    if (!taken.contains(desiredName)) {
        taken.insert(desiredName);
        return desiredName;
    }
    int dot = desiredName.lastIndexOf('.');
    QString base = dot > 0 ? desiredName.left(dot) : desiredName;
    QString ext = dot > 0 ? desiredName.mid(dot) : QString();
    for (int n = 1; n < 10000; ++n) {
        QString cand = base + " (" + QString::number(n) + ")" + ext;
        if (!taken.contains(cand)) {
            taken.insert(cand);
            return cand;
        }
    }
    QString cand = desiredName + " (" + QString::number(QDateTime::currentMSecsSinceEpoch()) + ")";
    taken.insert(cand);
    return cand;
}

QString TransferManager::ensureRemoteDir(const QString &parentFid, const QString &desiredName, QString &err) {
    ensureRemoteListingLoaded(parentFid);
    QString chosen;
    {
        QMutexLocker lk(&m_mutex);
        QHash<QString, QString> &dirs = m_remoteDirs[parentFid];
        if (dirs.contains(desiredName)) return dirs.value(desiredName);
        QSet<QString> &taken = m_remoteTaken[parentFid];
        if (!taken.contains(desiredName)) {
            chosen = desiredName;
        } else {
            for (int n = 1; n < 10000; ++n) {
                QString cand = desiredName + " (" + QString::number(n) + ")";
                if (!taken.contains(cand)) { chosen = cand; break; }
            }
            if (chosen.isEmpty()) chosen = desiredName + " (" + QString::number(QDateTime::currentMSecsSinceEpoch()) + ")";
        }
        taken.insert(chosen);
    }
    QString fid;
    if (!QuarkApi::instance().makeDir(parentFid, chosen, fid, err) || fid.isEmpty()) {
        QMutexLocker lk(&m_mutex);
        m_remoteTaken[parentFid].remove(chosen);
        if (err.isEmpty()) err = "创建文件夹失败";
        return QString();
    }
    QMutexLocker lk(&m_mutex);
    m_remoteDirs[parentFid].insert(desiredName, fid);
    m_remoteDirs[parentFid].insert(chosen, fid);
    m_remoteTaken[parentFid].insert(chosen);
    return fid;
}

void TransferManager::invalidateRemoteListing(const QString &parentFid) {
    QMutexLocker lk(&m_mutex);
    m_loadedRemote.remove(parentFid);
}

int TransferManager::enqueueUploadFile(const QString &localPath, const QString &parentFid,
                                       const QString &displayName) {
    QFileInfo fi(localPath);
    if (!fi.exists() || !fi.isFile()) {
        emit statusMessage("文件不存在：" + localPath);
        return -1;
    }
    const QString srcAbs = fi.absoluteFilePath();
    {
        QMutexLocker lk(&m_mutex);
        for (auto it = m_tasks.begin(); it != m_tasks.end(); ++it) {
            const TransferTask &ot = *it;
            if (ot.kind == TransferTask::Upload && ot.sourcePath == srcAbs &&
                ot.remoteParentFid == parentFid &&
                (ot.state == TransferTask::Waiting || ot.state == TransferTask::Running ||
                 ot.state == TransferTask::Paused))
                return ot.id;
        }
    }
    // 远端目录列表和重名检查放到工作线程，避免网络慢时卡住界面。
    PrepareSingleUploadJob *pj = new PrepareSingleUploadJob();
    pj->localPath = srcAbs;
    pj->parentFid = parentFid;
    pj->displayName = displayName;
    emit statusMessage("正在准备上传：" + fi.fileName());
    m_prepPool.start(pj);
    return 0;
}

void TransferManager::startJob(int id, int kind) {
    AppConfig cfg = AppConfig::instance();
    if (kind == TransferTask::Upload) {
        TransferTask t = taskCopy(id);
        if (t.size > 2LL * 1024 * 1024 * 1024) {
            m_hugeUploadPool.start(new UploadJob(id));
        } else if (t.size > 64LL * 1024 * 1024) {
            m_largeUploadPool.start(new UploadJob(id));
        } else {
            m_uploadPool.setMaxThreadCount(qBound(1, cfg.parallelFiles, 32));
            m_uploadPool.start(new UploadJob(id));
        }
    } else {
        m_downloadPool.setMaxThreadCount(qBound(1, cfg.parallelFiles, 16));
        m_downloadPool.start(new DownloadJob(id));
    }
}

void TransferManager::enqueueUploadPaths(const QStringList &paths, const QString &parentFid) {
    for (const QString &p : paths) {
        QFileInfo fi(p);
        if (!fi.exists()) continue;
        if (fi.isDir()) {
            PrepareUploadJob *pj = new PrepareUploadJob();
            pj->localDir = fi.absoluteFilePath();
            pj->parentFid = parentFid;
            emit statusMessage("正在准备上传文件夹：" + fi.fileName());
            m_prepPool.start(pj);
        } else {
            enqueueUploadFile(fi.absoluteFilePath(), parentFid, QString());
        }
    }
}

void TransferManager::enqueuePreparedUploadFiles(const QVector<PreparedUpload> &files) {
    QVector<int> ids;
    {
        QMutexLocker lk(&m_mutex);
        for (const PreparedUpload &p : files) {
            QFileInfo fi(p.localPath);
            if (!fi.exists()) continue;
            TransferTask t;
            t.kind = TransferTask::Upload;
            t.name = p.displayName;
            t.sourcePath = fi.absoluteFilePath();
            t.remoteParentFid = p.remoteParentFid;
            t.remoteName = p.remoteName;
            t.size = fi.size();
            t.mime = QMimeDatabase().mimeTypeForFile(fi, QMimeDatabase::MatchExtension).name();
            if (t.mime.isEmpty()) t.mime = "application/octet-stream";
            t.phase = "等待中";
            t.id = m_nextId++;
            ids.append(t.id);
            m_tasks.insert(t.id, t);
            m_cancel.insert(t.id, QSharedPointer<std::atomic<bool>>::create(false));
        }
    }
    if (!ids.isEmpty()) {
        emit tasksChanged();
        for (int id : ids) startJob(id, TransferTask::Upload);
    }
}

QString TransferManager::reserveLocalPath(const QString &dir, const QString &relName) {
    QString base = dir;
    QString rel = relName;
    int slash = rel.lastIndexOf('/');
    if (slash >= 0) {
        base = dir + "/" + rel.left(slash);
        rel = rel.mid(slash + 1);
    }
    QDir().mkpath(base);
    auto exists = [&](const QString &p) {
        return QFileInfo::exists(p) || m_localReserved.contains(p);
    };
    QString cand = base + "/" + rel;
    if (exists(cand)) {
        int dot = rel.lastIndexOf('.');
        QString stem = dot > 0 ? rel.left(dot) : rel;
        QString ext = dot > 0 ? rel.mid(dot) : QString();
        for (int n = 1; n < 10000; ++n) {
            QString next = base + "/" + stem + " (" + QString::number(n) + ")" + ext;
            if (!exists(next)) { cand = next; break; }
        }
    }
    m_localReserved.insert(cand);
    return cand;
}

void TransferManager::enqueueDownloadSelection(const QVector<QuarkFile> &items, const QString &targetDir) {
    QDir().mkpath(targetDir);
    QVector<PreparedDownload> direct;
    QVector<QuarkFile> dirs;
    for (const QuarkFile &f : items) {
        if (f.dir) dirs.append(f);
        else {
            PreparedDownload p;
            p.fid = f.fid; p.name = f.name; p.size = f.size; p.displayName = f.name;
            direct.append(p);
        }
    }
    if (!direct.isEmpty()) enqueuePreparedDownloadFiles(direct, targetDir);
    if (!dirs.isEmpty()) {
        PrepareDownloadJob *pj = new PrepareDownloadJob();
        pj->dirs = dirs;
        pj->targetDir = targetDir;
        emit statusMessage("正在读取远程文件夹...");
        m_prepPool.start(pj);
    }
}

void TransferManager::enqueuePreparedDownloadFiles(const QVector<PreparedDownload> &files, const QString &targetDir) {
    QVector<int> ids;
    {
        QMutexLocker lk(&m_mutex);
        for (const PreparedDownload &p : files) {
            TransferTask t;
            t.kind = TransferTask::Download;
            t.name = p.displayName;
            t.remoteFid = p.fid;
            t.size = p.size;
            t.destPath = reserveLocalPath(targetDir, p.displayName);
            t.phase = "等待中";
            t.id = m_nextId++;
            ids.append(t.id);
            m_tasks.insert(t.id, t);
            m_cancel.insert(t.id, QSharedPointer<std::atomic<bool>>::create(false));
        }
    }
    if (!ids.isEmpty()) {
        emit tasksChanged();
        for (int id : ids) startJob(id, TransferTask::Download);
    }
}

void TransferManager::cancelTask(int id) {
    QString cacheToRemove, tmpToRemove, directSessionToRemove;
    {
        QMutexLocker lk(&m_mutex);
        auto it = m_tasks.find(id);
        if (it == m_tasks.end()) return;
        if (m_cancel.contains(id)) m_cancel[id]->store(true);
        TransferTask &t = *it;
        if (t.state == TransferTask::Waiting) {
            t.state = TransferTask::Canceled;
            t.phase = "已取消";
        } else if (t.state == TransferTask::Running) {
            m_paused.remove(id);
            t.phase = "正在取消...";
        } else if (t.state == TransferTask::Paused) {
            m_paused.remove(id);
            t.state = TransferTask::Canceled;
            t.phase = "已取消";
            if (t.kind == TransferTask::Upload) {
                cacheToRemove = t.cachePath;
                if (cacheToRemove.isEmpty() && !t.sourcePath.isEmpty())
                    directSessionToRemove = directSessionPath(QFileInfo(t.sourcePath).absoluteFilePath(),
                                                              t.remoteParentFid, t.remoteName);
            } else tmpToRemove = t.destPath + ".qkdownloading";
            t.doneChunks.clear();
            t.cachePath.clear();
        } else {
            return;
        }
    }
    if (!cacheToRemove.isEmpty()) {
        QFile::remove(uploadSessionPath(cacheToRemove));
        QFile::remove(cacheToRemove);
    }
    if (!directSessionToRemove.isEmpty()) QFile::remove(directSessionToRemove);
    if (!tmpToRemove.isEmpty()) QFile::remove(tmpToRemove);
    emit tasksChanged();
}

void TransferManager::pauseTask(int id) {
    {
        QMutexLocker lk(&m_mutex);
        auto it = m_tasks.find(id);
        if (it == m_tasks.end()) return;
        if (it->state != TransferTask::Waiting && it->state != TransferTask::Running) return;
        m_paused.insert(id);
        if (it->state == TransferTask::Waiting) {
            it->state = TransferTask::Paused;
            it->phase = "已暂停";
        } else {
            it->phase = "正在暂停...";
            if (m_cancel.contains(id)) m_cancel[id]->store(true);
        }
    }
    emit tasksChanged();
}

void TransferManager::resumeTask(int id) {
    int kind = -1;
    {
        QMutexLocker lk(&m_mutex);
        auto it = m_tasks.find(id);
        if (it == m_tasks.end()) return;
        if (it->state != TransferTask::Paused) return;
        m_paused.remove(id);
        it->state = TransferTask::Waiting;
        it->phase = "等待中";
        it->error.clear();
        it->autoRetryCount = 0;
        it->lastActivityMs = QDateTime::currentMSecsSinceEpoch();
        kind = it->kind;
        m_cancel[id] = QSharedPointer<std::atomic<bool>>::create(false);
        m_stalledAbort.remove(id);
    }
    emit tasksChanged();
    startJob(id, kind);
}

void TransferManager::retryTask(int id) {
    int kind = -1;
    {
        QMutexLocker lk(&m_mutex);
        if (!m_tasks.contains(id)) return;
        TransferTask &t = m_tasks[id];
        if (t.state != TransferTask::Failed && t.state != TransferTask::Canceled) return;
        t.state = TransferTask::Waiting;
        t.error.clear();
        t.phase = "等待中";
        t.done = 0;
        t.autoRetryCount = 0;
        t.lastActivityMs = QDateTime::currentMSecsSinceEpoch();
        if (t.kind == TransferTask::Download) {
            t.downloadUrl.clear();
            t.doneChunks.clear();
        }
        kind = t.kind;
        m_cancel[id] = QSharedPointer<std::atomic<bool>>::create(false);
        m_stalledAbort.remove(id);
    }
    emit tasksChanged();
    startJob(id, kind);
}

void TransferManager::removeTask(int id) {
    QString cachePath, tmpPath, directSession;
    {
        QMutexLocker lk(&m_mutex);
        if (!m_tasks.contains(id)) return;
        if (m_cancel.contains(id)) m_cancel[id]->store(true);
        cachePath = m_tasks[id].cachePath;
        if (m_tasks[id].kind == TransferTask::Upload && cachePath.isEmpty() &&
            !m_tasks[id].sourcePath.isEmpty())
            directSession = directSessionPath(QFileInfo(m_tasks[id].sourcePath).absoluteFilePath(),
                                              m_tasks[id].remoteParentFid, m_tasks[id].remoteName);
        if (m_tasks[id].kind == TransferTask::Download && !m_tasks[id].destPath.isEmpty())
            tmpPath = m_tasks[id].destPath + ".qkdownloading";
        m_paused.remove(id);
        m_tasks.remove(id);
        m_cancel.remove(id);
    }
    if (!cachePath.isEmpty()) {
        QFile::remove(uploadSessionPath(cachePath));
        QFile::remove(cachePath);
    }
    if (!directSession.isEmpty()) QFile::remove(directSession);
    if (!tmpPath.isEmpty()) QFile::remove(tmpPath);
    emit tasksChanged();
}

void TransferManager::removeFinished() {
    QStringList caches, directSessions;
    {
        QMutexLocker lk(&m_mutex);
        QList<int> removeIds;
        for (auto it = m_tasks.begin(); it != m_tasks.end(); ++it) {
            if (it->state == TransferTask::Done || it->state == TransferTask::Canceled) {
                removeIds << it.key();
                if (!it->cachePath.isEmpty()) caches << it->cachePath;
                else if (it->kind == TransferTask::Upload && !it->sourcePath.isEmpty())
                    directSessions << directSessionPath(QFileInfo(it->sourcePath).absoluteFilePath(),
                                                        it->remoteParentFid, it->remoteName);
            }
        }
        for (int id : removeIds) {
            m_tasks.remove(id);
            m_cancel.remove(id);
        }
    }
    for (const QString &c : caches) {
        QFile::remove(uploadSessionPath(c));
        QFile::remove(c);
    }
    for (const QString &ds : directSessions) QFile::remove(ds);
    emit tasksChanged();
}

QVector<TransferTask> TransferManager::snapshot() {
    QMutexLocker lk(&m_mutex);
    return m_tasks.values().toVector();
}

int TransferManager::activeCount() {
    QMutexLocker lk(&m_mutex);
    int n = 0;
    for (const TransferTask &t : m_tasks) {
        if (t.state == TransferTask::Waiting || t.state == TransferTask::Running) ++n;
    }
    return n;
}

QSharedPointer<std::atomic<bool>> TransferManager::cancelFlag(int id) {
    QMutexLocker lk(&m_mutex);
    return m_cancel.value(id);
}

bool TransferManager::isTaskRunningOrWaiting(int id) {
    QMutexLocker lk(&m_mutex);
    if (!m_tasks.contains(id)) return false;
    return m_tasks[id].state == TransferTask::Waiting || m_tasks[id].state == TransferTask::Running;
}

bool TransferManager::isPaused(int id) {
    QMutexLocker lk(&m_mutex);
    return m_paused.contains(id);
}

void TransferManager::setPaused(int id) {
    {
        QMutexLocker lk(&m_mutex);
        auto it = m_tasks.find(id);
        if (it == m_tasks.end()) return;
        if (it->state == TransferTask::Canceled || it->state == TransferTask::Done) return;
        m_paused.insert(id);
        it->state = TransferTask::Paused;
        it->phase = "已暂停";
        it->lastActivityMs = QDateTime::currentMSecsSinceEpoch();
    }
    emit tasksChanged();
}

bool TransferManager::isChunkDone(int id, int idx) {
    QMutexLocker lk(&m_mutex);
    auto it = m_tasks.find(id);
    if (it == m_tasks.end()) return true;
    return it->doneChunks.contains(idx);
}

void TransferManager::markChunkDone(int id, int idx) {
    QMutexLocker lk(&m_mutex);
    auto it = m_tasks.find(id);
    if (it == m_tasks.end()) return;
    it->doneChunks.insert(idx);
    it->lastActivityMs = QDateTime::currentMSecsSinceEpoch();
}

void TransferManager::updateTask(int id, const std::function<void(TransferTask &)> &fn) {
    QMutexLocker lk(&m_mutex);
    auto it = m_tasks.find(id);
    if (it == m_tasks.end()) return;
    fn(*it);
    it->lastActivityMs = QDateTime::currentMSecsSinceEpoch();
}

TransferTask TransferManager::taskCopy(int id) {
    QMutexLocker lk(&m_mutex);
    return m_tasks.value(id);
}

bool TransferManager::taskExists(int id) {
    QMutexLocker lk(&m_mutex);
    return m_tasks.contains(id);
}

void TransferManager::addProgress(int id, qint64 delta) {
    QMutexLocker lk(&m_mutex);
    auto it = m_tasks.find(id);
    if (it == m_tasks.end()) return;
    it->done = qMax<qint64>(0, it->done + delta);
    it->lastActivityMs = QDateTime::currentMSecsSinceEpoch();
}

void TransferManager::setDone(int id, qint64 done) {
    QMutexLocker lk(&m_mutex);
    auto it = m_tasks.find(id);
    if (it == m_tasks.end()) return;
    it->done = done;
    it->lastActivityMs = QDateTime::currentMSecsSinceEpoch();
}

void TransferManager::setPhase(int id, const QString &phase) {
    QMutexLocker lk(&m_mutex);
    auto it = m_tasks.find(id);
    if (it == m_tasks.end()) return;
    it->phase = phase;
    it->lastActivityMs = QDateTime::currentMSecsSinceEpoch();
}

void TransferManager::setRunning(int id) {
    {
        QMutexLocker lk(&m_mutex);
        auto it = m_tasks.find(id);
        if (it == m_tasks.end()) return;
        it->state = TransferTask::Running;
        if (it->phase.isEmpty() || it->phase == "等待中") it->phase = "准备中";
        it->lastActivityMs = QDateTime::currentMSecsSinceEpoch();
    }
    emit tasksChanged();
}

void TransferManager::setDoneState(int id, const QString &phase, const QString &error) {
    {
        QMutexLocker lk(&m_mutex);
        auto it = m_tasks.find(id);
        if (it == m_tasks.end()) return;
        it->state = TransferTask::Done;
        it->phase = phase;
        it->error = error;
        it->lastActivityMs = QDateTime::currentMSecsSinceEpoch();
    }
    emit tasksChanged();
}

void TransferManager::failOrAutoRetry(int id, const QString &error) {
    int kind = -1;
    int retryNo = 0;
    bool willRetry = false;
    {
        QMutexLocker lk(&m_mutex);
        auto it = m_tasks.find(id);
        if (it == m_tasks.end()) return;
        if (it->state == TransferTask::Canceled || it->state == TransferTask::Paused ||
            it->state == TransferTask::Done)
            return;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (it->autoRetryCount < 2) {
            ++it->autoRetryCount;
            retryNo = it->autoRetryCount;
            it->state = TransferTask::Waiting;
            it->phase = QString("失败重试 %1/2").arg(retryNo);
            it->error = error;
            it->lastActivityMs = now;
            if (it->kind == TransferTask::Download) it->downloadUrl.clear();
            kind = it->kind;
            m_cancel[id] = QSharedPointer<std::atomic<bool>>::create(false);
            m_stalledAbort.remove(id);
            willRetry = true;
        } else {
            it->state = TransferTask::Failed;
            it->phase = "失败";
            it->error = error;
            it->lastActivityMs = now;
            m_stalledAbort.remove(id);
        }
    }
    emit tasksChanged();
    if (willRetry) {
        QTimer::singleShot(1500 * retryNo, this, [this, id, kind]() {
            TransferTask t = taskCopy(id);
            if (t.id != 0 && t.state == TransferTask::Waiting) startJob(id, kind);
        });
    }
}

bool TransferManager::consumeStalledAbort(int id) {
    QMutexLocker lk(&m_mutex);
    return m_stalledAbort.remove(id) > 0;
}

void TransferManager::checkStalledTasks() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 kStallMs = 240000; // 4 分钟完全没有进度才视为传输线程卡死
    bool any = false;
    {
        QMutexLocker lk(&m_mutex);
        for (auto it = m_tasks.begin(); it != m_tasks.end(); ++it) {
            TransferTask &t = *it;
            if (t.state != TransferTask::Running) continue;
            if (m_paused.contains(t.id)) continue;
            if (t.lastActivityMs <= 0 || now - t.lastActivityMs <= kStallMs) continue;
            m_stalledAbort.insert(t.id);
            if (m_cancel.contains(t.id)) m_cancel[t.id]->store(true);
            t.phase = "传输无响应，正在中断重试";
            t.lastActivityMs = now;
            any = true;
        }
    }
    if (any) {
        emit tasksChanged();
        emit statusMessage("检测到传输长时间无响应，已自动中断并重试");
    }
}

void TransferManager::setFailed(int id, const QString &error) {
    {
        QMutexLocker lk(&m_mutex);
        auto it = m_tasks.find(id);
        if (it == m_tasks.end()) return;
        it->state = TransferTask::Failed;
        it->phase = "失败";
        it->error = error;
        it->lastActivityMs = QDateTime::currentMSecsSinceEpoch();
    }
    emit tasksChanged();
    emit statusMessage("传输失败：" + error);
}

void TransferManager::setCanceled(int id) {
    {
        QMutexLocker lk(&m_mutex);
        auto it = m_tasks.find(id);
        if (it == m_tasks.end()) return;
        it->state = TransferTask::Canceled;
        it->phase = "已取消";
        it->lastActivityMs = QDateTime::currentMSecsSinceEpoch();
    }
    emit tasksChanged();
}
