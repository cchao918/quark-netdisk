#include "quarkapi.h"
#include "config.h"
#include <QThread>
#include <QUrl>
#include <QUrlQuery>
#include <QJsonDocument>
#include <QJsonArray>
#include <QFile>
#include <QDir>
#include <QDateTime>
#include <QLocale>
#include <QCryptographicHash>
#include <QRegularExpression>
#include <curl/curl.h>
#include <unistd.h>
#include <cstdio>

namespace {
const char *API_BASE = "https://drive.quark.cn/1/clouddrive";
const char *OSS_UA = "aliyun-sdk-js/6.6.1 Chrome 98.0.4758.80 on Windows 10 64-bit";

struct HttpResult {
    long status = 0;
    QByteArray body;
    QStringList setCookies;
    QString etag;
    QString err;
};

struct WriteCtx {
    QByteArray *buf = nullptr;
    int fd = -1;
    qint64 baseOffset = 0;
    qint64 written = 0;
    qint64 maxBytes = -1;
    bool overflow = false;
    std::function<void(qint64)> onBytes;
};

struct HeaderCtx {
    QStringList setCookies;
    QString etag;
};

struct ReadCtx {
    FILE *fp = nullptr;
    qint64 remaining = 0;
    std::atomic<bool> *cancel = nullptr;
    std::function<void(qint64)> onBytes;
};

struct ProgressCtx {
    std::atomic<bool> *cancel = nullptr;
};

size_t writeCb(char *ptr, size_t size, size_t nmemb, void *userp) {
    WriteCtx *ctx = static_cast<WriteCtx *>(userp);
    size_t total = size * nmemb;
    if (ctx->fd >= 0) {
        size_t done = 0;
        while (done < total) {
            ssize_t n = ::pwrite(ctx->fd, ptr + done, total - done, ctx->baseOffset + ctx->written + (qint64)done);
            if (n <= 0) return 0;
            done += (size_t)n;
        }
        ctx->written += (qint64)total;
        if (ctx->onBytes) ctx->onBytes((qint64)total);
        return total;
    }
    if (ctx->buf) {
        if (ctx->maxBytes >= 0 && ctx->buf->size() + (qint64)total > ctx->maxBytes) {
            ctx->overflow = true;
            return 0;
        }
        ctx->buf->append(ptr, (int)total);
        ctx->written += (qint64)total;
        if (ctx->onBytes) ctx->onBytes((qint64)total);
        return total;
    }
    return total;
}

size_t headerCb(char *buffer, size_t size, size_t nitems, void *userp) {
    HeaderCtx *ctx = static_cast<HeaderCtx *>(userp);
    size_t total = size * nitems;
    QString line = QString::fromUtf8(buffer, (int)total).trimmed();
    if (line.startsWith("Set-Cookie:", Qt::CaseInsensitive)) {
        ctx->setCookies << line.mid(11).trimmed();
    } else if (line.startsWith("ETag:", Qt::CaseInsensitive)) {
        ctx->etag = line.mid(5).trimmed();
    }
    return total;
}

size_t readCb(char *buffer, size_t size, size_t nitems, void *userp) {
    ReadCtx *ctx = static_cast<ReadCtx *>(userp);
    if (ctx->cancel && ctx->cancel->load()) return CURL_READFUNC_ABORT;
    size_t want = size * nitems;
    if (ctx->remaining <= 0) return 0;
    if ((qint64)want > ctx->remaining) want = (size_t)ctx->remaining;
    size_t got = fread(buffer, 1, want, ctx->fp);
    ctx->remaining -= (qint64)got;
    if (got > 0 && ctx->onBytes) ctx->onBytes((qint64)got);
    return got;
}

int progressCb(void *clientp, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
    ProgressCtx *ctx = static_cast<ProgressCtx *>(clientp);
    if (ctx && ctx->cancel && ctx->cancel->load()) return 1;
    return 0;
}

struct CurlInit {
    CurlInit() { curl_global_init(CURL_GLOBAL_DEFAULT); }
};
static CurlInit gCurlInit;

struct SlistGuard {
    curl_slist *list = nullptr;
    ~SlistGuard() { if (list) curl_slist_free_all(list); }
    void add(const QString &h) {
        list = curl_slist_append(list, h.toUtf8().constData());
    }
};

CURL *threadCurl() {
    static thread_local CURL *c = curl_easy_init();
    return c;
}

HttpResult httpDo(const QString &method, const QString &url, const QStringList &headers, const QByteArray *body,
                  int timeoutSec, bool follow = true, WriteCtx *wctxOverride = nullptr,
                  ReadCtx *rctx = nullptr, curl_off_t uploadSize = -1, ProgressCtx *pctx = nullptr) {
    HttpResult res;
    CURL *curl = threadCurl();
    if (!curl) { res.err = "初始化网络组件失败"; return res; }
    curl_easy_reset(curl);
    char errBuf[CURL_ERROR_SIZE] = {0};
    WriteCtx wctx;
    QByteArray *bodyBuf = &res.body;
    WriteCtx *wctxPtr = wctxOverride ? wctxOverride : &wctx;
    if (!wctxOverride) wctx.buf = bodyBuf;
    HeaderCtx hctx;

    QByteArray urlBytes = url.toUtf8();
    QByteArray methodBytes = method.toUtf8();
    curl_easy_setopt(curl, CURLOPT_URL, urlBytes.constData());
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, methodBytes.constData());
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, (long)timeoutSec);
    // 防止网络静默卡死：连续 45 秒低于 1KB/s 直接中断，交给上层自动重试。
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 45L);
    curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 1L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, follow ? 1L : 0L);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errBuf);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, wctxPtr);
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, headerCb);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &hctx);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progressCb);
    ProgressCtx defaultPctx;
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, pctx ? pctx : &defaultPctx);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);

    if (body) {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body->constData());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)body->size());
    } else if (method == "POST") {
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, "");
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, 0L);
    }
    if (rctx) {
        curl_easy_setopt(curl, CURLOPT_UPLOAD, 1L);
        curl_easy_setopt(curl, CURLOPT_READFUNCTION, readCb);
        curl_easy_setopt(curl, CURLOPT_READDATA, rctx);
        if (uploadSize >= 0) curl_easy_setopt(curl, CURLOPT_INFILESIZE_LARGE, uploadSize);
    }

    SlistGuard sl;
    for (const QString &h : headers) sl.add(h);
    if (sl.list) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, sl.list);

    CURLcode cc = curl_easy_perform(curl);
    if (cc != CURLE_OK) {
        if (cc == CURLE_ABORTED_BY_CALLBACK) res.err = "已取消";
        else if (cc == CURLE_OPERATION_TIMEDOUT) res.err = "网络超时";
        else res.err = QString::fromUtf8(errBuf[0] ? errBuf : curl_easy_strerror(cc));
    }
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &res.status);
    res.setCookies = hctx.setCookies;
    res.etag = hctx.etag;
    if (wctxOverride && wctxOverride->overflow) res.err = "响应内容过大";
    return res;
}

