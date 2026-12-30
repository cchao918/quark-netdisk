#define FUSE_USE_VERSION 31
#include <fuse3/fuse.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <cstdarg>
#include <cstring>
#include <cstdio>
#include <cerrno>
#include <string>
#include <vector>
#include <map>
#include <list>
#include <unordered_map>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <algorithm>
#include <deque>
#include <set>
#include <thread>
#include <utility>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QDateTime>
#include <QMimeDatabase>
#include <QCryptographicHash>
#include <QThread>
#include "config.h"
#include "quarkapi.h"

namespace {

struct Node {
    uint64_t ino = 0;
    std::string fid;
    std::string parentFid;
    std::string name;
    bool isDir = false;
    qint64 size = 0;
    qint64 mtimeMs = 0;
    bool deleted = false;
};

struct DirCacheEntry {
    qint64 fetchedMs = 0;
    std::vector<QuarkFile> entries;
};

struct PendingFile {
    std::string path;
    std::string parentFid;
    std::string name;
    std::string existingFid;
    std::string fid;       // 本地暂存文件的 fid（local:xxx）或原远程 fid
    std::string cachePath;
    uint64_t ino = 0;
    qint64 size = 0;
    int writers = 0;
    std::mutex ioMu;
    QCryptographicHash hashMd5{QCryptographicHash::Md5};
    QCryptographicHash hashSha1{QCryptographicHash::Sha1};
    qint64 hashOffset = 0;
    bool hashValid = true;
};

void resetWriteHashLocked(PendingFile &pf) {
    pf.hashMd5.reset();
    pf.hashSha1.reset();
    pf.hashOffset = 0;
    pf.hashValid = true;
}

void invalidateWriteHashLocked(PendingFile &pf) {
    pf.hashMd5.reset();
    pf.hashSha1.reset();
    pf.hashOffset = 0;
    pf.hashValid = false;
}

void applyTruncateHashLocked(PendingFile &pf, qint64 newSize) {
    if (newSize == 0) resetWriteHashLocked(pf);
    else if (!(pf.hashValid && newSize >= pf.hashOffset)) invalidateWriteHashLocked(pf);
}

struct Handle {
    uint64_t id = 0;
    std::string path;
    int fd = -1;
    bool writable = false;
    bool dirty = false;
    std::string fid;
    qint64 size = 0;
    std::shared_ptr<PendingFile> pending;
};

struct UrlEntry { QString url; qint64 expireMs = 0; };

std::mutex g_mu;
std::unordered_map<uint64_t, Node> g_nodes;
std::unordered_map<std::string, uint64_t> g_fidToIno;
std::unordered_map<std::string, DirCacheEntry> g_dirCache;
std::unordered_map<std::string, std::shared_ptr<PendingFile>> g_pendingByPath;
std::unordered_map<uint64_t, std::shared_ptr<Handle>> g_handles;
uint64_t g_nextIno = 2;
uint64_t g_nextHandle = 1;
uint64_t g_localSeq = 1;
uint64_t g_cacheSeq = 1;
QString g_cacheDir;

std::mutex g_blockMu;
std::condition_variable g_blockCv;
std::unordered_map<std::string, std::map<qint64, QByteArray>> g_blocks;
std::list<std::pair<std::string, qint64>> g_lru;
std::set<std::pair<std::string, qint64>> g_inflight;
qint64 g_blockBytes = 0;
const qint64 kBlockSize = 1024LL * 1024;
const qint64 kMaxBlockBytes = 192LL * 1024 * 1024;
const int kPrefetchBlocks = 32;
const int kPrefetchThreads = 32;
const size_t kMaxPrefetchQueued = 128;

struct PrefetchTask {
    std::string fid;
    qint64 totalSize = 0;
    qint64 idx = 0;
};
std::mutex g_pfMu;
std::condition_variable g_pfCv;
std::deque<PrefetchTask> g_pfQueue;
std::set<std::pair<std::string, qint64>> g_pfQueued;

std::mutex g_urlMu;
std::unordered_map<std::string, UrlEntry> g_urlCache;

qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }
std::string qs(const QString &s) { return s.toStdString(); }
QString qstr(const std::string &s) { return QString::fromStdString(s); }
std::string joinRel(const std::string &a, const std::string &b) { return a.empty() ? b : a + "/" + b; }

void logMsg(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
}

void fillStatFor(const Node &n, struct stat *st) {
    memset(st, 0, sizeof(*st));
    st->st_ino = n.ino;
    st->st_uid = getuid();
    st->st_gid = getgid();
    if (n.isDir) {
        st->st_mode = S_IFDIR | 0755;
        st->st_nlink = 2;
        st->st_size = 4096;
    } else {
        st->st_mode = S_IFREG | 0644;
        st->st_nlink = 1;
        st->st_size = (off_t)n.size;
    }
    struct timespec ts;
    ts.tv_sec = (time_t)(n.mtimeMs / 1000);
    ts.tv_nsec = (long)((n.mtimeMs % 1000) * 1000000);
    st->st_atim = ts;
    st->st_mtim = ts;
    st->st_ctim = ts;
    st->st_blksize = 4096;
    st->st_blocks = (blksize_t)((n.size + 511) / 512);
}

uint64_t registerQuarkEntryLocked(const std::string &parentFid, const QuarkFile &f) {
    std::string fid = qs(f.fid);
    std::string name = qs(f.name);
    auto it = g_fidToIno.find(fid);
    if (it != g_fidToIno.end()) {
        Node &n = g_nodes[it->second];
        n.name = name;
        n.parentFid = parentFid;
        n.isDir = f.dir;
        n.size = f.size;
        if (f.updatedAt > 0) n.mtimeMs = f.updatedAt;
        return n.ino;
    }
    for (auto &kv : g_nodes) {
        Node &n = kv.second;
        if (n.fid.rfind("local:", 0) == 0 && n.parentFid == parentFid && n.name == name) {
            g_fidToIno.erase(n.fid);
            n.fid = fid;
            n.isDir = f.dir;
            n.size = f.size;
            if (f.updatedAt > 0) n.mtimeMs = f.updatedAt;
            g_fidToIno[fid] = n.ino;
            return n.ino;
        }
    }
    uint64_t ino = g_nextIno++;
    Node n;
    n.ino = ino;
    n.fid = fid;
    n.parentFid = parentFid;
    n.name = name;
    n.isDir = f.dir;
    n.size = f.size;
    n.mtimeMs = f.updatedAt > 0 ? f.updatedAt : nowMs();
    g_nodes[ino] = n;
    g_fidToIno[fid] = ino;
    return ino;
}

uint64_t registerSyntheticLocked(const std::string &parentFid, const std::string &name, qint64 size, std::string &fidOut) {
    std::string fid = "local:" + std::to_string(g_localSeq++);
    uint64_t ino = g_nextIno++;
    Node n;
    n.ino = ino;
    n.fid = fid;
    n.parentFid = parentFid;
    n.name = name;
    n.isDir = false;
    n.size = size;
    n.mtimeMs = nowMs();
    g_nodes[ino] = n;
    g_fidToIno[fid] = ino;
    auto dc = g_dirCache.find(parentFid);
    if (dc != g_dirCache.end()) {
        bool present = false;
        for (const QuarkFile &e : dc->second.entries) {
            if (qs(e.name) == name) { present = true; break; }
        }
        if (!present) {
            QuarkFile qf;
            qf.fid = qstr(fid);
            qf.name = qstr(name);
            qf.dir = false;
            qf.size = size;
            qf.updatedAt = nowMs();
            dc->second.entries.push_back(qf);
        }
    }
    fidOut = fid;
    return ino;
}

