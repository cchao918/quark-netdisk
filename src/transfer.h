#pragma once
#include "quarkapi.h"
#include <QObject>
#include <QThreadPool>
#include <QMutex>
#include <QHash>
#include <QSet>
#include <QMap>
#include <QSharedPointer>
#include <atomic>
class QTimer;

struct TransferTask {
    enum Kind { Upload = 0, Download = 1 };
    enum State { Waiting = 0, Running = 1, Done = 2, Failed = 3, Canceled = 4, Paused = 5 };

    int id = 0;
    int kind = Upload;
    int state = Waiting;
    QString name;      // 显示名称（文件夹上传为相对路径）
    QString phase;     // 当前阶段文字
    QString error;
    qint64 size = 0;
    qint64 done = 0;

    // 上传
    QString sourcePath;
    QString remoteParentFid;
    QString remoteName;
    QString md5;
    QString sha1;
    QString cachePath;
    QString mime;
    int autoRetryCount = 0;
    qint64 lastActivityMs = 0;

    // 下载
    QString remoteFid;
    QString downloadUrl;
    QString destPath;
    QSet<int> doneChunks;
};

struct PreparedUpload {
    QString localPath;
    QString remoteParentFid;
    QString remoteName;
    QString displayName;
};

struct PreparedDownload {
    QString fid;
    QString name;
    qint64 size = 0;
    QString displayName;
    QString destPath;
};

class TransferManager : public QObject {
    Q_OBJECT
public:
    static TransferManager &instance();

    int enqueueUploadFile(const QString &localPath, const QString &parentFid,
                          const QString &displayName = QString());
    int enqueueUploadFileExact(const QString &localPath, const QString &parentFid,
                               const QString &remoteName, const QString &displayName = QString());
    void enqueueUploadPaths(const QStringList &paths, const QString &parentFid);
    void enqueuePreparedUploadFiles(const QVector<PreparedUpload> &files);
    void enqueueDownloadSelection(const QVector<QuarkFile> &items, const QString &targetDir);
    void enqueuePreparedDownloadFiles(const QVector<PreparedDownload> &files, const QString &targetDir);

    void cancelTask(int id);
    void pauseTask(int id);
    void resumeTask(int id);
    void retryTask(int id);
    void removeTask(int id);
    void removeFinished();
    void cleanCacheDir();
    void saveTasksState();
    int restoreTasksState();
    void waitForRunningStop(int timeoutMs = 5000);

    QVector<TransferTask> snapshot();
    int activeCount();
    QSharedPointer<std::atomic<bool>> cancelFlag(int id);
    bool isTaskRunningOrWaiting(int id);
    bool isPaused(int id);
    void setPaused(int id);
    bool isChunkDone(int id, int idx);
    void markChunkDone(int id, int idx);

    // 供传输线程调用
    void updateTask(int id, const std::function<void(TransferTask &)> &fn);
    TransferTask taskCopy(int id);
    bool taskExists(int id);
    void addProgress(int id, qint64 delta);
    void setDone(int id, qint64 done);
    void setPhase(int id, const QString &phase);
    void setRunning(int id);
    void setDoneState(int id, const QString &phase, const QString &error = QString());
    void failOrAutoRetry(int id, const QString &error);
    void setFailed(int id, const QString &error);
    void setCanceled(int id);
    bool consumeStalledAbort(int id);
    QString reserveRemoteFileName(const QString &parentFid, const QString &desiredName);
    QString ensureRemoteDir(const QString &parentFid, const QString &desiredName, QString &err);
    void invalidateRemoteListing(const QString &parentFid);

signals:
    void tasksChanged();
    void directoryChanged(const QString &parentFid);
    void statusMessage(const QString &msg);

private:
    TransferManager();
    void startJob(int id, int kind);
    void checkStalledTasks();
    void ensureRemoteListingLoaded(const QString &parentFid);
    QString reserveLocalPath(const QString &dir, const QString &name);

    QMutex m_mutex;
    QMap<int, TransferTask> m_tasks;
    QHash<int, QSharedPointer<std::atomic<bool>>> m_cancel;
    int m_nextId = 1;

    QHash<QString, QSet<QString>> m_remoteTaken;   // parentFid -> 已占用名称
    QHash<QString, QHash<QString, QString>> m_remoteDirs; // parentFid -> name -> dirFid
    QSet<QString> m_loadedRemote;

    QSet<QString> m_localReserved;
    QSet<int> m_paused;
    QSet<int> m_stalledAbort;

    QThreadPool m_uploadPool;
    QThreadPool m_largeUploadPool;
    QThreadPool m_hugeUploadPool;
    QThreadPool m_downloadPool;
    QThreadPool m_prepPool;
    QTimer *m_watchdogTimer = nullptr;
};