QString httpDate() {
    QLocale en(QLocale::English, QLocale::UnitedStates);
    return en.toString(QDateTime::currentDateTimeUtc(), "ddd, dd MMM yyyy HH:mm:ss 'GMT'");
}

QString htmlUnescape(QString s) {
    s.replace("&lt;", "<").replace("&gt;", ">").replace("&quot;", "\"").replace("&#39;", "'").replace("&apos;", "'");
    s.replace("&amp;", "&");
    return s;
}

QString jsonQuote(const QString &s) {
    QJsonArray arr;
    arr.append(s);
    QString t = QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    return t.mid(1, t.size() - 2);
}

} // namespace

QString QuarkApi::quarkUa() {
    return QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) quark-cloud-drive/2.5.20 Chrome/100.0.4896.160 Electron/18.3.5.4-b478491100 Safari/537.36 Channel/pckk_other_ch");
}

QuarkApi &QuarkApi::instance() {
    static QuarkApi *api = new QuarkApi();
    return *api;
}

QuarkApi::QuarkApi() {}

QString QuarkApi::cookie() {
    QMutexLocker lk(&m_mutex);
    if (m_cookie.isEmpty()) {
        QFile f(AppConfig::configDir() + "/cookie.txt");
        if (f.open(QIODevice::ReadOnly)) m_cookie = QString::fromUtf8(f.readAll()).trimmed();
    }
    return m_cookie;
}

