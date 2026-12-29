#pragma once
#include <QMainWindow>
#include <QVector>
#include <QHash>
#include <QListWidget>
#include <QLineEdit>
#include <QLabel>
#include <QProgressBar>
#include <QTableView>
#include <QTableWidget>
#include <QAbstractTableModel>
#include <QSortFilterProxyModel>
#include <QPushButton>
#include <QToolButton>
#include <QSplitter>
#include <QSystemTrayIcon>
#include "quarkapi.h"

class QTabWidget;
class QCheckBox;
class QMenu;
class QAction;
class QCloseEvent;
class QTimer;

class FileTableModel : public QAbstractTableModel {
    Q_OBJECT
public:
    explicit FileTableModel(QObject *parent = nullptr);
    void setFiles(const QVector<QuarkFile> &files);
    const QVector<QuarkFile> &files() const { return m_files; }
    const QuarkFile &fileAt(int row) const { return m_files.at(row); }
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

private:
    QVector<QuarkFile> m_files;
    mutable QHash<QString, QIcon> m_iconCache;
};

class FileProxyModel : public QSortFilterProxyModel {
    Q_OBJECT
public:
    explicit FileProxyModel(QObject *parent = nullptr);
    void setSearchText(const QString &text) { m_search = text; invalidateFilter(); }
protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override;
private:
    QString m_search;
};

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow(QWidget *parent = nullptr);
    void startMinimized();

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private slots:
    void goBack();
    void goForward();
    void goUp();
    void refreshCurrent();
    void onBreadcrumbLink(const QString &link);
    void onFileDoubleClicked(const QModelIndex &index);
    void onFileContextMenu(const QPoint &pos);
    void onSidebarItemClicked(QListWidgetItem *item);
    void uploadFiles();
    void uploadFolder();
    void newFolder();
    void downloadSelected();
    void renameSelected();
    void deleteSelected();
    void openSettings();
    void onTasksChanged();
    void onProgressTick();
    void onDirectoryChanged(const QString &fid);
    void onStatusMessage(const QString &msg);
    void onSearchChanged(const QString &text);
    void refreshCapacity();
    void expandTransferPanel();
    void refreshSyncList();
    void onAutoSyncToggled(bool on);
    void addSyncGroup();
    void editSyncGroup();
    void deleteSyncGroup();
    void onSyncSelectionChanged();
    void checkAllSyncGroups();
    void syncSelectedGroups();
    void manualSyncFromTray();
    void toggleWindowVisibility();
    void quitApplication();
    void onTrayActivated(QSystemTrayIcon::ActivationReason reason);

private:
    enum TaskFilter { FilterAll = 0, FilterActive, FilterDone, FilterFailed, FilterCanceled };
    struct PathEntry { QString fid; QString name; };
    void navigateTo(const QString &fid, const QString &name);
    void resetTo(const QString &fid, const QString &name);
    void loadCurrent();
    void buildSidebar();
    void updateNavButtons();
    void updateBreadcrumb();
    void showApiError(const QString &title, const QString &err);
    void previewFile(const QuarkFile &f);
    QVector<QuarkFile> selectedFiles() const;
    void rebuildTransferTable();
    void setTransferCollapsed(bool collapsed);
    void saveLastPath();
    void updateShortcuts(const QVector<QuarkFile> &rootFiles);
    void handleTaskAction(int id);
    void handleTaskPrimaryAction(int id);
    void handleTaskCancelAction(int id);
    void pauseAllTasks();
    void resumeAllTasks();
    void cancelAllTasks();
    void triggerShutdownAfterDone();
    void showTaskContextMenu(const QPoint &pos);
    void setTaskFilter(TaskFilter f);
    QWidget *createSyncPage();
    void setupTray();
    void updateSyncSelectionButtons();

    FileTableModel *m_fileModel = nullptr;
    FileProxyModel *m_proxy = nullptr;
    QTableView *m_fileView = nullptr;
    QLabel *m_breadcrumb = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QToolButton *m_backBtn = nullptr;
    QToolButton *m_forwardBtn = nullptr;
    QToolButton *m_upBtn = nullptr;
    QListWidget *m_sidebar = nullptr;
    QLabel *m_capUsed = nullptr;
    QLabel *m_capMember = nullptr;
    QProgressBar *m_capBar = nullptr;
    QListWidget *m_shortcutList = nullptr;

    QVector<PathEntry> m_path;
    int m_pathPos = -1;
    bool m_loading = false;

    QWidget *m_transferPanel = nullptr;
    QTableWidget *m_taskTable = nullptr;
    QLabel *m_speedSummary = nullptr;
    QPushButton *m_filterAllBtn = nullptr;
    QPushButton *m_filterActiveBtn = nullptr;
    QPushButton *m_filterDoneBtn = nullptr;
    QPushButton *m_filterFailedBtn = nullptr;
    QPushButton *m_filterCanceledBtn = nullptr;
    TaskFilter m_taskFilter = FilterAll;
    QPushButton *m_collapseBtn = nullptr;
    QWidget *m_shutdownBar = nullptr;
    QCheckBox *m_shutdownCheck = nullptr;
    QTimer *m_shutdownTimer = nullptr;
    bool m_shutdownArmed = false;
    bool m_shutdownTriggered = false;
    qint64 m_lastTasksStateSaveMs = 0;
    bool m_transferCollapsed = false;
    QHash<int, int> m_rowOfTask;
    QHash<int, qint64> m_lastDone;
    QHash<int, qint64> m_lastTickMs;
    QHash<int, double> m_speedSmoothed;

    QTabWidget *m_tabs = nullptr;
    QWidget *m_syncPage = nullptr;
    QListWidget *m_syncList = nullptr;
    QCheckBox *m_autoSyncBox = nullptr;
    QPushButton *m_syncEditBtn = nullptr;
    QPushButton *m_syncDelBtn = nullptr;
    QPushButton *m_syncSelectedBtn = nullptr;
    QHash<QString, QLabel *> m_syncStatusLabels;
    QTimer *m_dirReloadTimer = nullptr;
    QTimer *m_tasksRebuildTimer = nullptr;
    bool m_pendingDirReload = false;
    QSplitter *m_mainSplitter = nullptr;
    int m_transferExpandedHeight = 260;

    QSystemTrayIcon *m_tray = nullptr;
    QMenu *m_trayMenu = nullptr;
    QAction *m_trayToggleAction = nullptr;
    bool m_quitRequested = false;
    bool m_trayHintShown = false;
};


QString appStyleSheet();