bool getNodeByFid(const std::string &fid, Node &out) {
    std::lock_guard<std::mutex> lk(g_mu);
    auto it = g_fidToIno.find(fid);
    if (it == g_fidToIno.end()) return false;
    auto ni = g_nodes.find(it->second);
    if (ni == g_nodes.end()) return false;
    out = ni->second;
    return true;
}

bool getDirListing(const std::string &fid, bool force, std::vector<QuarkFile> &out) {
    if (fid.rfind("local:", 0) == 0) return false;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        auto it = g_dirCache.find(fid);
        if (!force && it != g_dirCache.end() && nowMs() - it->second.fetchedMs < 0) {
            out = it->second.entries;
            return true;
        }
    }
    QVector<QuarkFile> lst;
    QString err;
    if (!QuarkApi::instance().listDir(qstr(fid), lst, err)) {
        logMsg("[quarkfs] listDir(%s) failed: %s", fid.c_str(), err.toUtf8().constData());
        return false;
    }
    std::vector<QuarkFile> entries(lst.begin(), lst.end());
    {
        std::lock_guard<std::mutex> lk(g_mu);
        for (const QuarkFile &f : entries) registerQuarkEntryLocked(fid, f);
        {
            std::set<std::string> freshNames;
            for (const QuarkFile &f : entries) freshNames.insert(qs(f.name));
            for (auto &kv : g_pendingByPath) {
                if (kv.second->parentFid == fid) freshNames.insert(kv.second->name);
            }
            for (auto it = g_nodes.begin(); it != g_nodes.end();) {
                const Node &n = it->second;
                if (n.parentFid == fid && n.ino != 1 && !freshNames.count(n.name)) {
                    g_fidToIno.erase(n.fid);
                    it = g_nodes.erase(it);
                } else {
                    ++it;
                }
            }
        }
        DirCacheEntry dc;
        dc.fetchedMs = nowMs();
        dc.entries = entries;
        // 保留尚未上传的本地新建文件条目
        for (auto &kv : g_pendingByPath) {
            const PendingFile &pf = *kv.second;
            if (pf.parentFid != fid) continue;
            bool present = false;
            for (auto &e : dc.entries) {
                if (qs(e.name) == pf.name) { present = true; break; }
            }
            if (!present) {
                QuarkFile qf;
                qf.fid = qstr(pf.fid);
                qf.name = qstr(pf.name);
                qf.dir = false;
                qf.size = pf.size;
                qf.updatedAt = nowMs();
                dc.entries.push_back(qf);
            }
        }
        g_dirCache[fid] = dc;
        out = dc.entries;
    }
    return true;
}

void invalidateDir(const std::string &fid) {
    std::lock_guard<std::mutex> lk(g_mu);
    g_dirCache.erase(fid);
}

void removeDirCacheEntryLocked(const std::string &parentFid, const std::string &name) {
    auto it = g_dirCache.find(parentFid);
    if (it == g_dirCache.end()) return;
    auto &v = it->second.entries;
    v.erase(std::remove_if(v.begin(), v.end(), [&](const QuarkFile &e) { return qs(e.name) == name; }), v.end());
}

int lookupChild(const std::string &parentFid, const std::string &name, Node &out) {
    {
        std::lock_guard<std::mutex> lk(g_mu);
        for (const auto &kv : g_nodes) {
            const Node &n = kv.second;
            if (n.parentFid == parentFid && n.name == name) {
                if (n.fid.rfind("local:", 0) == 0) {
                    bool active = false;
                    for (const auto &pk : g_pendingByPath) {
                        if (pk.second->ino == n.ino && pk.second->parentFid == parentFid &&
                            pk.second->name == name) { active = true; break; }
                    }
                    if (!active) continue;
                }
                out = n;
                return 0;
            }
        }
    }
    if (name == ".Trash" || name == ".Trash-1000" || name == ".hidden") return -ENOENT;
    for (int attempt = 0; attempt < 2; ++attempt) {
        std::vector<QuarkFile> entries;
        if (!getDirListing(parentFid, attempt > 0, entries)) return -EIO;
        for (const QuarkFile &e : entries) {
            if (qs(e.name) != name) continue;
            std::lock_guard<std::mutex> lk(g_mu);
            std::string efid = qs(e.fid);
            auto it = g_fidToIno.find(efid);
            if (it == g_fidToIno.end()) {
                registerQuarkEntryLocked(parentFid, e);
                it = g_fidToIno.find(efid);
                if (it == g_fidToIno.end()) continue;
            }
            out = g_nodes[it->second];
            return 0;
        }
    }
    {
        std::lock_guard<std::mutex> lk(g_mu);
        for (auto &kv : g_pendingByPath) {
            const PendingFile &pf = *kv.second;
            if (pf.parentFid == parentFid && pf.name == name) {
                auto nit = g_nodes.find(pf.ino);
                if (nit != g_nodes.end()) { out = nit->second; return 0; }
            }
        }
        for (auto &kv : g_nodes) {
            const Node &n = kv.second;
            if (n.fid.rfind("local:", 0) == 0 && n.parentFid == parentFid && n.name == name && !n.isDir) {
                out = n;
                return 0;
            }
        }
    }
    return -ENOENT;
}

int resolvePath(const std::string &path, Node &out) {
    if (path.empty() || path == "/") {
        std::lock_guard<std::mutex> lk(g_mu);
        auto it = g_nodes.find(1);
        if (it == g_nodes.end()) return -ENOENT;
        out = it->second;
        return 0;
    }
    std::string curFid = "0";
    size_t pos = 0;
    while (pos < path.size()) {
        while (pos < path.size() && path[pos] == '/') ++pos;
        if (pos >= path.size()) break;
        size_t next = path.find('/', pos);
        std::string comp = path.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
        pos = (next == std::string::npos) ? path.size() : next;
        if (comp == ".") continue;
        if (comp == "..") return -EINVAL;
        Node child;
        int rc = lookupChild(curFid, comp, child);
        if (rc != 0) return rc;
        curFid = child.fid;
        out = child;
    }
    return 0;
}

void splitParent(const std::string &path, std::string &parentPath, std::string &name) {
    size_t pos = path.find_last_of('/');
    if (pos == std::string::npos) {
        parentPath = "/";
        name = path;
    } else if (pos == 0) {
        parentPath = "/";
        name = path.substr(1);
    } else {
        parentPath = path.substr(0, pos);
        name = path.substr(pos + 1);
    }
}

bool getDownloadUrlCached(const std::string &fid, QString &outUrl, bool forceRefresh) {
    {
        std::lock_guard<std::mutex> lk(g_urlMu);
        auto it = g_urlCache.find(fid);
        if (!forceRefresh && it != g_urlCache.end() && it->second.expireMs > nowMs()) {
            outUrl = it->second.url;
            return true;
        }
    }
    QString url, err;
    if (!QuarkApi::instance().downloadUrl(qstr(fid), url, err)) return false;
    {
        std::lock_guard<std::mutex> lk(g_urlMu);
        UrlEntry ue;
        ue.url = url;
        ue.expireMs = nowMs() + 5 * 60 * 1000;
        g_urlCache[fid] = ue;
    }
    outUrl = url;
    return true;
}