QString QuarkApi::cookieValue(const QString &name) {
    QMutexLocker lk(&m_mutex);
    for (const QString &part : m_cookie.split(';')) {
        QString p = part.trimmed();
        if (p.startsWith(name + "=")) return p.mid(name.size() + 1);
    }
    return QString();
}

void QuarkApi::mergeSetCookies(const QStringList &cookies) {
    QMutexLocker lk(&m_mutex);
    bool changed = false;
    for (const QString &sc : cookies) {
        if (!sc.startsWith("__puus=", Qt::CaseInsensitive)) continue;
        QString nv = sc.section(';', 0, 0).trimmed();
        QStringList parts;
        bool replaced = false;
        for (const QString &part : m_cookie.split(';')) {
            QString p = part.trimmed();
            if (p.isEmpty()) continue;
            if (p.startsWith("__puus=")) { parts << nv; replaced = true; }
            else parts << p;
        }
        if (!replaced) parts << nv;
        m_cookie = parts.join("; ");
        changed = true;
    }
    if (changed) {
        QDir().mkpath(AppConfig::configDir());
        QFile f(AppConfig::configDir() + "/cookie.txt");
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(m_cookie.toUtf8());
    }
}

bool QuarkApi::refreshCookieFromOpenList(QString *err) {
    AppConfig &cfg = AppConfig::instance();
    QString cfgPath = cfg.openlistConfigPath.isEmpty()
                          ? QDir::homePath() + "/.config/quark-mount/config.json"
                          : cfg.openlistConfigPath;
    QString baseUrl = "http://127.0.0.1:5244";
    QString user = "admin", pass;
    int storageId = 1;
    QFile f(cfgPath);
    if (f.open(QIODevice::ReadOnly)) {
        QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        if (o.contains("openlist_url")) baseUrl = o.value("openlist_url").toString(baseUrl);
        if (o.contains("admin_user")) user = o.value("admin_user").toString(user);
        if (o.contains("admin_pass")) pass = o.value("admin_pass").toString(pass);
        if (o.contains("storage_id")) storageId = o.value("storage_id").toInt(storageId);
    }
    while (baseUrl.endsWith('/')) baseUrl.chop(1);

    QString fetched;
    auto fail = [&](const QString &why) {
        // fallback cached cookie
        QString cached;
        QFile cf(AppConfig::configDir() + "/cookie.txt");
        if (cf.open(QIODevice::ReadOnly)) cached = QString::fromUtf8(cf.readAll()).trimmed();
        if (!cached.isEmpty()) {
            QMutexLocker lk(&m_mutex);
            m_cookie = cached;
            return true;
        }
        if (err) *err = why;
        return false;
    };

    if (!pass.isEmpty()) {
        QJsonObject lb; lb["username"] = user; lb["password"] = pass;
        QByteArray lbBytes = QJsonDocument(lb).toJson(QJsonDocument::Compact);
        HttpResult lr = httpDo("POST", baseUrl + "/api/auth/login",
                               {"Content-Type: application/json", "Accept: application/json"}, &lbBytes, 15);
        if (lr.err.isEmpty() && lr.status == 200) {
            QJsonObject lo = QJsonDocument::fromJson(lr.body).object();
            QString token = lo.value("data").toObject().value("token").toString();
            if (!token.isEmpty()) {
                QStringList hdr = {"Authorization: " + token, "Accept: application/json"};
                HttpResult sr = httpDo("GET", baseUrl + "/api/admin/storage/get?id=" + QString::number(storageId),
                                       hdr, nullptr, 15);
                if (sr.err.isEmpty() && sr.status == 200) {
                    QJsonObject so = QJsonDocument::fromJson(sr.body).object();
                    QString addition = so.value("data").toObject().value("addition").toString();
                    QJsonObject ao = QJsonDocument::fromJson(addition.toUtf8()).object();
                    fetched = ao.value("cookie").toString();
                }
            }
        }
    }
    if (fetched.isEmpty()) return fail("无法从 OpenList 读取夸克 Cookie，请确认 OpenList 正在运行");
    {
        QMutexLocker lk(&m_mutex);
        m_cookie = fetched;
    }
    QDir().mkpath(AppConfig::configDir());
    QFile cf(AppConfig::configDir() + "/cookie.txt");
    if (cf.open(QIODevice::WriteOnly | QIODevice::Truncate)) cf.write(fetched.toUtf8());
    return true;
}

