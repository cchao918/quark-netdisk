#pragma once
#include <QString>
#include <QStringList>
#include <QVector>
#include <QJsonObject>
#include <QMutex>
#include <atomic>
#include <functional>

struct QuarkFile {
    QString fid;
    QString name;
    bool dir = false;
    qint64 size = 0;
    qint64 updatedAt = 0;
    int category = 0;
    QString formatType;
};

struct MemberInfo {
    qint64 total = 0;
    qint64 used = 0;
    QString memberType;
    qint64 expireAt = 0;
};

struct PreInfo {
    QString taskId;
    QString uploadId;
    QString objKey;
    QString uploadUrl;
    QString bucket;
    QString authInfo;
    QString callbackUrl;
    QString callbackBody;
    QString fid;
    int partSize = 4 * 1024 * 1024;
    bool finish = false;
};

class QuarkApi {
public:
    static QuarkApi &instance();

    bool refreshCookieFromOpenList(QString *err = nullptr);
    QString cookie();

    bool listDir(const QString &fid, QVector<QuarkFile> &out, QString &err);
    bool makeDir(const QString &parentFid, const QString &name, QString &newFid, QString &err);
    bool renameItem(const QString &fid, const QString &newName, QString &err);
    bool moveItem(const QString &fid, const QString &dstParentFid, QString &err);
    bool removeItems(const QStringList &fids, QString &err);
    bool memberInfo(MemberInfo &out, QString &err);
    bool downloadUrl(const QString &fid, QString &url, QString &err);

    bool uploadPre(const QString &parentFid, const QString &name, qint64 size, const QString &mime,
                   PreInfo &out, QString &err);
    bool uploadHash(const QString &taskId, const QString &md5, const QString &sha1, bool &finish, QString &err);
    bool uploadPart(const PreInfo &pre, const QString &mime, int partNumber, const QString &filePath,
                    qint64 offset, qint64 len, std::atomic<bool> *cancel,
                    std::function<void(qint64)> onBytes, QString &etag, QString &err);
    bool uploadCommit(const PreInfo &pre, const QStringList &etags, QString &err);
    bool uploadFinish(const PreInfo &pre, QString &err);
    bool fetchToMemory(const QString &url, qint64 maxBytes, QByteArray &out, QString &err);
    bool downloadRange(const QString &url, qint64 offset, qint64 len, int fd,
                       std::atomic<bool> *cancel, std::function<void(qint64)> onBytes, QString &err);
    bool downloadRangeMem(const QString &url, qint64 offset, qint64 len, QByteArray &out, QString &err);

    static QString quarkUa();

private:
    QuarkApi();
    bool apiCall(const QString &method, const QString &path, const QList<QPair<QString, QString>> &query,
                 const QJsonObject *body, QJsonObject &out, QString &err, bool retryAuth = true);
    bool uploadAuth(const PreInfo &pre, const QString &authMeta, QString &authKey, QString &err);
    void mergeSetCookies(const QStringList &cookies);
    QString cookieValue(const QString &name);
    QString m_cookie;
    QMutex m_mutex;
};