void forgetUrl(const std::string &fid) {
    std::lock_guard<std::mutex> lk(g_urlMu);
    g_urlCache.erase(fid);
}

void lruRemove(const std::string &fid, qint64 idx) {
    for (auto it = g_lru.begin(); it != g_lru.end(); ++it) {
        if (it->first == fid && it->second == idx) { g_lru.erase(it); break; }
    }
}

bool readRemoteBlock(const std::string &fid, qint64 totalSize, qint64 blockIdx, QByteArray &out, int &errCode) {
    const std::pair<std::string, qint64> key{fid, blockIdx};
    {
        std::unique_lock<std::mutex> lk(g_blockMu);
        for (;;) {
            auto fit = g_blocks.find(fid);
            if (fit != g_blocks.end()) {
                auto bit = fit->second.find(blockIdx);
                if (bit != fit->second.end()) {
                    lruRemove(fid, blockIdx);
                    g_lru.push_front({fid, blockIdx});
                    out = bit->second;
                    return true;
                }
            }
            if (!g_inflight.count(key)) {
                g_inflight.insert(key);
                break;
            }
            g_blockCv.wait(lk);
        }
    }
    qint64 off = blockIdx * kBlockSize;
    qint64 len = std::min(kBlockSize, totalSize - off);
    if (off < 0 || len <= 0) {
        std::lock_guard<std::mutex> lk(g_blockMu);
        g_inflight.erase(key);
        g_blockCv.notify_all();
        errCode = -EINVAL;
        return false;
    }
    QByteArray data;
    QString err;
    bool ok = false;
    for (int attempt = 0; attempt < 2 && !ok; ++attempt) {
        QString url;
        if (!getDownloadUrlCached(fid, url, attempt > 0)) continue;
        ok = QuarkApi::instance().downloadRangeMem(url, off, len, data, err);
        if (!ok) {
            forgetUrl(fid);
            QThread::msleep(300);
        }
    }
    if (!ok)
        logMsg("[quarkfs] read block failed fid=%s off=%lld err=%s", fid.c_str(), (long long)off, err.toUtf8().constData());
    {
        std::lock_guard<std::mutex> lk(g_blockMu);
        g_inflight.erase(key);
        if (ok) {
            auto &m = g_blocks[fid];
            if (!m.count(blockIdx)) {
                m[blockIdx] = data;
                g_blockBytes += data.size();
                g_lru.push_front({fid, blockIdx});
                while (g_blockBytes > kMaxBlockBytes && !g_lru.empty()) {
                    auto back = g_lru.back();
                    g_lru.pop_back();
                    auto fit = g_blocks.find(back.first);
                    if (fit != g_blocks.end()) {
                        auto bit = fit->second.find(back.second);
                        if (bit != fit->second.end()) {
                            g_blockBytes -= bit->second.size();
                            fit->second.erase(bit);
                        }
                        if (fit->second.empty()) g_blocks.erase(fit);
                    }
                }
            }
        }
        g_blockCv.notify_all();
    }
    if (!ok) {
        errCode = -EIO;
        return false;
    }
    out = data;
    return true;
}

void prefetchWorker() {
    for (;;) {
        PrefetchTask t;
        {
            std::unique_lock<std::mutex> lk(g_pfMu);
            g_pfCv.wait(lk, [] { return !g_pfQueue.empty(); });
            t = std::move(g_pfQueue.front());
            g_pfQueue.pop_front();
        }
        QByteArray data;
        int ec = 0;
        readRemoteBlock(t.fid, t.totalSize, t.idx, data, ec);
        {
            std::lock_guard<std::mutex> lk(g_pfMu);
            g_pfQueued.erase({t.fid, t.idx});
        }
    }
}

void enqueuePrefetch(const std::string &fid, qint64 totalSize, qint64 startIdx, int count) {
    qint64 nBlocks = (totalSize + kBlockSize - 1) / kBlockSize;
    if (nBlocks <= 1 || startIdx >= nBlocks) return;
    std::lock_guard<std::mutex> lk(g_pfMu);
    if (!g_pfQueue.empty() && g_pfQueue.front().fid != fid) {
        g_pfQueue.clear();
        g_pfQueued.clear();
    }
    if (g_pfQueued.size() >= kMaxPrefetchQueued) return;
    bool added = false;
    for (qint64 i = 0; i < count; ++i) {
        qint64 idx = startIdx + i;
        if (idx >= nBlocks) break;
        auto key = std::make_pair(fid, idx);
        if (g_pfQueued.count(key)) continue;
        {
            std::lock_guard<std::mutex> bl(g_blockMu);
            auto fit = g_blocks.find(fid);
            if (fit != g_blocks.end() && fit->second.count(idx)) continue;
            if (g_inflight.count(key)) continue;
        }
        g_pfQueued.insert(key);
        PrefetchTask t;
        t.fid = fid;
        t.totalSize = totalSize;
        t.idx = idx;
        g_pfQueue.push_back(std::move(t));
        added = true;
    }
    if (added) g_pfCv.notify_all();
}

bool removePending(const std::string &path) {
    std::shared_ptr<PendingFile> pf;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        auto it = g_pendingByPath.find(path);
        if (it == g_pendingByPath.end()) return false;
        pf = it->second;
        g_pendingByPath.erase(it);
        if (pf->fid.rfind("local:", 0) == 0) {
            auto fit = g_fidToIno.find(pf->fid);
            if (fit != g_fidToIno.end()) {
                uint64_t ino = fit->second;
                g_fidToIno.erase(fit);
                g_nodes.erase(ino);
            }
            removeDirCacheEntryLocked(pf->parentFid, pf->name);
        }
    }
    if (!pf->cachePath.empty()) QFile::remove(qstr(pf->cachePath));
    return true;
}