bool QuarkApi::apiCall(const QString &method, const QString &path, const QList<QPair<QString, QString>> &query,
                       const QJsonObject *body, QJsonObject &out, QString &err, bool retryAuth) {
    for (int attempt = 0; attempt < 3; ++attempt) {
        QUrl url(QString::fromLatin1(API_BASE) + path);
        QUrlQuery q;
        q.addQueryItem("pr", "ucpro");
        q.addQueryItem("fr", "pc");
        for (const auto &kv : query) q.addQueryItem(kv.first, kv.second);
        url.setQuery(q);
        QStringList headers = {
            "Cookie: " + cookie(),
            "Accept: application/json, text/plain, */*",
            "Referer: https://pan.quark.cn",
            "User-Agent: " + quarkUa(),
            "Origin: https://pan.quark.cn",
        };
        QByteArray bodyBytes;
        if (body) {
            headers << "Content-Type: application/json";
            bodyBytes = QJsonDocument(*body).toJson(QJsonDocument::Compact);
        }
        HttpResult r = httpDo(method, url.toString(), headers, body ? &bodyBytes : nullptr, 60);
        if (!r.setCookies.isEmpty()) mergeSetCookies(r.setCookies);
        if (!r.err.isEmpty() && r.status == 0) {
            if (r.err == "已取消") { err = r.err; return false; }
            err = "网络请求失败：" + r.err;
            if (attempt < 2) { QThread::msleep(400); continue; }
            return false;
        }
        QJsonParseError pe;
        QJsonDocument doc = QJsonDocument::fromJson(r.body, &pe);
        if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
            if (r.status == 401 && retryAuth && refreshCookieFromOpenList()) {
                return apiCall(method, path, query, body, out, err, false);
            }
            err = QString("接口返回异常（HTTP %1）").arg(r.status);
            return false;
        }
        QJsonObject root = doc.object();
        int code = root.value("code").toInt(0);
        int status = root.value("status").toInt((int)r.status);
        QString msg = root.value("message").toString();
        if (status >= 400 || code != 0) {
            bool authErr = status == 401 || msg.contains("login", Qt::CaseInsensitive) ||
                           msg.contains("登录") || msg.contains("未授权");
            if (authErr && retryAuth) {
                if (refreshCookieFromOpenList()) return apiCall(method, path, query, body, out, err, false);
            }
            err = msg.isEmpty() ? QString("接口错误（%1）").arg(code ? code : status) : msg;
            return false;
        }
        out = root;
        return true;
    }
    err = "请求失败";
    return false;
}

