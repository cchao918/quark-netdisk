#pragma once
#include <QObject>
#include <QVector>
#include <QList>
#include <QHash>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QFileSystemWatcher>
#include <QThreadPool>
#include <atomic>
#include <memory>
#include "config.h"

struct SyncGroupStatus {
    QString state;   // disabled / idle / checking / pending / uptodate / syncing / error
    QString text;
    bool enabled = true;
};

class SyncManager : public QObject {
    Q_OBJECT
public:
    static SyncManager &instance();

    void start();
    void shutdown();

    QVector<SyncGroup> groups() const;
    SyncGroup groupById(const QString &id) const;
    SyncGroupStatus status(const QString &id) const;
    bool autoSync() const;
    void setAutoSync(bool on);

    bool addGroup(const SyncGroup &g, QString *err = nullptr);
    bool updateGroup(const SyncGroup &g, QString *err = nullptr);
    void removeGroup(const QString &id);
    void setGroupEnabled(const QString &id, bool enabled);

    void checkAll();
    void checkAndSyncAll();
    void syncGroups(const QStringList &ids);
    void refreshWatcher();

public slots:
    void onJobFinished(const QString &groupId, bool ok, const QString &error, bool executed,
                       bool changed, int toUpload, int toDelete, int toMkdir,
                       qint64 uploadBytes, int doneUploads, int failedUploads,
                       int skippedUnreadable = 0);

signals:
    void groupsChanged();
    void statusChanged();
    void statusMessage(const QString &msg);

private:
    SyncManager();
    struct QueuedJob { QString id; bool execute = false; };
    void enqueueJob(const QString &id, bool execute);
    void startNextJob();
    void updateStatus(const QString &id, const QString &state, const QString &text);
    void saveConfig();
    void scheduleAutoCheck(int delayMs);
    void onWatcherFired();
    void applyGroupsFromConfig();
    static QString normalizeRemotePath(const QString &p);

    QVector<SyncGroup> m_groups;
    QHash<QString, SyncGroupStatus> m_status;
    QThreadPool m_pool;
    QThreadPool m_watchPool;
    std::atomic<int> m_watchGen{0};
    QList<QueuedJob> m_queue;
    bool m_running = false;
    QTimer m_periodicTimer;
    QTimer m_debounceTimer;
    QFileSystemWatcher m_watcher;
    QHash<QString, QSet<QString>> m_watchToGroups;
    QSet<QString> m_dirtyGroups;
    bool m_started = false;
    std::shared_ptr<std::atomic<bool>> m_currentAbort;
};