bool uploadPendingFile(PendingFile &pf, std::string &newFidOut, QString &err) {
    QuarkApi &api = QuarkApi::instance();
    QString md5hex, sha1hex;
    qint64 size = 0;
    {
        std::lock_guard<std::mutex> lk(pf.ioMu);
        QFile f(qstr(pf.cachePath));
        if (!f.open(QIODevice::ReadOnly)) { err = "无法读取本地暂存文件"; return false; }
        size = f.size();
        if (pf.hashValid && pf.hashOffset == size) {
            md5hex = QString::fromLatin1(pf.hashMd5.result().toHex());
            sha1hex = QString::fromLatin1(pf.hashSha1.result().toHex());
        } else {
            logMsg("[quarkfs] hash fallback for %s (valid=%d offset=%lld size=%lld)",
                   pf.path.c_str(), pf.hashValid ? 1 : 0, (long long)pf.hashOffset, (long long)size);
            QCryptographicHash md5(QCryptographicHash::Md5);
            QCryptographicHash sha1(QCryptographicHash::Sha1);
            QByteArray buf;
            buf.resize(1024 * 1024);
            while (true) {
                qint64 n = f.read(buf.data(), buf.size());
                if (n <= 0) break;
                md5.addData(buf.constData(), (int)n);
                sha1.addData(buf.constData(), (int)n);
            }
            md5hex = QString::fromLatin1(md5.result().toHex());
            sha1hex = QString::fromLatin1(sha1.result().toHex());
        }
        f.close();
    }

    if (!pf.existingFid.empty() && pf.existingFid.rfind("local:", 0) != 0) {
        QString e;
        if (!api.removeItems({qstr(pf.existingFid)}, e)) {
            logMsg("[quarkfs] delete old file %s failed: %s", pf.existingFid.c_str(), e.toUtf8().constData());
        }
        QThread::msleep(900);
    }

    QString mime = QMimeDatabase().mimeTypeForFile(qstr(pf.name), QMimeDatabase::MatchExtension).name();
    if (mime.isEmpty()) mime = "application/octet-stream";
    PreInfo pre;
    if (!api.uploadPre(qstr(pf.parentFid), qstr(pf.name), size, mime, pre, err)) return false;
    bool finish = false;
    if (!api.uploadHash(pre.taskId, md5hex, sha1hex, finish, err)) return false;
    if (!finish) {
        int partSize = pre.partSize;
        int parts = size == 0 ? 0 : (int)((size + partSize - 1) / partSize);
        if (parts == 0) { err = "空文件未命中秒传"; return false; }
        QStringList etags;
        for (int i = 0; i < parts; ++i) {
            qint64 off = (qint64)i * partSize;
            qint64 len = std::min<qint64>((qint64)partSize, size - off);
            QString etag, pe;
            bool ok = false;
            for (int attempt = 0; attempt < 3; ++attempt) {
                if (attempt > 0) QThread::msleep(800);
                ok = api.uploadPart(pre, mime, i + 1, qstr(pf.cachePath), off, len, nullptr, nullptr, etag, pe);
                if (ok) break;
            }
            if (!ok) {
                err = QString("分片 %1/%2 上传失败：%3").arg(i + 1).arg(parts).arg(pe);
                return false;
            }
            etags << etag;
        }
        if (!api.uploadCommit(pre, etags, err)) return false;
        if (!api.uploadFinish(pre, err)) return false;
        QThread::msleep(500);
    }

    QString newFid;
    if (!finish && !pre.fid.isEmpty()) newFid = pre.fid;
    if (newFid.isEmpty()) {
        for (int attempt = 0; attempt < 6 && newFid.isEmpty(); ++attempt) {
            QThread::msleep(attempt == 0 ? 300 : 500);
            QVector<QuarkFile> lst;
            QString e;
            if (api.listDir(qstr(pf.parentFid), lst, e)) {
                for (const QuarkFile &k : lst) {
                    if (qs(k.name) == pf.name && !k.dir) { newFid = k.fid; break; }
                }
            }
        }
    }
    if (newFid.isEmpty()) newFid = pre.fid;
    if (newFid.isEmpty()) { err = "上传成功但未能获取文件 ID"; return false; }
    newFidOut = qs(newFid);

    {
        bool found = false;
        for (int attempt = 0; attempt < 8 && !found; ++attempt) {
            if (attempt > 0) QThread::msleep(300);
            QVector<QuarkFile> lst;
            QString e;
            if (api.listDir(qstr(pf.parentFid), lst, e)) {
                for (const QuarkFile &k : lst)
                    if (qs(k.name) == pf.name && !k.dir) { found = true; newFidOut = qs(k.fid); break; }
            }
        }
    }
    {
        std::lock_guard<std::mutex> lk(g_mu);
        auto nit = g_nodes.find(pf.ino);
        if (nit != g_nodes.end()) {
            Node &n = nit->second;
            std::string oldFid = n.fid;
            if (oldFid != newFidOut) {
                g_fidToIno.erase(oldFid);
                g_fidToIno[newFidOut] = pf.ino;
                n.fid = newFidOut;
            }
            n.size = size;
            n.mtimeMs = nowMs();
            n.isDir = false;
        }
        g_dirCache.erase(pf.parentFid);
    }
    return true;
}

bool downloadRemoteToCache(const std::string &fid, qint64 size, const std::string &cachePath, QString &err) {
    QFile out(qstr(cachePath));
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) { err = "无法写入本地缓存"; return false; }
    qint64 off = 0;
    while (off < size) {
        qint64 idx = off / kBlockSize;
        QByteArray block;
        int ec = 0;
        if (!readRemoteBlock(fid, size, idx, block, ec)) { err = "下载远程文件失败"; return false; }
        qint64 blockStart = idx * kBlockSize;
        qint64 posInBlock = off - blockStart;
        qint64 n = std::min<qint64>(block.size() - posInBlock, size - off);
        if (n <= 0) { err = "下载远程文件失败"; return false; }
        if (out.write(block.constData() + posInBlock, n) != n) { err = "写入本地缓存失败"; return false; }
        off += n;
    }
    out.close();
    return true;
}

std::shared_ptr<Handle> getHandle(uint64_t id) {
    std::lock_guard<std::mutex> lk(g_mu);
    auto it = g_handles.find(id);
    if (it == g_handles.end()) return nullptr;
    return it->second;
}

} // namespace

namespace {

int flushHandle(const std::shared_ptr<Handle> &h, bool finalClose) {
    if (!h) return 0;
    if (!h->writable) {
        if (finalClose) {
            if (h->fd >= 0) { ::close(h->fd); h->fd = -1; }
            h->pending.reset();
        }
        return 0;
    }
    if (finalClose) {
        if (h->pending) {
            if (h->dirty) {
                auto pf = h->pending;
                std::string newFid;
                QString err;
                if (!uploadPendingFile(*pf, newFid, err)) {
                    logMsg("[quarkfs] upload %s failed: %s", pf->path.c_str(), err.toUtf8().constData());
                    if (h->fd >= 0) { ::close(h->fd); h->fd = -1; }
                    return -EIO;
                }
                pf->fid = newFid;
                h->fid = newFid;
                h->dirty = false;
            }
            std::string p = h->pending->path;
            std::string cachePath = h->pending->cachePath;
            { std::lock_guard<std::mutex> lk(g_mu); g_pendingByPath.erase(p); }
            if (!cachePath.empty()) QFile::remove(qstr(cachePath));
            h->pending.reset();
        }
        if (h->fd >= 0) { ::close(h->fd); h->fd = -1; }
        return 0;
    }
    if (!h->pending || !h->dirty) return 0;
    auto pf = h->pending;
    if (pf->size == 0) return 0;
    std::string newFid;
    QString err;
    if (!uploadPendingFile(*pf, newFid, err)) {
        logMsg("[quarkfs] upload %s failed: %s", pf->path.c_str(), err.toUtf8().constData());
        return -EIO;
    }
    pf->existingFid = newFid;
    pf->fid = newFid;
    h->fid = newFid;
    h->dirty = false;
    Node n;
    if (getNodeByFid(newFid, n)) h->size = n.size;
    else h->size = pf->size;
    return 0;
}

int fs_getattr(const char *cpath, struct stat *st, struct fuse_file_info *fi) {
    if (fi && fi->fh) {
        auto h = getHandle(fi->fh);
        if (h) {
            std::lock_guard<std::mutex> lk(g_mu);
            uint64_t ino = 0;
            qint64 size = h->size;
            if (h->pending) { ino = h->pending->ino; size = h->pending->size; }
            else {
                auto it = g_fidToIno.find(h->fid);
                if (it != g_fidToIno.end()) ino = it->second;
                size = h->size;
            }
            Node n;
            n.ino = ino;
            n.isDir = false;
            n.size = size;
            n.mtimeMs = nowMs();
            auto nit = g_nodes.find(ino);
            if (nit != g_nodes.end()) n = nit->second;
            n.ino = ino;
            n.isDir = false;
            n.size = size;
            fillStatFor(n, st);
            return 0;
        }
    }
    std::string path(cpath);
    Node node;
    int rc = resolvePath(path, node);
    if (rc != 0) return rc;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        auto pit = g_pendingByPath.find(path);
        if (pit != g_pendingByPath.end()) node.size = pit->second->size;
    }
    fillStatFor(node, st);
    return 0;
}