bool QuarkApi::listDir(const QString &fid, QVector<QuarkFile> &out, QString &err) {
    out.clear();
    int page = 1;
    const int pageSize = 100;
    for (;;) {
        QList<QPair<QString, QString>> q = {
            {"pdir_fid", fid},
            {"_page", QString::number(page)},
            {"_size", QString::number(pageSize)},
            {"_fetch_total", "1"},
            {"fetch_all_file", "1"},
            {"fetch_risk_file_name", "1"},
            {"_sort", "file_type:asc,file_name:asc"},
        };
        QJsonObject root;
        if (!apiCall("GET", "/file/sort", q, nullptr, root, err)) return false;
        QJsonObject data = root.value("data").toObject();
        QJsonArray list = data.value("list").toArray();
        for (const QJsonValue &v : list) {
            QJsonObject o = v.toObject();
            QuarkFile f;
            f.fid = o.value("fid").toString();
            f.name = htmlUnescape(o.value("file_name").toString());
            f.dir = o.value("dir").toBool(!o.value("file").toBool(false));
            f.size = (qint64)o.value("size").toDouble();
            f.updatedAt = (qint64)o.value("updated_at").toDouble();
            if (f.updatedAt <= 0) f.updatedAt = (qint64)o.value("l_updated_at").toDouble();
            f.category = o.value("category").toInt(0);
            f.formatType = o.value("format_type").toString();
            out.append(f);
        }
        int total = root.value("metadata").toObject().value("_total").toInt(out.size());
        if (page * pageSize >= total || list.isEmpty()) break;
        page++;
    }
    return true;
}

bool QuarkApi::makeDir(const QString &parentFid, const QString &name, QString &newFid, QString &err) {
    QJsonObject body;
    body["dir_init_lock"] = false;
    body["dir_path"] = "";
    body["file_name"] = name;
    body["pdir_fid"] = parentFid;
    QJsonObject root;
    if (!apiCall("POST", "/file", {}, &body, root, err)) return false;
    newFid = root.value("data").toObject().value("fid").toString();
    return true;
}

bool QuarkApi::renameItem(const QString &fid, const QString &newName, QString &err) {
    QJsonObject body;
    body["fid"] = fid;
    body["file_name"] = newName;
    QJsonObject root;
    return apiCall("POST", "/file/rename", {}, &body, root, err);
}

bool QuarkApi::moveItem(const QString &fid, const QString &dstParentFid, QString &err) {
    QJsonObject body;
    body["action_type"] = 1;
    body["exclude_fids"] = QJsonArray();
    body["filelist"] = QJsonArray{fid};
    body["to_pdir_fid"] = dstParentFid;
    QJsonObject root;
    return apiCall("POST", "/file/move", {}, &body, root, err);
}

bool QuarkApi::removeItems(const QStringList &fids, QString &err) {
    QJsonObject body;
    body["action_type"] = 1;
    body["exclude_fids"] = QJsonArray();
    body["filelist"] = QJsonArray::fromStringList(fids);
    QJsonObject root;
    return apiCall("POST", "/file/delete", {}, &body, root, err);
}

bool QuarkApi::memberInfo(MemberInfo &out, QString &err) {
    QList<QPair<QString, QString>> q = {
        {"fetch_subscribe", "false"},
        {"_ch", "home"},
        {"fetch_identity", "false"},
    };
    QJsonObject root;
    if (!apiCall("GET", "/member", q, nullptr, root, err)) return false;
    QJsonObject d = root.value("data").toObject();
    out.total = (qint64)d.value("total_capacity").toDouble();
    out.used = (qint64)d.value("use_capacity").toDouble();
    out.memberType = d.value("member_type").toString();
    qint64 exp = (qint64)d.value("exp_at").toDouble();
    if (out.memberType == "EXP_SVIP" || out.memberType == "SVIP") {
        qint64 e2 = (qint64)d.value("exp_svip_exp_at").toDouble();
        if (e2 > 0) exp = e2;
    }
    out.expireAt = exp;
    return true;
}

bool QuarkApi::downloadUrl(const QString &fid, QString &url, QString &err) {
    QJsonObject body;
    body["fids"] = QJsonArray{fid};
    QJsonObject root;
    if (!apiCall("POST", "/file/download", {}, &body, root, err)) return false;
    QJsonArray arr = root.value("data").toArray();
    if (arr.isEmpty()) { err = "未获取到下载链接"; return false; }
    url = arr.at(0).toObject().value("download_url").toString();
    if (url.isEmpty()) { err = "下载链接为空"; return false; }
    return true;
}

bool QuarkApi::uploadPre(const QString &parentFid, const QString &name, qint64 size, const QString &mime,
                         PreInfo &out, QString &err) {
    qint64 now = QDateTime::currentMSecsSinceEpoch();
    QJsonObject body;
    body["ccp_hash_update"] = true;
    body["dir_name"] = "";
    body["file_name"] = name;
    body["format_type"] = mime;
    body["l_created_at"] = now;
    body["l_updated_at"] = now;
    body["pdir_fid"] = parentFid;
    body["size"] = size;
    QJsonObject root;
    if (!apiCall("POST", "/file/upload/pre", {}, &body, root, err)) return false;
    QJsonObject d = root.value("data").toObject();
    QJsonObject meta = root.value("metadata").toObject();
    out = PreInfo();
    out.taskId = d.value("task_id").toString();
    out.finish = d.value("finish").toBool(false);
    out.uploadId = d.value("upload_id").toString();
    out.objKey = d.value("obj_key").toString();
    out.uploadUrl = d.value("upload_url").toString();
    out.fid = d.value("fid").toString();
    out.bucket = d.value("bucket").toString();
    out.authInfo = d.value("auth_info").toString();
    QJsonObject cb = d.value("callback").toObject();
    out.callbackUrl = cb.value("callbackUrl").toString();
    out.callbackBody = cb.value("callbackBody").toString();
    out.partSize = meta.value("part_size").toInt(4 * 1024 * 1024);
    if (out.partSize <= 0) out.partSize = 4 * 1024 * 1024;
    return true;
}

bool QuarkApi::uploadHash(const QString &taskId, const QString &md5, const QString &sha1, bool &finish, QString &err) {
    QJsonObject body;
    body["md5"] = md5;
    body["sha1"] = sha1;
    body["task_id"] = taskId;
    QJsonObject root;
    if (!apiCall("POST", "/file/update/hash", {}, &body, root, err)) return false;
    finish = root.value("data").toObject().value("finish").toBool(false);
    return true;
}

bool QuarkApi::uploadAuth(const PreInfo &pre, const QString &authMeta, QString &authKey, QString &err) {
    QJsonObject body;
    body["auth_info"] = pre.authInfo;
    body["auth_meta"] = authMeta;
    body["task_id"] = pre.taskId;
    QJsonObject root;
    if (!apiCall("POST", "/file/upload/auth", {}, &body, root, err)) return false;
    authKey = root.value("data").toObject().value("auth_key").toString();
    if (authKey.isEmpty()) { err = "获取上传授权失败"; return false; }
    return true;
}