int fs_open(const char *cpath, struct fuse_file_info *fi) {
    std::string path(cpath);
    Node node;
    int rc = resolvePath(path, node);
    if (rc != 0) return rc;
    int acc = fi->flags & O_ACCMODE;
    bool writable = (acc == O_WRONLY || acc == O_RDWR);
    bool trunc = (fi->flags & O_TRUNC) != 0;
    if (node.isDir) {
        if (writable) return -EISDIR;
        auto h = std::make_shared<Handle>();
        h->path = path;
        h->writable = false;
        h->fid = node.fid;
        h->size = node.size;
        uint64_t hid;
        { std::lock_guard<std::mutex> lk(g_mu); hid = g_nextHandle++; h->id = hid; g_handles[hid] = h; }
        fi->fh = hid;
        return 0;
    }
    if (writable) {
        std::shared_ptr<PendingFile> pf;
        bool created = false;
        bool needDownload = false;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            auto it = g_pendingByPath.find(path);
            if (it != g_pendingByPath.end()) {
                pf = it->second;
            } else {
                pf = std::make_shared<PendingFile>();
                pf->path = path;
                pf->parentFid = node.parentFid;
                pf->name = node.name;
                pf->ino = node.ino;
                pf->fid = node.fid;
                if (node.fid.rfind("local:", 0) != 0) {
                    pf->existingFid = node.fid;
                    needDownload = !trunc && node.size > 0;
                }
                pf->size = trunc ? 0 : node.size;
                pf->cachePath = qs(g_cacheDir) + "/" + std::to_string(g_cacheSeq++) + ".part";
                g_pendingByPath[path] = pf;
                created = true;
            }
        }
        if (needDownload) {
            QString err;
            if (!downloadRemoteToCache(node.fid, node.size, pf->cachePath, err)) {
                removePending(path);
                return -EIO;
            }
            std::lock_guard<std::mutex> lk(pf->ioMu);
            invalidateWriteHashLocked(*pf);
        }
        int fd = ::open(pf->cachePath.c_str(), O_CREAT | O_RDWR, 0644);
        if (fd < 0) { if (created) removePending(path); return -errno; }
        if (trunc) {
            int te = 0;
            {
                std::lock_guard<std::mutex> lk(pf->ioMu);
                if (ftruncate(fd, 0) != 0) te = errno;
                else resetWriteHashLocked(*pf);
            }
            if (te != 0) { ::close(fd); return -te; }
            std::lock_guard<std::mutex> lk(g_mu);
            pf->size = 0;
            auto nit = g_nodes.find(pf->ino);
            if (nit != g_nodes.end()) { nit->second.size = 0; nit->second.mtimeMs = nowMs(); }
            auto dit = g_dirCache.find(pf->parentFid);
            if (dit != g_dirCache.end()) {
                for (auto &e : dit->second.entries)
                    if (qs(e.name) == pf->name) e.size = 0;
            }
        }
        auto h = std::make_shared<Handle>();
        h->path = path;
        h->fd = fd;
        h->writable = true;
        h->dirty = created || trunc;
        h->fid = node.fid;
        h->size = pf->size;
        h->pending = pf;
        uint64_t hid;
        { std::lock_guard<std::mutex> lk(g_mu); hid = g_nextHandle++; h->id = hid; g_handles[hid] = h; pf->writers++; }
        fi->fh = hid;
        return 0;
    }
    std::shared_ptr<PendingFile> pf;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        auto it = g_pendingByPath.find(path);
        if (it != g_pendingByPath.end()) pf = it->second;
    }
    auto h = std::make_shared<Handle>();
    h->path = path;
    h->writable = false;
    if (pf) {
        int fd = ::open(pf->cachePath.c_str(), O_RDONLY);
        if (fd < 0) return -errno;
        h->fd = fd;
        h->pending = pf;
        h->size = pf->size;
        h->fid = pf->fid;
    } else {
        if (node.fid.rfind("local:", 0) == 0) return -ENOENT;
        h->fid = node.fid;
        h->size = node.size;
    }
    uint64_t hid;
    { std::lock_guard<std::mutex> lk(g_mu); hid = g_nextHandle++; h->id = hid; g_handles[hid] = h; }
    fi->fh = hid;
    return 0;
}

int fs_create(const char *cpath, mode_t mode, struct fuse_file_info *fi) {
    Q_UNUSED(mode);
    std::string path(cpath), parentPath, name;
    splitParent(path, parentPath, name);
    Node parent;
    int rc = resolvePath(parentPath, parent);
    if (rc != 0) return rc;
    if (!parent.isDir) return -ENOTDIR;
    Node existing;
    int lrc = lookupChild(parent.fid, name, existing);
    if (lrc == 0) return -EEXIST;
    if (lrc != -ENOENT) return lrc;
    std::shared_ptr<PendingFile> pf;
    bool created = false;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        auto it = g_pendingByPath.find(path);
        if (it != g_pendingByPath.end()) {
            pf = it->second;
        } else {
            std::string synthetic;
            uint64_t ino = registerSyntheticLocked(parent.fid, name, 0, synthetic);
            pf = std::make_shared<PendingFile>();
            pf->path = path;
            pf->parentFid = parent.fid;
            pf->name = name;
            pf->fid = synthetic;
            pf->ino = ino;
            pf->size = 0;
            pf->cachePath = qs(g_cacheDir) + "/" + std::to_string(g_cacheSeq++) + ".part";
            g_pendingByPath[path] = pf;
            created = true;
        }
    }
    int fd = ::open(pf->cachePath.c_str(), O_CREAT | O_RDWR | O_TRUNC, 0644);
    if (fd < 0) { if (created) removePending(path); return -errno; }
    {
        std::lock_guard<std::mutex> lk(pf->ioMu);
        resetWriteHashLocked(*pf);
        std::lock_guard<std::mutex> glk(g_mu);
        pf->size = 0;
        auto nit = g_nodes.find(pf->ino);
        if (nit != g_nodes.end()) { nit->second.size = 0; nit->second.mtimeMs = nowMs(); }
    }
    auto h = std::make_shared<Handle>();
    h->path = path;
    h->fd = fd;
    h->writable = true;
    h->dirty = true;
    h->pending = pf;
    h->fid = pf->fid;
    h->size = 0;
    uint64_t hid;
    { std::lock_guard<std::mutex> lk(g_mu); hid = g_nextHandle++; h->id = hid; g_handles[hid] = h; pf->writers++; }
    fi->fh = hid;
    return 0;
}