bool QuarkApi::uploadPart(const PreInfo &pre, const QString &mime, int partNumber, const QString &filePath,
                          qint64 offset, qint64 len, std::atomic<bool> *cancel,
                          std::function<void(qint64)> onBytes, QString &etag, QString &err) {
    if (cancel && cancel->load()) { err = "已取消"; return false; }
    QString ts = httpDate();
    QString ossUa = QString::fromLatin1(OSS_UA);
    QString authMeta = "PUT\n\n" + mime + "\n" + ts + "\n" + ts + "\n"
                       "x-oss-date:" + ts + "\n"
                       "x-oss-user-agent:" + ossUa + "\n"
                       "/" + pre.bucket + "/" + pre.objKey + "?partNumber=" + QString::number(partNumber) +
                       "&uploadId=" + pre.uploadId;
    QString authKey;
    if (!uploadAuth(pre, authMeta, authKey, err)) return false;

    QUrl uu(pre.uploadUrl);
    QUrl url;
    url.setScheme("https");
    url.setHost(pre.bucket + "." + uu.host());
    url.setPath("/" + pre.objKey);
    QUrlQuery q;
    q.addQueryItem("partNumber", QString::number(partNumber));
    q.addQueryItem("uploadId", pre.uploadId);
    url.setQuery(q);

    FILE *fp = fopen(filePath.toLocal8Bit().constData(), "rb");
    if (!fp) { err = "无法读取本地文件"; return false; }
    if (fseeko(fp, offset, SEEK_SET) != 0) { fclose(fp); err = "定位文件偏移失败"; return false; }
    ReadCtx rctx;
    rctx.fp = fp;
    rctx.remaining = len;
    rctx.cancel = cancel;
    rctx.onBytes = onBytes;
    ProgressCtx pctx;
    pctx.cancel = cancel;

    QStringList headers = {
        "Authorization: " + authKey,
        "Content-Type: " + mime,
        "Referer: https://pan.quark.cn/",
        "x-oss-date: " + ts,
        "x-oss-user-agent: " + ossUa,
    };
    const int partTimeout = (int)qBound<qint64>(180, len / 16384 + 120, 3600);
    HttpResult r = httpDo("PUT", url.toString(), headers, nullptr, partTimeout, true, nullptr, &rctx, (curl_off_t)len, &pctx);
    fclose(fp);
    if (!r.err.isEmpty()) { err = r.err; return false; }
    if (r.status != 200) {
        err = QString("分片 %1 上传失败（HTTP %2）：%3").arg(partNumber).arg(r.status).arg(QString::fromUtf8(r.body.left(200)));
        return false;
    }
    etag = r.etag;
    return true;
}

bool QuarkApi::uploadCommit(const PreInfo &pre, const QStringList &etags, QString &err) {
    QString body = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<CompleteMultipartUpload>\n";
    for (int i = 0; i < etags.size(); ++i) {
        body += "<Part>\n<PartNumber>" + QString::number(i + 1) + "</PartNumber>\n<ETag>" + etags.at(i) + "</ETag>\n</Part>\n";
    }
    body += "</CompleteMultipartUpload>";
    QByteArray bodyBytes = body.toUtf8();
    QString cmd5 = QCryptographicHash::hash(bodyBytes, QCryptographicHash::Md5).toBase64();
    QString callbackJson = "{\"callbackUrl\":" + jsonQuote(pre.callbackUrl) +
                           ",\"callbackBody\":" + jsonQuote(pre.callbackBody) + "}";
    QString cb64 = callbackJson.toUtf8().toBase64();
    QString ts = httpDate();
    QString ossUa = QString::fromLatin1(OSS_UA);
    QString authMeta = "POST\n" + cmd5 + "\napplication/xml\n" + ts + "\n"
                       "x-oss-callback:" + cb64 + "\n"
                       "x-oss-date:" + ts + "\n"
                       "x-oss-user-agent:" + ossUa + "\n"
                       "/" + pre.bucket + "/" + pre.objKey + "?uploadId=" + pre.uploadId;
    QString authKey;
    if (!uploadAuth(pre, authMeta, authKey, err)) return false;

    QUrl uu(pre.uploadUrl);
    QUrl url;
    url.setScheme("https");
    url.setHost(pre.bucket + "." + uu.host());
    url.setPath("/" + pre.objKey);
    QUrlQuery q;
    q.addQueryItem("uploadId", pre.uploadId);
    url.setQuery(q);

    QStringList headers = {
        "Authorization: " + authKey,
        "Content-MD5: " + cmd5,
        "Content-Type: application/xml",
        "Referer: https://pan.quark.cn/",
        "x-oss-callback: " + cb64,
        "x-oss-date: " + ts,
        "x-oss-user-agent: " + ossUa,
    };
    HttpResult r = httpDo("POST", url.toString(), headers, &bodyBytes, 120);
    if (!r.err.isEmpty()) { err = r.err; return false; }
    if (r.status != 200) {
        err = QString("合并文件失败（HTTP %1）：%2").arg(r.status).arg(QString::fromUtf8(r.body.left(200)));
        return false;
    }
    return true;
}

bool QuarkApi::uploadFinish(const PreInfo &pre, QString &err) {
    QJsonObject body;
    body["obj_key"] = pre.objKey;
    body["task_id"] = pre.taskId;
    QJsonObject root;
    return apiCall("POST", "/file/upload/finish", {}, &body, root, err);
}

bool QuarkApi::fetchToMemory(const QString &url, qint64 maxBytes, QByteArray &out, QString &err) {
    WriteCtx wctx;
    wctx.buf = &out;
    wctx.maxBytes = maxBytes;
    QStringList headers = {
        "Cookie: " + cookie(),
        "Referer: https://pan.quark.cn",
        "User-Agent: " + quarkUa(),
    };
    HttpResult r = httpDo("GET", url, headers, nullptr, 60, true, &wctx);
    if (!r.err.isEmpty()) { err = r.err; return false; }
    if (r.status != 200) { err = QString("下载失败（HTTP %1）").arg(r.status); return false; }
    return true;
}

bool QuarkApi::downloadRangeMem(const QString &url, qint64 offset, qint64 len, QByteArray &out, QString &err) {
    out.clear();
    WriteCtx wctx;
    wctx.buf = &out;
    wctx.maxBytes = len + 1;
    QString range = QString("bytes=%1-%2").arg(offset).arg(offset + len - 1);
    QStringList headers = {
        "Cookie: " + cookie(),
        "Referer: https://pan.quark.cn",
        "User-Agent: " + quarkUa(),
        "Range: " + range,
    };
    HttpResult r = httpDo("GET", url, headers, nullptr, 60, true, &wctx);
    if (!r.err.isEmpty()) { err = r.err; return false; }
    if (r.status != 200 && r.status != 206) { err = QString("范围下载失败（HTTP %1）").arg(r.status); return false; }
    if (out.size() < len) { err = QString("范围下载不完整（%1/%2）").arg(out.size()).arg(len); return false; }
    if (out.size() > len) out.truncate((int)len);
    return true;
}

bool QuarkApi::downloadRange(const QString &url, qint64 offset, qint64 len, int fd,
                             std::atomic<bool> *cancel, std::function<void(qint64)> onBytes, QString &err) {
    WriteCtx wctx;
    wctx.fd = fd;
    wctx.baseOffset = offset;
    wctx.onBytes = onBytes;
    ProgressCtx pctx;
    pctx.cancel = cancel;
    QString range = QString("bytes=%1-%2").arg(offset).arg(offset + len - 1);
    QStringList headers = {
        "Cookie: " + cookie(),
        "Referer: https://pan.quark.cn",
        "User-Agent: " + quarkUa(),
        "Range: " + range,
    };
    const int rangeTimeout = (int)qBound<qint64>(180, len / 16384 + 120, 3600);
    HttpResult r = httpDo("GET", url, headers, nullptr, rangeTimeout, true, &wctx, nullptr, -1, &pctx);
    if (!r.err.isEmpty()) { err = r.err; return false; }
    if (r.status == 200 && offset > 0) { err = "下载服务器不支持分段请求"; return false; }
    if (r.status != 200 && r.status != 206) { err = QString("下载失败（HTTP %1）").arg(r.status); return false; }
    if (wctx.written < len) { err = QString("下载数据不完整（%1/%2）").arg(wctx.written).arg(len); return false; }
    return true;
}