int fs_read(const char *cpath, char *buf, size_t size, off_t offset, struct fuse_file_info *fi) {
    Q_UNUSED(cpath);
    auto h = getHandle(fi->fh);
    if (!h) return -EBADF;
    if (h->pending) {
        qint64 sz = 0;
        { std::lock_guard<std::mutex> lk(g_mu); sz = h->pending->size; }
        if (offset >= sz) return 0;
        size_t want = (size_t)std::min<qint64>((qint64)size, sz - offset);
        ssize_t n = pread(h->fd, buf, want, offset);
        if (n < 0) return -errno;
        return (int)n;
    }
    if (offset >= h->size) return 0;
    size_t want = (size_t)std::min<qint64>((qint64)size, h->size - offset);
    size_t done = 0;
    qint64 cur = offset;
    while (done < want) {
        qint64 idx = cur / kBlockSize;
        enqueuePrefetch(h->fid, h->size, idx + 1, kPrefetchBlocks);
        qint64 blockStart = idx * kBlockSize;
        qint64 posIn = cur - blockStart;
        QByteArray block;
        int ec = 0;
        if (!readRemoteBlock(h->fid, h->size, idx, block, ec)) return done > 0 ? (int)done : ec;
        qint64 avail = std::min<qint64>((qint64)block.size() - posIn, (qint64)want - (qint64)done);
        if (avail <= 0) break;
        memcpy(buf + done, block.constData() + posIn, (size_t)avail);
        done += (size_t)avail;
        cur += avail;
    }
    return (int)done;
}

int fs_write(const char *cpath, const char *buf, size_t size, off_t offset, struct fuse_file_info *fi) {
    Q_UNUSED(cpath);
    auto h = getHandle(fi->fh);
    if (!h) return -EBADF;
    if (!h->writable || !h->pending) return -EBADF;
    auto pf = h->pending;
    std::lock_guard<std::mutex> ioLk(pf->ioMu);
    ssize_t n = pwrite(h->fd, buf, size, offset);
    if (n < 0) return -errno;
    if (n > 0 && pf->hashValid) {
        if ((qint64)offset == pf->hashOffset) {
            pf->hashMd5.addData(buf, (int)n);
            pf->hashSha1.addData(buf, (int)n);
            pf->hashOffset += (qint64)n;
        } else {
            invalidateWriteHashLocked(*pf);
        }
    }
    h->dirty = true;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        pf->size = std::max<qint64>(pf->size, (qint64)offset + (qint64)n);
        h->size = pf->size;
        auto nit = g_nodes.find(pf->ino);
        if (nit != g_nodes.end()) { nit->second.size = pf->size; nit->second.mtimeMs = nowMs(); }
        auto dit = g_dirCache.find(pf->parentFid);
        if (dit != g_dirCache.end()) {
            for (auto &e : dit->second.entries)
                if (qs(e.name) == pf->name) e.size = pf->size;
        }
    }
    return (int)n;
}

int fs_flush(const char *path, struct fuse_file_info *fi) {
    Q_UNUSED(path);
    auto h = getHandle(fi->fh);
    return flushHandle(h, false);
}

int fs_fsync(const char *path, int datasync, struct fuse_file_info *fi) {
    Q_UNUSED(path);
    Q_UNUSED(datasync);
    auto h = getHandle(fi->fh);
    return flushHandle(h, false);
}

int fs_release(const char *path, struct fuse_file_info *fi) {
    Q_UNUSED(path);
    std::shared_ptr<Handle> h;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        auto it = g_handles.find(fi->fh);
        if (it != g_handles.end()) { h = it->second; g_handles.erase(it); }
    }
    if (!h) return 0;
    if (h->pending) {
        if (h->writable) {
            int remaining = 0;
            {
                std::lock_guard<std::mutex> lk(g_mu);
                if (h->pending->writers > 0) --h->pending->writers;
                remaining = h->pending->writers;
            }
            if (remaining > 0) {
                flushHandle(h, false);
                if (h->fd >= 0) { ::close(h->fd); h->fd = -1; }
                return 0;
            }
        }
        return flushHandle(h, true);
    }
    if (h->fd >= 0) {
        ::close(h->fd);
        h->fd = -1;
    }
    return 0;
}

} // namespace

namespace {

int fs_readdir(const char *cpath, void *buf, fuse_fill_dir_t filler, off_t offset,
               struct fuse_file_info *fi, enum fuse_readdir_flags flags) {
    Q_UNUSED(offset);
    Q_UNUSED(fi);
    Q_UNUSED(flags);
    std::string path(cpath);
    Node node;
    int rc = resolvePath(path, node);
    if (rc != 0) return rc;
    if (!node.isDir) return -ENOTDIR;
    std::vector<QuarkFile> entries;
    if (!getDirListing(node.fid, false, entries)) return -EIO;
    filler(buf, ".", nullptr, 0, (fuse_fill_dir_flags)0);
    filler(buf, "..", nullptr, 0, (fuse_fill_dir_flags)0);
    for (const QuarkFile &e : entries) {
        std::string name = qs(e.name);
        struct stat st;
        memset(&st, 0, sizeof(st));
        st.st_mode = e.dir ? (S_IFDIR | 0755) : (S_IFREG | 0644);
        st.st_size = e.dir ? 4096 : e.size;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            auto it = g_fidToIno.find(qs(e.fid));
            if (it != g_fidToIno.end()) st.st_ino = it->second;
        }
        if (filler(buf, name.c_str(), &st, 0, (fuse_fill_dir_flags)0) != 0) break;
    }
    return 0;
}

int fs_mkdir(const char *cpath, mode_t mode) {
    Q_UNUSED(mode);
    std::string path(cpath), parentPath, name;
    splitParent(path, parentPath, name);
    Node parent;
    int rc = resolvePath(parentPath, parent);
    if (rc != 0) return rc;
    if (!parent.isDir) return -ENOTDIR;
    Node existing;
    int lrc = lookupChild(parent.fid, name, existing);
    if (lrc == 0) return -EEXIST;
    if (lrc != -ENOENT) return lrc;
    QString newFid, err;
    if (!QuarkApi::instance().makeDir(qstr(parent.fid), qstr(name), newFid, err) || newFid.isEmpty()) {
        logMsg("[quarkfs] mkdir %s failed: %s", path.c_str(), err.toUtf8().constData());
        return -EIO;
    }
    QuarkFile qf;
    qf.fid = newFid;
    qf.name = qstr(name);
    qf.dir = true;
    qf.size = 0;
    qf.updatedAt = nowMs();
    std::lock_guard<std::mutex> lk(g_mu);
    registerQuarkEntryLocked(parent.fid, qf);
    auto dit = g_dirCache.find(parent.fid);
    if (dit != g_dirCache.end()) {
        bool present = false;
        for (auto &e : dit->second.entries) if (qs(e.name) == name) present = true;
        if (!present) dit->second.entries.push_back(qf);
    }
    return 0;
}

int fs_unlink(const char *cpath) {
    std::string path(cpath);
    Node node;
    int rc = resolvePath(path, node);
    if (rc != 0) return rc;
    if (node.isDir) return -EISDIR;
    std::shared_ptr<PendingFile> pf;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        auto it = g_pendingByPath.find(path);
        if (it != g_pendingByPath.end()) pf = it->second;
    }
    if (pf) {
        std::string oldRemote = pf->existingFid;
        std::string parentFid = pf->parentFid;
        removePending(path);
        if (!oldRemote.empty() && oldRemote.rfind("local:", 0) != 0) {
            QString err;
            if (!QuarkApi::instance().removeItems({qstr(oldRemote)}, err)) return -EIO;
            std::lock_guard<std::mutex> lk(g_mu);
            g_dirCache.erase(parentFid);
            auto fit = g_fidToIno.find(oldRemote);
            if (fit != g_fidToIno.end()) {
                g_nodes.erase(fit->second);
                g_fidToIno.erase(fit);
            }
        }
        return 0;
    }
    if (node.fid.rfind("local:", 0) == 0) {
        std::lock_guard<std::mutex> lk(g_mu);
        removeDirCacheEntryLocked(node.parentFid, node.name);
        g_fidToIno.erase(node.fid);
        g_nodes.erase(node.ino);
        return 0;
    }
    QString err;
    if (!QuarkApi::instance().removeItems({qstr(node.fid)}, err)) return -EIO;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_dirCache.erase(node.parentFid);
        removeDirCacheEntryLocked(node.parentFid, node.name);
        g_fidToIno.erase(node.fid);
        g_nodes.erase(node.ino);
    }
    return 0;
}

int fs_rmdir(const char *cpath) {
    std::string path(cpath);
    Node node;
    int rc = resolvePath(path, node);
    if (rc != 0) return rc;
    if (!node.isDir) return -ENOTDIR;
    QVector<QuarkFile> lst;
    QString err;
    if (!QuarkApi::instance().listDir(qstr(node.fid), lst, err)) return -EIO;
    bool nonEmpty = !lst.isEmpty();
    {
        std::lock_guard<std::mutex> lk(g_mu);
        for (auto &kv : g_pendingByPath)
            if (kv.second->parentFid == node.fid) nonEmpty = true;
    }
    if (nonEmpty) return -ENOTEMPTY;
    if (!QuarkApi::instance().removeItems({qstr(node.fid)}, err)) return -EIO;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_dirCache.erase(node.parentFid);
        removeDirCacheEntryLocked(node.parentFid, node.name);
        g_fidToIno.erase(node.fid);
        g_nodes.erase(node.ino);
    }
    return 0;
}

int fs_rename(const char *cfrom, const char *cto, unsigned int flags) {
    Q_UNUSED(flags);
    std::string from(cfrom), to(cto);
    if (from == to) return 0;
    Node src;
    int rc = resolvePath(from, src);
    if (rc != 0) return rc;
    std::string toParentPath, toName;
    splitParent(to, toParentPath, toName);
    Node dstParent;
    rc = resolvePath(toParentPath, dstParent);
    if (rc != 0) return rc;
    if (!dstParent.isDir) return -ENOTDIR;

    Node dst;
    int drc = lookupChild(dstParent.fid, toName, dst);
    if (drc == 0) {
        if (dst.ino == src.ino) return 0;
        if (dst.isDir) {
            if (!src.isDir) return -EISDIR;
            QVector<QuarkFile> dl;
            QString e;
            if (!QuarkApi::instance().listDir(qstr(dst.fid), dl, e)) return -EIO;
            if (!dl.isEmpty()) return -ENOTEMPTY;
        } else if (src.isDir) {
            return -ENOTDIR;
        }
        std::shared_ptr<PendingFile> dpf;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            auto it = g_pendingByPath.find(to);
            if (it != g_pendingByPath.end()) dpf = it->second;
        }
        if (dpf) {
            std::string oldRemote = dpf->existingFid;
            removePending(to);
            if (!oldRemote.empty() && oldRemote.rfind("local:", 0) != 0) {
                QString e;
                if (!QuarkApi::instance().removeItems({qstr(oldRemote)}, e)) return -EIO;
            }
        } else {
            QString e;
            if (!QuarkApi::instance().removeItems({qstr(dst.fid)}, e)) return -EIO;
            std::lock_guard<std::mutex> lk(g_mu);
            g_fidToIno.erase(dst.fid);
            g_nodes.erase(dst.ino);
            removeDirCacheEntryLocked(dstParent.fid, toName);
            g_dirCache.erase(dstParent.fid);
        }
    } else if (drc != -ENOENT) {
        return drc;
    }

    std::shared_ptr<PendingFile> spf;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        auto it = g_pendingByPath.find(from);
        if (it != g_pendingByPath.end()) spf = it->second;
    }
    if (spf) {
        std::lock_guard<std::mutex> lk(g_mu);
        g_pendingByPath.erase(from);
        spf->path = to;
        spf->name = toName;
        spf->parentFid = dstParent.fid;
        g_pendingByPath[to] = spf;
        auto nit = g_nodes.find(spf->ino);
        if (nit != g_nodes.end()) {
            nit->second.name = toName;
            nit->second.parentFid = dstParent.fid;
        }
        removeDirCacheEntryLocked(src.parentFid, src.name);
        auto dit = g_dirCache.find(dstParent.fid);
        if (dit != g_dirCache.end()) {
            bool present = false;
            for (auto &e : dit->second.entries) if (qs(e.name) == toName) present = true;
            if (!present) {
                QuarkFile qf;
                qf.fid = qstr(spf->fid);
                qf.name = qstr(toName);
                qf.dir = false;
                qf.size = spf->size;
                qf.updatedAt = nowMs();
                dit->second.entries.push_back(qf);
            }
        }
        return 0;
    }

    QuarkApi &api = QuarkApi::instance();
    QString err;
    bool sameParent = (src.parentFid == dstParent.fid);
    if (!sameParent) {
        if (!api.moveItem(qstr(src.fid), qstr(dstParent.fid), err)) {
            logMsg("[quarkfs] move %s failed: %s", from.c_str(), err.toUtf8().constData());
            return -EIO;
        }
    }
    if (src.name != toName) {
        if (!api.renameItem(qstr(src.fid), qstr(toName), err)) {
            logMsg("[quarkfs] rename %s failed: %s", from.c_str(), err.toUtf8().constData());
            return -EIO;
        }
    }
    for (int attempt = 0; attempt < 8; ++attempt) {
        if (attempt > 0) QThread::msleep(300);
        QVector<QuarkFile> dl;
        QString e;
        bool dstOk = false;
        if (api.listDir(qstr(dstParent.fid), dl, e)) {
            for (const QuarkFile &k : dl) if (k.name == qstr(toName)) { dstOk = true; break; }
        }
        if (!dstOk) continue;
        if (!sameParent) {
            QVector<QuarkFile> sl;
            if (api.listDir(qstr(src.parentFid), sl, e)) {
                bool srcStill = false;
                for (const QuarkFile &k : sl) if (k.name == qstr(src.name)) { srcStill = true; break; }
                if (srcStill) continue;
            }
        }
        break;
    }
    {
        std::lock_guard<std::mutex> lk(g_mu);
        auto nit = g_nodes.find(src.ino);
        if (nit != g_nodes.end()) {
            nit->second.name = toName;
            nit->second.parentFid = dstParent.fid;
        }
        g_dirCache.erase(src.parentFid);
        g_dirCache.erase(dstParent.fid);
    }
    return 0;
}

int fs_truncate(const char *cpath, off_t size, struct fuse_file_info *fi) {
    if (fi && fi->fh) {
        auto h = getHandle(fi->fh);
        if (h && h->pending && h->writable) {
            auto pf = h->pending;
            std::lock_guard<std::mutex> ioLk(pf->ioMu);
            if (ftruncate(h->fd, size) != 0) return -errno;
            applyTruncateHashLocked(*pf, (qint64)size);
            {
                std::lock_guard<std::mutex> lk(g_mu);
                pf->size = size;
                h->size = size;
                auto nit = g_nodes.find(pf->ino);
                if (nit != g_nodes.end()) nit->second.size = size;
            }
            h->dirty = true;
            return 0;
        }
    }
    std::string path(cpath);
    Node node;
    int rc = resolvePath(path, node);
    if (rc != 0) return rc;
    if (node.isDir) return -EISDIR;
    if (size < 0) return -EINVAL;
    std::shared_ptr<PendingFile> pf;
    bool created = false;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        auto it = g_pendingByPath.find(path);
        if (it != g_pendingByPath.end()) {
            pf = it->second;
        } else {
            pf = std::make_shared<PendingFile>();
            pf->path = path;
            pf->parentFid = node.parentFid;
            pf->name = node.name;
            pf->ino = node.ino;
            pf->fid = node.fid;
            if (node.fid.rfind("local:", 0) != 0) pf->existingFid = node.fid;
            pf->size = size;
            pf->cachePath = qs(g_cacheDir) + "/" + std::to_string(g_cacheSeq++) + ".part";
            g_pendingByPath[path] = pf;
            created = true;
        }
    }
    QString err;
    if (size > 0 && node.size > 0) {
        if (!downloadRemoteToCache(node.fid, node.size, pf->cachePath, err)) {
            if (created) removePending(path);
            return -EIO;
        }
        std::lock_guard<std::mutex> lk(pf->ioMu);
        invalidateWriteHashLocked(*pf);
    }
    int fd = ::open(pf->cachePath.c_str(), O_CREAT | O_RDWR, 0644);
    if (fd < 0) { if (created) removePending(path); return -errno; }
    int te = 0;
    {
        std::lock_guard<std::mutex> lk(pf->ioMu);
        if (ftruncate(fd, size) != 0) te = errno;
        else applyTruncateHashLocked(*pf, (qint64)size);
    }
    if (te != 0) { ::close(fd); if (created) removePending(path); return -te; }
    ::close(fd);
    pf->size = (qint64)size;
    std::string newFid;
    if (!uploadPendingFile(*pf, newFid, err)) {
        logMsg("[quarkfs] truncate upload failed %s: %s", path.c_str(), err.toUtf8().constData());
        return -EIO;
    }
    {
        std::lock_guard<std::mutex> lk(g_mu);
        g_pendingByPath.erase(path);
        auto nit = g_nodes.find(pf->ino);
        if (nit != g_nodes.end()) nit->second.size = (qint64)size;
    }
    QFile::remove(qstr(pf->cachePath));
    return 0;
}

} // namespace

namespace {

int fs_statfs(const char *path, struct statvfs *st) {
    Q_UNUSED(path);
    MemberInfo mi;
    QString err;
    if (!QuarkApi::instance().memberInfo(mi, err)) return -EIO;
    memset(st, 0, sizeof(*st));
    qint64 frsize = 4096;
    qint64 total = mi.total > 0 ? mi.total : 0;
    qint64 used = mi.used > 0 ? mi.used : 0;
    qint64 freeB = std::max<qint64>(0, total - used);
    st->f_bsize = frsize;
    st->f_frsize = frsize;
    st->f_blocks = (unsigned long)(total / frsize);
    st->f_bfree = st->f_bavail = (unsigned long)(freeB / frsize);
    st->f_files = 1000000;
    st->f_ffree = st->f_favail = 900000;
    st->f_namemax = 255;
    return 0;
}

int fs_access(const char *cpath, int mask) {
    Q_UNUSED(mask);
    Node n;
    int rc = resolvePath(cpath, n);
    return rc == 0 ? 0 : rc;
}

int fs_chmod(const char *cpath, mode_t mode, struct fuse_file_info *fi) {
    Q_UNUSED(cpath);
    Q_UNUSED(mode);
    Q_UNUSED(fi);
    return 0;
}

int fs_chown(const char *cpath, uid_t uid, gid_t gid, struct fuse_file_info *fi) {
    Q_UNUSED(cpath);
    Q_UNUSED(uid);
    Q_UNUSED(gid);
    Q_UNUSED(fi);
    return 0;
}

int fs_utimens(const char *cpath, const struct timespec tv[2], struct fuse_file_info *fi) {
    Q_UNUSED(fi);
    Node n;
    if (resolvePath(cpath, n) != 0) return -ENOENT;
    if (tv && tv[1].tv_sec > 0) {
        std::lock_guard<std::mutex> lk(g_mu);
        auto it = g_nodes.find(n.ino);
        if (it != g_nodes.end())
            it->second.mtimeMs = (qint64)tv[1].tv_sec * 1000 + tv[1].tv_nsec / 1000000;
    }
    return 0;
}

void *fs_init(struct fuse_conn_info *conn, struct fuse_config *cfg) {
    Q_UNUSED(conn);
    (void)conn;
    cfg->kernel_cache = 0;
    cfg->entry_timeout = 0.0;
    cfg->attr_timeout = 0.0;
    cfg->negative_timeout = 0.0;
    cfg->use_ino = 1;
    static bool started = false;
    if (!started) {
        started = true;
        for (int i = 0; i < kPrefetchThreads; ++i) {
            std::thread(prefetchWorker).detach();
        }
    }
    return nullptr;
}

} // namespace

int main(int argc, char **argv) {
    AppConfig &cfg = AppConfig::instance();
    cfg.load();
    if (cfg.cacheDir.isEmpty()) cfg.cacheDir = AppConfig::defaultCacheDir();
    g_cacheDir = cfg.cacheDir + "/vfs";
    QDir().mkpath(g_cacheDir);

    QString err;
    if (!QuarkApi::instance().refreshCookieFromOpenList(&err)) {
        fprintf(stderr, "[quarkfs] 无法读取夸克 Cookie：%s\n", err.toUtf8().constData());
        if (QuarkApi::instance().cookie().isEmpty()) return 2;
    }

    {
        std::lock_guard<std::mutex> lk(g_mu);
        Node root;
        root.ino = 1;
        root.fid = "0";
        root.name = "";
        root.parentFid = "";
        root.isDir = true;
        root.mtimeMs = nowMs();
        g_nodes[1] = root;
        g_fidToIno["0"] = 1;
    }

    {
        QDir d(g_cacheDir);
        qint64 now = nowMs();
        for (const QFileInfo &fi : d.entryInfoList(QStringList() << "*.part", QDir::Files)) {
            if (now - fi.lastModified().toMSecsSinceEpoch() > 6LL * 3600 * 1000)
                QFile::remove(fi.absoluteFilePath());
        }
    }

    static struct fuse_operations ops;
    memset(&ops, 0, sizeof(ops));
    ops.init = fs_init;
    ops.getattr = fs_getattr;
    ops.readdir = fs_readdir;
    ops.open = fs_open;
    ops.create = fs_create;
    ops.read = fs_read;
    ops.write = fs_write;
    ops.flush = fs_flush;
    ops.fsync = fs_fsync;
    ops.release = fs_release;
    ops.mkdir = fs_mkdir;
    ops.unlink = fs_unlink;
    ops.rmdir = fs_rmdir;
    ops.rename = fs_rename;
    ops.truncate = fs_truncate;
    ops.statfs = fs_statfs;
    ops.access = fs_access;
    ops.chmod = fs_chmod;
    ops.chown = fs_chown;
    ops.utimens = fs_utimens;
    return fuse_main(argc, argv, &ops, nullptr);
}
