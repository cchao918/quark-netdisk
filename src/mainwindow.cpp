#include "mainwindow.h"
#include "transfer.h"
#include "config.h"
#include <QApplication>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QFileDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QMenu>
#include <QAction>
#include <QTimer>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QProcess>
#include <QDialog>
#include <QCheckBox>
#include <QSpinBox>
#include <QScrollArea>
#include <QPlainTextEdit>
#include <QHeaderView>
#include <QStyle>
#include <QFrame>
#include <QMimeDatabase>
#include <QStatusBar>
#include <QTabWidget>
#include <QSystemTrayIcon>
#include <QCloseEvent>
#include <QUuid>
#include <QSignalBlocker>
#include <QCoreApplication>
#include "syncmanager.h"
#include <algorithm>

QString appStyleSheet() {
    return QStringLiteral(R"QSS(
* { font-family: "Noto Sans CJK SC", "Source Han Sans SC", "WenQuanYi Micro Hei", "Microsoft YaHei", sans-serif; font-size: 13px; }
QMainWindow, QDialog { background: #f5f7fb; color: #1f2329; }
#TopBar { background: #ffffff; border-bottom: 1px solid #e4e8f0; }
#Sidebar { background: #ffffff; border-right: 1px solid #e4e8f0; }
#TransferPanel { background: #ffffff; border-top: 1px solid #e4e8f0; }
#BrandTitle { font-size: 19px; font-weight: 700; color: #1f2329; }
#SectionTitle { font-size: 14px; font-weight: 600; color: #1f2329; }
#Muted { color: #7a8494; }
#CapCard { background: #f6f8fd; border: 1px solid #e2e9f8; border-radius: 10px; }
#CapText { color: #3a4252; font-size: 12px; }
QPushButton { background: #ffffff; border: 1px solid #d5dbe5; border-radius: 6px; padding: 6px 14px; color: #1f2329; }
QPushButton:hover { border-color: #3b7cff; color: #2b5cff; }
QPushButton:pressed { background: #eef3ff; }
QPushButton:disabled { color: #b6bdc9; border-color: #e6e9ef; background: #fafbfc; }
QPushButton#PrimaryBtn { background: #3b7cff; color: #ffffff; border: 1px solid #3b7cff; font-weight: 600; }
QPushButton#PrimaryBtn:hover { background: #2b66e8; border-color: #2b66e8; }
QPushButton#DangerBtn { background: #e5484d; color: #ffffff; border: 1px solid #e5484d; }
QToolButton#NavBtn { background: #ffffff; border: 1px solid #d5dbe5; border-radius: 6px; font-size: 15px; }
QToolButton#NavBtn:hover { border-color: #3b7cff; color: #2b5cff; }
QToolButton#NavBtn:disabled { color: #c2c8d2; border-color: #e8ebf0; }
QLineEdit { background: #ffffff; border: 1px solid #d5dbe5; border-radius: 6px; padding: 6px 10px; selection-background-color: #3b7cff; }
QLineEdit:focus { border-color: #3b7cff; }
QTableView { background: #ffffff; border: 1px solid #e4e8f0; border-radius: 8px; gridline-color: transparent; selection-background-color: #e8f0ff; selection-color: #1f2329; outline: none; }
QTableView::item { padding: 4px 8px; border: none; }
QTableView::item:hover { background: #f3f7ff; }
QHeaderView::section { background: #fafbfd; border: none; border-bottom: 1px solid #e9edf3; padding: 7px 8px; color: #6b7280; font-weight: 600; }
QListWidget { background: transparent; border: none; outline: none; }
QListWidget::item { padding: 8px 10px; border-radius: 6px; margin: 1px 0; }
QListWidget::item:hover { background: #f3f6fb; }
QListWidget::item:selected { background: #e8f0ff; color: #2b5cff; }
QProgressBar { border: none; background: #e9edf5; border-radius: 4px; text-align: center; color: #1f2329; font-size: 11px; }
QProgressBar::chunk { background: #3b7cff; border-radius: 4px; }
#CapBar { background: #e4eaf4; border-radius: 4px; }
#CapBar::chunk { background: #3b7cff; border-radius: 4px; }
QSplitter::handle { background: #e9edf3; }
QSplitter::handle:hover { background: #c9d4e8; }
QSplitter#MainSplitter::handle:vertical { height: 8px; background: #dbe2ee; }
QSplitter#MainSplitter::handle:vertical:hover, QSplitter#MainSplitter::handle:vertical:pressed { background: #9bbdf7; }
QPushButton#FilterTitle { border: none; background: transparent; padding: 2px 0px; margin: 0px; font-size: 14px; font-weight: 600; color: #1f2329; }
QPushButton#FilterTitle:hover { color: #2b5cff; }
QPushButton#FilterTitle[active="true"] { color: #2b5cff; }
QPushButton#FilterBtn { border: none; background: transparent; padding: 2px 6px; margin: 0px; font-size: 13px; color: #6b7280; }
QPushButton#FilterBtn:hover { color: #2b5cff; }
QPushButton#FilterBtn[active="true"] { color: #2b5cff; font-weight: 600; background: #eaf1ff; border-radius: 4px; }
QStatusBar { background: #f5f7fb; color: #6b7280; }
QMenu { background: #ffffff; border: 1px solid #dfe4ec; padding: 4px; }
QMenu::item { padding: 6px 22px; border-radius: 4px; }
QMenu::item:selected { background: #e8f0ff; color: #2b5cff; }
QTabWidget::pane { border: none; }
QTabBar::tab { background: #eef2f9; color: #4b5563; padding: 8px 22px; border-top-left-radius: 8px; border-top-right-radius: 8px; margin-right: 4px; min-width: 80px; }
QTabBar::tab:selected { background: #ffffff; color: #2b5cff; font-weight: 600; }
QTabBar::tab:hover:!selected { background: #e4ebfa; }
)QSS");
}

static QString humanSize(qint64 bytes) {
    if (bytes < 0) return "-";
    static const char *units[] = {"B", "KB", "MB", "GB", "TB", "PB"};
    double v = (double)bytes;
    int u = 0;
    while (v >= 1024.0 && u < 5) { v /= 1024.0; ++u; }
    if (u == 0) return QString::number(bytes) + " B";
    return QString::number(v, 'f', v >= 100 ? 1 : 2) + " " + units[u];
}

static QString autostartFilePath() {
    return QDir::homePath() + "/.config/autostart/quark-netdisk.desktop";
}

static bool isAutostartEnabled() {
    return QFileInfo::exists(autostartFilePath());
}

static void setAutostartEnabled(bool on) {
    QString p = autostartFilePath();
    if (!on) { QFile::remove(p); return; }
    QDir().mkpath(QFileInfo(p).absolutePath());
    QString exe = QCoreApplication::applicationFilePath();
    QString iconPath = QDir::homePath() + "/.local/share/icons/hicolor/256x256/apps/quark-netdisk.png";
    QFile f(p);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QString txt = QString("[Desktop Entry]\nType=Application\nName=夸克网盘\nComment=夸克网盘客户端（后台自动同步）\nExec=\"%1\" --minimized\nIcon=%2\nTerminal=false\nX-GNOME-Autostart-enabled=true\n").arg(exe, iconPath);
        f.write(txt.toUtf8());
    }
}

static QString formatTime(qint64 ms) {
    if (ms <= 0) return "-";
    return QDateTime::fromMSecsSinceEpoch(ms).toString("yyyy-MM-dd HH:mm");
}

static QIcon iconForName(const QString &name) {
    static QHash<QString, QString> map = {
        {"jpg", "image-x-generic"}, {"jpeg", "image-x-generic"}, {"png", "image-x-generic"},
        {"gif", "image-x-generic"}, {"bmp", "image-x-generic"}, {"webp", "image-x-generic"},
        {"mp4", "video-x-generic"}, {"mkv", "video-x-generic"}, {"avi", "video-x-generic"},
        {"mov", "video-x-generic"}, {"flv", "video-x-generic"}, {"wmv", "video-x-generic"},
        {"mp3", "audio-x-generic"}, {"flac", "audio-x-generic"}, {"wav", "audio-x-generic"},
        {"ape", "audio-x-generic"}, {"aac", "audio-x-generic"}, {"m4a", "audio-x-generic"},
        {"pdf", "application-pdf"}, {"doc", "x-office-document"}, {"docx", "x-office-document"},
        {"xls", "x-office-spreadsheet"}, {"xlsx", "x-office-spreadsheet"}, {"csv", "x-office-spreadsheet"},
        {"ppt", "x-office-presentation"}, {"pptx", "x-office-presentation"},
        {"zip", "package-x-generic"}, {"rar", "package-x-generic"}, {"7z", "package-x-generic"},
        {"tar", "package-x-generic"}, {"gz", "package-x-generic"}, {"bz2", "package-x-generic"},
        {"txt", "text-x-generic"}, {"md", "text-x-generic"}, {"json", "text-x-generic"},
        {"log", "text-x-generic"}, {"xml", "text-x-generic"}, {"yml", "text-x-generic"},
        {"yaml", "text-x-generic"}, {"py", "text-x-generic"}, {"cpp", "text-x-generic"},
        {"h", "text-x-generic"}, {"sh", "text-x-generic"}, {"exe", "application-x-executable"},
        {"iso", "application-x-cd-image"}, {"apk", "package-x-generic"}, {"deb", "package-x-generic"},
        {"epub", "x-office-document"}, {"mobi", "x-office-document"}, {"torrent", "text-x-generic"},
    };
    int dot = name.lastIndexOf('.');
    QString ext = dot > 0 ? name.mid(dot + 1).toLower() : QString();
    QString iconName = map.value(ext, "text-x-generic");
    QIcon ic = QIcon::fromTheme(iconName);
    if (ic.isNull()) ic = QIcon::fromTheme("text-x-generic");
    return ic;
}

FileTableModel::FileTableModel(QObject *parent) : QAbstractTableModel(parent) {}

void FileTableModel::setFiles(const QVector<QuarkFile> &files) {
    beginResetModel();
    m_files = files;
    m_iconCache.clear();
    endResetModel();
}

int FileTableModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : m_files.size();
}

int FileTableModel::columnCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : 3;
}

QVariant FileTableModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_files.size()) return QVariant();
    const QuarkFile &f = m_files.at(index.row());
    if (role == Qt::DisplayRole) {
        switch (index.column()) {
            case 0: return f.name;
            case 1: return f.dir ? QString("—") : humanSize(f.size);
            case 2: return formatTime(f.updatedAt);
        }
    } else if (role == Qt::DecorationRole && index.column() == 0) {
        if (f.dir) return QIcon::fromTheme("folder", QApplication::style()->standardIcon(QStyle::SP_DirIcon));
        int dot = f.name.lastIndexOf('.');
        QString ext = dot > 0 ? f.name.mid(dot + 1).toLower() : QString();
        QString key = "ext:" + ext;
        if (!m_iconCache.contains(key)) m_iconCache.insert(key, iconForName(f.name));
        return m_iconCache.value(key);
    } else if (role == Qt::TextAlignmentRole) {
        if (index.column() == 1) return int(Qt::AlignRight | Qt::AlignVCenter);
        if (index.column() == 2) return int(Qt::AlignLeft | Qt::AlignVCenter);
    } else if (role == Qt::ToolTipRole) {
        if (index.column() == 0) return f.name;
        if (index.column() == 1 && !f.dir) return QString("大小：%1 字节").arg(f.size);
    }
    return QVariant();
}

QVariant FileTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return QVariant();
    switch (section) {
        case 0: return QString("名称");
        case 1: return QString("大小");
        case 2: return QString("修改时间");
    }
    return QVariant();
}

FileProxyModel::FileProxyModel(QObject *parent) : QSortFilterProxyModel(parent) {
    setDynamicSortFilter(true);
    setFilterCaseSensitivity(Qt::CaseInsensitive);
}

bool FileProxyModel::filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const {
    if (m_search.isEmpty()) return true;
    QModelIndex idx = sourceModel()->index(sourceRow, 0, sourceParent);
    QString name = sourceModel()->data(idx, Qt::DisplayRole).toString();
    return name.contains(m_search, Qt::CaseInsensitive);
}

bool FileProxyModel::lessThan(const QModelIndex &left, const QModelIndex &right) const {
    FileTableModel *fm = qobject_cast<FileTableModel *>(sourceModel());
    if (!fm) return QSortFilterProxyModel::lessThan(left, right);
    const QuarkFile &a = fm->fileAt(left.row());
    const QuarkFile &b = fm->fileAt(right.row());
    if (a.dir != b.dir) return a.dir;
    if (left.column() == 1) {
        if (a.size != b.size) return a.size < b.size;
    } else if (left.column() == 2) {
        if (a.updatedAt != b.updatedAt) return a.updatedAt < b.updatedAt;
    }
    if (a.name != b.name) return QString::localeAwareCompare(a.name, b.name) < 0;
    return false;
}

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    setWindowTitle("夸克网盘");
    setWindowIcon(QIcon(":/quark-netdisk.png"));
    resize(1180, 780);
    setMinimumSize(980, 640);
    setAcceptDrops(true);

    AppConfig &cfg = AppConfig::instance();
    if (cfg.cacheDir.isEmpty()) cfg.cacheDir = AppConfig::defaultCacheDir();
    if (cfg.downloadDir.isEmpty()) cfg.downloadDir = QDir::homePath() + "/Downloads";

    TransferManager &mgr = TransferManager::instance();
    int restoredTaskCount = mgr.restoreTasksState();
    mgr.cleanCacheDir();

    QWidget *central = new QWidget(this);
    QVBoxLayout *rootLay = new QVBoxLayout(central);
    rootLay->setContentsMargins(0, 0, 0, 0);
    rootLay->setSpacing(0);

    QWidget *topBar = new QWidget(central);
    topBar->setObjectName("TopBar");
    topBar->setFixedHeight(56);
    QHBoxLayout *topLay = new QHBoxLayout(topBar);
    topLay->setContentsMargins(12, 8, 12, 8);
    topLay->setSpacing(8);
    auto makeNavBtn = [](const QString &text, const QString &tip) {
        QToolButton *b = new QToolButton();
        b->setObjectName("NavBtn");
        b->setText(text);
        b->setToolTip(tip);
        b->setFixedSize(32, 32);
        return b;
    };
    m_backBtn = makeNavBtn("←", "后退");
    m_forwardBtn = makeNavBtn("→", "前进");
    m_upBtn = makeNavBtn("↑", "上一级");
    topLay->addWidget(m_backBtn);
    topLay->addWidget(m_forwardBtn);
    topLay->addWidget(m_upBtn);

    m_breadcrumb = new QLabel(topBar);
    m_breadcrumb->setTextFormat(Qt::RichText);
    m_breadcrumb->setTextInteractionFlags(Qt::TextBrowserInteraction);
    m_breadcrumb->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    connect(m_breadcrumb, &QLabel::linkActivated, this, &MainWindow::onBreadcrumbLink);
    topLay->addWidget(m_breadcrumb, 1);

    m_searchEdit = new QLineEdit(topBar);
    m_searchEdit->setPlaceholderText("在当前文件夹中搜索");
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->setFixedWidth(200);
    connect(m_searchEdit, &QLineEdit::textChanged, this, &MainWindow::onSearchChanged);
    topLay->addWidget(m_searchEdit);

    QPushButton *uploadFilesBtn = new QPushButton("上传文件", topBar);
    uploadFilesBtn->setObjectName("PrimaryBtn");
    uploadFilesBtn->setToolTip("选择本地文件直接上传到当前文件夹（支持多选）");
    connect(uploadFilesBtn, &QPushButton::clicked, this, &MainWindow::uploadFiles);
    topLay->addWidget(uploadFilesBtn);

    QPushButton *uploadFolderBtn = new QPushButton("上传文件夹", topBar);
    uploadFolderBtn->setToolTip("选择本地文件夹，递归上传并自动创建远程目录");
    connect(uploadFolderBtn, &QPushButton::clicked, this, &MainWindow::uploadFolder);
    topLay->addWidget(uploadFolderBtn);

    QPushButton *newFolderBtn = new QPushButton("新建文件夹", topBar);
    connect(newFolderBtn, &QPushButton::clicked, this, &MainWindow::newFolder);
    topLay->addWidget(newFolderBtn);

    QPushButton *settingsBtn = new QPushButton("设置", topBar);
    connect(settingsBtn, &QPushButton::clicked, this, &MainWindow::openSettings);
    topLay->addWidget(settingsBtn);
    QWidget *netPage = new QWidget();
    QVBoxLayout *netLay = new QVBoxLayout(netPage);
    netLay->setContentsMargins(0, 0, 0, 0);
    netLay->setSpacing(0);
    netLay->addWidget(topBar);

    QSplitter *hsplit = new QSplitter(Qt::Horizontal);
    hsplit->setHandleWidth(1);

    QWidget *sidebar = new QWidget();
    sidebar->setObjectName("Sidebar");
    sidebar->setMinimumWidth(240);
    sidebar->setMaximumWidth(270);
    QVBoxLayout *sideLay = new QVBoxLayout(sidebar);
    sideLay->setContentsMargins(14, 16, 14, 14);
    sideLay->setSpacing(10);

    QWidget *brandRow = new QWidget(sidebar);
    QHBoxLayout *brandLay = new QHBoxLayout(brandRow);
    brandLay->setContentsMargins(0, 0, 0, 0);
    brandLay->setSpacing(8);
    QLabel *logo = new QLabel(brandRow);
    logo->setPixmap(QIcon(":/quark-netdisk.png").pixmap(34, 34));
    QLabel *brandTitle = new QLabel("夸克网盘", brandRow);
    brandTitle->setObjectName("BrandTitle");
    brandLay->addWidget(logo);
    brandLay->addWidget(brandTitle);
    brandLay->addStretch();
    sideLay->addWidget(brandRow);

    QFrame *capCard = new QFrame(sidebar);
    capCard->setObjectName("CapCard");
    QVBoxLayout *capLay = new QVBoxLayout(capCard);
    capLay->setContentsMargins(12, 10, 12, 10);
    capLay->setSpacing(6);
    QLabel *capTitle = new QLabel("存储空间", capCard);
    capTitle->setObjectName("Muted");
    capLay->addWidget(capTitle);
    m_capBar = new QProgressBar(capCard);
    m_capBar->setObjectName("CapBar");
    m_capBar->setRange(0, 1000);
    m_capBar->setValue(0);
    m_capBar->setTextVisible(false);
    m_capBar->setFixedHeight(8);
    capLay->addWidget(m_capBar);
    m_capUsed = new QLabel("容量读取中...", capCard);
    m_capUsed->setObjectName("CapText");
    m_capUsed->setWordWrap(true);
    capLay->addWidget(m_capUsed);
    m_capMember = new QLabel("", capCard);
    m_capMember->setObjectName("Muted");
    m_capMember->setWordWrap(true);
    capLay->addWidget(m_capMember);
    sideLay->addWidget(capCard);

    QLabel *quickTitle = new QLabel("快捷访问", sidebar);
    quickTitle->setObjectName("Muted");
    sideLay->addWidget(quickTitle);

    m_shortcutList = new QListWidget(sidebar);
    m_shortcutList->setFrameShape(QFrame::NoFrame);
    m_shortcutList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connect(m_shortcutList, &QListWidget::itemClicked, this, &MainWindow::onSidebarItemClicked);
    sideLay->addWidget(m_shortcutList, 1);
    Q_UNUSED(m_sidebar);

    QWidget *fileArea = new QWidget();
    QVBoxLayout *fileLay = new QVBoxLayout(fileArea);
    fileLay->setContentsMargins(12, 12, 12, 12);
    fileLay->setSpacing(8);

    m_fileModel = new FileTableModel(this);
    m_proxy = new FileProxyModel(this);
    m_proxy->setSourceModel(m_fileModel);
    m_fileView = new QTableView(fileArea);
    m_fileView->setObjectName("FileView");
    m_fileView->setModel(m_proxy);
    m_fileView->setSortingEnabled(true);
    m_fileView->sortByColumn(0, Qt::AscendingOrder);
    m_fileView->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_fileView->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_fileView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_fileView->setShowGrid(false);
    m_fileView->setIconSize(QSize(22, 22));
    m_fileView->setContextMenuPolicy(Qt::CustomContextMenu);
    m_fileView->setWordWrap(false);
    m_fileView->verticalHeader()->setVisible(false);
    m_fileView->verticalHeader()->setDefaultSectionSize(38);
    m_fileView->horizontalHeader()->setHighlightSections(false);
    m_fileView->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_fileView->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_fileView->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    m_fileView->setColumnWidth(1, 96);
    m_fileView->setColumnWidth(2, 150);
    connect(m_fileView, &QTableView::doubleClicked, this, &MainWindow::onFileDoubleClicked);
    connect(m_fileView, &QTableView::customContextMenuRequested, this, &MainWindow::onFileContextMenu);
    fileLay->addWidget(m_fileView);

    hsplit->addWidget(sidebar);
    hsplit->addWidget(fileArea);
    hsplit->setStretchFactor(0, 0);
    hsplit->setStretchFactor(1, 1);
    hsplit->setSizes({250, 930});

    m_transferPanel = new QWidget();
    m_transferPanel->setObjectName("TransferPanel");
    m_transferPanel->setMinimumHeight(60);
    QVBoxLayout *tLay = new QVBoxLayout(m_transferPanel);
    tLay->setContentsMargins(12, 6, 12, 8);
    tLay->setSpacing(6);
    QHBoxLayout *tHead = new QHBoxLayout();
    tHead->setSpacing(10);
    auto makeFilterBtn = [&](const QString &text, const QString &objName) {
        QPushButton *b = new QPushButton(text, m_transferPanel);
        b->setObjectName(objName);
        b->setFlat(true);
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::NoFocus);
        return b;
    };
    m_filterAllBtn = makeFilterBtn("传输列表", "FilterTitle");
    m_filterAllBtn->setToolTip("显示全部传输任务");
    m_filterActiveBtn = makeFilterBtn("进行中 0", "FilterBtn");
    m_filterDoneBtn = makeFilterBtn("已完成 0", "FilterBtn");
    m_filterFailedBtn = makeFilterBtn("失败 0", "FilterBtn");
    m_filterCanceledBtn = makeFilterBtn("已取消 0", "FilterBtn");
    m_filterAllBtn->setProperty("active", true);
    connect(m_filterAllBtn, &QPushButton::clicked, this, [this]() { setTaskFilter(FilterAll); });
    connect(m_filterActiveBtn, &QPushButton::clicked, this, [this]() { setTaskFilter(FilterActive); });
    connect(m_filterDoneBtn, &QPushButton::clicked, this, [this]() { setTaskFilter(FilterDone); });
    connect(m_filterFailedBtn, &QPushButton::clicked, this, [this]() { setTaskFilter(FilterFailed); });
    connect(m_filterCanceledBtn, &QPushButton::clicked, this, [this]() { setTaskFilter(FilterCanceled); });
    tHead->addWidget(m_filterAllBtn);
    tHead->addWidget(m_filterActiveBtn);
    tHead->addWidget(m_filterDoneBtn);
    tHead->addWidget(m_filterFailedBtn);
    tHead->addWidget(m_filterCanceledBtn);
    tHead->addStretch(1);
    m_speedSummary = new QLabel("暂无传输任务", m_transferPanel);
    m_speedSummary->setObjectName("Muted");
    tHead->addWidget(m_speedSummary);
    QPushButton *pauseAllBtn = new QPushButton("全部暂停", m_transferPanel);
    pauseAllBtn->setToolTip("暂停所有等待中和进行中的任务");
    connect(pauseAllBtn, &QPushButton::clicked, this, &MainWindow::pauseAllTasks);
    tHead->addWidget(pauseAllBtn);
    QPushButton *resumeAllBtn = new QPushButton("全部开始", m_transferPanel);
    resumeAllBtn->setToolTip("继续所有已暂停的任务");
    connect(resumeAllBtn, &QPushButton::clicked, this, &MainWindow::resumeAllTasks);
    tHead->addWidget(resumeAllBtn);
    QPushButton *cancelAllBtn = new QPushButton("全部取消", m_transferPanel);
    cancelAllBtn->setToolTip("取消所有进行中、等待中和已暂停的任务");
    connect(cancelAllBtn, &QPushButton::clicked, this, &MainWindow::cancelAllTasks);
    tHead->addWidget(cancelAllBtn);
    QPushButton *clearBtn = new QPushButton("清空已完成/已取消", m_transferPanel);
    clearBtn->setToolTip("清空所有已完成和已取消的任务");
    connect(clearBtn, &QPushButton::clicked, this, [this]() {
        TransferManager::instance().removeFinished();
    });
    tHead->addWidget(clearBtn);
    m_collapseBtn = new QPushButton("收起 ▾", m_transferPanel);
    m_collapseBtn->setFixedWidth(78);
    connect(m_collapseBtn, &QPushButton::clicked, this, [this]() {
        setTransferCollapsed(!m_transferCollapsed);
    });
    tHead->addWidget(m_collapseBtn);
    tLay->addLayout(tHead);

    m_taskTable = new QTableWidget(0, 6, m_transferPanel);
    m_taskTable->setHorizontalHeaderLabels({"文件名", "大小", "进度", "速度", "状态", "操作"});
    m_taskTable->verticalHeader()->setVisible(false);
    m_taskTable->verticalHeader()->setDefaultSectionSize(42);
    m_taskTable->horizontalHeader()->setHighlightSections(false);
    m_taskTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c < 6; ++c) m_taskTable->horizontalHeader()->setSectionResizeMode(c, QHeaderView::Fixed);
    m_taskTable->setColumnWidth(1, 86);
    m_taskTable->setColumnWidth(2, 150);
    m_taskTable->setColumnWidth(3, 96);
    m_taskTable->setColumnWidth(4, 190);
    m_taskTable->setColumnWidth(5, 132);
    m_taskTable->setSelectionMode(QAbstractItemView::NoSelection);
    m_taskTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_taskTable->setShowGrid(false);
    m_taskTable->setFocusPolicy(Qt::NoFocus);
    m_taskTable->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_taskTable, &QTableWidget::customContextMenuRequested, this, &MainWindow::showTaskContextMenu);
    tLay->addWidget(m_taskTable);

    m_shutdownBar = new QWidget(m_transferPanel);
    QHBoxLayout *shutdownLay = new QHBoxLayout(m_shutdownBar);
    shutdownLay->setContentsMargins(0, 0, 0, 0);
    shutdownLay->setSpacing(8);
    m_shutdownCheck = new QCheckBox("所有上传/下载完成后自动关机", m_shutdownBar);
    m_shutdownCheck->setToolTip("勾选后，等所有传输任务完成后自动关机；如果有任务失败或全部取消则不关机");
    connect(m_shutdownCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (!on) {
            m_shutdownArmed = false;
            m_shutdownTriggered = false;
            if (m_shutdownTimer) m_shutdownTimer->stop();
            statusBar()->showMessage("已取消“传输完成后关机”", 4000);
            return;
        }
        int active = TransferManager::instance().activeCount();
        m_shutdownArmed = active > 0;
        m_shutdownTriggered = false;
        if (m_shutdownTimer) m_shutdownTimer->stop();
        statusBar()->showMessage(m_shutdownArmed ? "已启用：所有传输任务完成后将自动关机"
                                                 : "已启用“传输完成后关机”，开始传输后生效", 5000);
    });
    shutdownLay->addWidget(m_shutdownCheck);
    shutdownLay->addStretch(1);
    tLay->addWidget(m_shutdownBar);

    netLay->addWidget(hsplit, 1);
    m_tabs = new QTabWidget();
    m_tabs->addTab(netPage, "网盘");
    m_syncPage = createSyncPage();
    m_tabs->addTab(m_syncPage, "文件同步");
    m_mainSplitter = new QSplitter(Qt::Vertical);
    m_mainSplitter->setObjectName("MainSplitter");
    m_mainSplitter->setHandleWidth(8);
    m_mainSplitter->setChildrenCollapsible(false);
    m_mainSplitter->addWidget(m_tabs);
    m_mainSplitter->addWidget(m_transferPanel);
    m_mainSplitter->setStretchFactor(0, 1);
    m_mainSplitter->setStretchFactor(1, 0);
    m_mainSplitter->setSizes({660, 260});
    rootLay->addWidget(m_mainSplitter, 1);
    setCentralWidget(central);
    statusBar()->showMessage("就绪");

    setupTray();
    SyncManager &syncMgr = SyncManager::instance();
    connect(&syncMgr, &SyncManager::groupsChanged, this, &MainWindow::refreshSyncList);
    connect(&syncMgr, &SyncManager::statusChanged, this, &MainWindow::refreshSyncList);
    connect(&syncMgr, &SyncManager::statusMessage, this, &MainWindow::onStatusMessage);
    syncMgr.start();
    refreshSyncList();

    m_dirReloadTimer = new QTimer(this);
    m_dirReloadTimer->setSingleShot(true);
    m_dirReloadTimer->setInterval(500);
    connect(m_dirReloadTimer, &QTimer::timeout, this, [this]() {
        if (!m_pendingDirReload) return;
        m_pendingDirReload = false;
        loadCurrent();
    });
    m_tasksRebuildTimer = new QTimer(this);
    m_tasksRebuildTimer->setSingleShot(true);
    m_tasksRebuildTimer->setInterval(200);
    connect(m_tasksRebuildTimer, &QTimer::timeout, this, &MainWindow::rebuildTransferTable);

    connect(&mgr, &TransferManager::tasksChanged, this, &MainWindow::onTasksChanged);
    connect(&mgr, &TransferManager::directoryChanged, this, &MainWindow::onDirectoryChanged);
    connect(&mgr, &TransferManager::statusMessage, this, &MainWindow::onStatusMessage);

    QTimer *tick = new QTimer(this);
    connect(tick, &QTimer::timeout, this, &MainWindow::onProgressTick);
    tick->start(300);

    m_shutdownTimer = new QTimer(this);
    m_shutdownTimer->setSingleShot(true);
    m_shutdownTimer->setInterval(5000);
    connect(m_shutdownTimer, &QTimer::timeout, this, &MainWindow::triggerShutdownAfterDone);

    if (restoredTaskCount > 0) {
        rebuildTransferTable();
        statusBar()->showMessage(QString("已恢复 %1 个上次退出时暂停的传输任务，点击“全部开始”可继续").arg(restoredTaskCount), 8000);
    }

    QString cerr;
    if (!QuarkApi::instance().refreshCookieFromOpenList(&cerr)) {
        statusBar()->showMessage("提示：" + cerr + "（将尝试使用本地缓存 Cookie）", 8000);
    }

    bool restored = false;
    QJsonDocument ldoc = QJsonDocument::fromJson(cfg.lastPathJson.toUtf8());
    if (ldoc.isArray()) {
        QJsonArray arr = ldoc.array();
        if (!arr.isEmpty()) {
            QVector<PathEntry> tmp;
            for (const QJsonValue &v : arr) {
                QJsonObject o = v.toObject();
                QString fid = o.value("fid").toString();
                QString name = o.value("name").toString();
                if (!fid.isEmpty()) tmp.append({fid, name});
            }
            if (!tmp.isEmpty() && tmp.first().fid == "0") {
                m_path = tmp;
                m_pathPos = m_path.size() - 1;
                restored = true;
            }
        }
    }
    if (!restored) {
        m_path = {{"0", "全部文件"}};
        m_pathPos = 0;
    }
    loadCurrent();
    if (m_path.value(m_pathPos).fid != "0") {
        QVector<QuarkFile> rootFiles;
        QString rerr;
        if (QuarkApi::instance().listDir("0", rootFiles, rerr)) updateShortcuts(rootFiles);
    }
    refreshCapacity();
}

void MainWindow::navigateTo(const QString &fid, const QString &name) {
    while (m_path.size() > m_pathPos + 1) m_path.removeLast();
    m_path.append({fid, name});
    m_pathPos = m_path.size() - 1;
    loadCurrent();
}

void MainWindow::resetTo(const QString &fid, const QString &name) {
    if (fid == "0") {
        m_path = {{"0", "全部文件"}};
    } else {
        m_path = {{"0", "全部文件"}, {fid, name}};
    }
    m_pathPos = m_path.size() - 1;
    for (int i = 0; i < m_shortcutList->count(); ++i) {
        QListWidgetItem *it = m_shortcutList->item(i);
        QString d = it->data(Qt::UserRole).toString();
        bool match = (fid == "0") ? (d == "__root__") : d.startsWith(fid + "\x1f");
        if (match) { m_shortcutList->setCurrentItem(it); break; }
    }
    loadCurrent();
}

void MainWindow::goBack() {
    if (m_pathPos > 0) {
        m_pathPos--;
        loadCurrent();
    }
}

void MainWindow::goForward() {
    if (m_pathPos + 1 < m_path.size()) {
        m_pathPos++;
        loadCurrent();
    }
}

void MainWindow::goUp() {
    if (m_pathPos > 0) {
        m_pathPos--;
        loadCurrent();
    }
}

void MainWindow::refreshCurrent() {
    loadCurrent();
    refreshCapacity();
}

void MainWindow::saveLastPath() {
    QJsonArray arr;
    for (int i = 0; i <= m_pathPos && i < m_path.size(); ++i) {
        QJsonObject o;
        o["fid"] = m_path[i].fid;
        o["name"] = m_path[i].name;
        arr.append(o);
    }
    AppConfig &cfg = AppConfig::instance();
    cfg.lastPathJson = QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    cfg.save();
}

void MainWindow::updateNavButtons() {
    m_backBtn->setEnabled(m_pathPos > 0);
    m_forwardBtn->setEnabled(m_pathPos + 1 < m_path.size());
    m_upBtn->setEnabled(m_pathPos > 0);
}

void MainWindow::updateBreadcrumb() {
    QString html;
    for (int i = 0; i <= m_pathPos && i < m_path.size(); ++i) {
        if (i > 0) html += " <span style='color:#a0a8b8;'>›</span> ";
        QString esc = m_path[i].name.toHtmlEscaped();
        if (i == m_pathPos) {
            html += QString("<span style='font-weight:600;color:#1f2329;'>%1</span>").arg(esc);
        } else {
            html += QString("<a href='%1' style='color:#5a6474;text-decoration:none;'>%2</a>")
                        .arg(i).arg(esc);
        }
    }
    m_breadcrumb->setText(html);
}

void MainWindow::onBreadcrumbLink(const QString &link) {
    int idx = link.toInt();
    if (idx >= 0 && idx < m_pathPos && idx < m_path.size()) {
        m_pathPos = idx;
        loadCurrent();
    }
}

void MainWindow::updateShortcuts(const QVector<QuarkFile> &rootFiles) {
    m_shortcutList->blockSignals(true);
    m_shortcutList->clear();
    QIcon folderIcon = QIcon::fromTheme("folder", QApplication::style()->standardIcon(QStyle::SP_DirIcon));
    auto *rootItem = new QListWidgetItem(QIcon::fromTheme("user-home", folderIcon), "全部文件");
    rootItem->setData(Qt::UserRole, "__root__");
    m_shortcutList->addItem(rootItem);
    for (const QuarkFile &f : rootFiles) {
        if (!f.dir) continue;
        auto *it = new QListWidgetItem(folderIcon, f.name);
        it->setData(Qt::UserRole, f.fid + "\x1f" + f.name);
        it->setToolTip(f.name);
        m_shortcutList->addItem(it);
    }
    QString curFid = m_path.value(m_pathPos).fid;
    for (int i = 0; i < m_shortcutList->count(); ++i) {
        QListWidgetItem *it = m_shortcutList->item(i);
        QString d = it->data(Qt::UserRole).toString();
        if ((curFid == "0" && d == "__root__") || (curFid != "0" && d.startsWith(curFid + "\x1f"))) {
            m_shortcutList->setCurrentItem(it);
            break;
        }
    }
    m_shortcutList->blockSignals(false);
}

void MainWindow::onSidebarItemClicked(QListWidgetItem *item) {
    if (!item) return;
    QString d = item->data(Qt::UserRole).toString();
    if (d == "__root__") {
        resetTo("0", "全部文件");
    } else {
        QStringList parts = d.split('\x1f');
        if (parts.size() >= 2) resetTo(parts.at(0), parts.at(1));
    }
}

void MainWindow::onSearchChanged(const QString &text) {
    m_proxy->setSearchText(text.trimmed());
}

void MainWindow::loadCurrent() {
    if (m_pathPos < 0 || m_pathPos >= m_path.size()) return;
    const QString fid = m_path[m_pathPos].fid;
    m_loading = true;
    QVector<QuarkFile> files;
    QString err;
    bool ok = QuarkApi::instance().listDir(fid, files, err);
    m_loading = false;
    if (!ok) {
        if (m_pathPos > 0) {
            statusBar()->showMessage("打开目录失败：" + err, 8000);
            showApiError("无法打开文件夹", err);
            m_path = {{"0", "全部文件"}};
            m_pathPos = 0;
            loadCurrent();
        } else {
            m_fileModel->setFiles({});
            updateBreadcrumb();
            updateNavButtons();
            showApiError("读取文件列表失败", err);
        }
        return;
    }
    m_fileModel->setFiles(files);
    m_searchEdit->clear();
    updateBreadcrumb();
    updateNavButtons();
    if (fid == "0") updateShortcuts(files);
    saveLastPath();
    statusBar()->showMessage(QString("共 %1 项").arg(files.size()), 3000);
}

QVector<QuarkFile> MainWindow::selectedFiles() const {
    QVector<QuarkFile> out;
    if (!m_fileView->selectionModel()) return out;
    QModelIndexList rows = m_fileView->selectionModel()->selectedRows();
    QSet<int> seen;
    for (const QModelIndex &idx : rows) {
        QModelIndex src = m_proxy->mapToSource(idx);
        if (!src.isValid() || seen.contains(src.row())) continue;
        seen.insert(src.row());
        out.append(m_fileModel->fileAt(src.row()));
    }
    return out;
}

void MainWindow::onFileDoubleClicked(const QModelIndex &index) {
    if (!index.isValid()) return;
    QModelIndex src = m_proxy->mapToSource(index);
    if (!src.isValid()) return;
    const QuarkFile &f = m_fileModel->fileAt(src.row());
    if (f.dir) {
        navigateTo(f.fid, f.name);
    } else {
        previewFile(f);
    }
}

void MainWindow::onFileContextMenu(const QPoint &pos) {
    QModelIndex idx = m_fileView->indexAt(pos);
    if (!idx.isValid()) return;
    if (!m_fileView->selectionModel()->isSelected(idx)) {
        m_fileView->selectionModel()->select(idx, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        m_fileView->setCurrentIndex(idx);
    }
    QVector<QuarkFile> sel = selectedFiles();
    if (sel.isEmpty()) return;
    QMenu menu(this);
    if (sel.size() == 1) {
        if (sel.first().dir) {
            QAction *openAct = menu.addAction("打开");
            connect(openAct, &QAction::triggered, this, [this, f = sel.first()]() { navigateTo(f.fid, f.name); });
        } else {
            QAction *prevAct = menu.addAction("预览");
            connect(prevAct, &QAction::triggered, this, [this, f = sel.first()]() { previewFile(f); });
        }
    }
    QAction *dlAct = menu.addAction(sel.size() > 1 ? QString("下载选中项（%1 项）").arg(sel.size()) : QString("下载"));
    connect(dlAct, &QAction::triggered, this, &MainWindow::downloadSelected);
    if (sel.size() == 1) {
        QAction *renAct = menu.addAction("重命名");
        connect(renAct, &QAction::triggered, this, &MainWindow::renameSelected);
    }
    menu.addSeparator();
    QAction *delAct = menu.addAction("删除");
    connect(delAct, &QAction::triggered, this, &MainWindow::deleteSelected);
    menu.addSeparator();
    QAction *refAct = menu.addAction("刷新");
    connect(refAct, &QAction::triggered, this, &MainWindow::refreshCurrent);
    menu.exec(m_fileView->viewport()->mapToGlobal(pos));
}

void MainWindow::uploadFiles() {
    QStringList files = QFileDialog::getOpenFileNames(this, "选择要上传的文件", QDir::homePath());
    if (files.isEmpty()) return;
    const QString parent = m_path.value(m_pathPos).fid;
    TransferManager &mgr = TransferManager::instance();
    for (const QString &f : files) mgr.enqueueUploadFile(f, parent);
    expandTransferPanel();
    statusBar()->showMessage(QString("已加入上传队列：%1 个文件").arg(files.size()), 5000);
}

void MainWindow::uploadFolder() {
    QString dir = QFileDialog::getExistingDirectory(this, "选择要上传的文件夹", QDir::homePath());
    if (dir.isEmpty()) return;
    const QString parent = m_path.value(m_pathPos).fid;
    TransferManager::instance().enqueueUploadPaths({dir}, parent);
    expandTransferPanel();
    statusBar()->showMessage("已加入上传队列，正在准备文件夹结构...", 5000);
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event) {
    if (event->mimeData()->hasUrls()) {
        for (const QUrl &u : event->mimeData()->urls()) {
            if (u.isLocalFile()) { event->acceptProposedAction(); return; }
        }
    }
}

void MainWindow::dropEvent(QDropEvent *event) {
    QStringList paths;
    for (const QUrl &u : event->mimeData()->urls()) {
        if (u.isLocalFile()) paths << u.toLocalFile();
    }
    if (paths.isEmpty()) return;
    const QString parent = m_path.value(m_pathPos).fid;
    TransferManager::instance().enqueueUploadPaths(paths, parent);
    expandTransferPanel();
    event->acceptProposedAction();
    statusBar()->showMessage(QString("已拖入 %1 个本地项目，开始上传").arg(paths.size()), 5000);
}

void MainWindow::newFolder() {
    bool ok = false;
    QString name = QInputDialog::getText(this, "新建文件夹", "请输入文件夹名称：", QLineEdit::Normal, "新建文件夹", &ok);
    name = name.trimmed();
    if (!ok || name.isEmpty()) return;
    const QString fid = m_path.value(m_pathPos).fid;
    QString newFid, err;
    if (!QuarkApi::instance().makeDir(fid, name, newFid, err)) {
        showApiError("新建文件夹失败", err);
        return;
    }
    TransferManager::instance().invalidateRemoteListing(fid);
    statusBar()->showMessage("已创建文件夹：" + name, 4000);
    QString fidCopy = fid;
    QTimer::singleShot(900, this, [this, fidCopy]() {
        if (m_path.value(m_pathPos).fid == fidCopy) loadCurrent();
    });
}

void MainWindow::renameSelected() {
    QVector<QuarkFile> sel = selectedFiles();
    if (sel.size() != 1) return;
    const QuarkFile f = sel.first();
    bool ok = false;
    QString name = QInputDialog::getText(this, "重命名", "请输入新名称：", QLineEdit::Normal, f.name, &ok);
    name = name.trimmed();
    if (!ok || name.isEmpty() || name == f.name) return;
    QString err;
    if (!QuarkApi::instance().renameItem(f.fid, name, err)) {
        showApiError("重命名失败", err);
        return;
    }
    const QString curFid = m_path.value(m_pathPos).fid;
    TransferManager::instance().invalidateRemoteListing(curFid);
    statusBar()->showMessage("已重命名为：" + name, 4000);
    QTimer::singleShot(700, this, [this, curFid]() {
        if (m_path.value(m_pathPos).fid == curFid) { loadCurrent(); refreshCapacity(); }
    });
}

void MainWindow::deleteSelected() {
    QVector<QuarkFile> sel = selectedFiles();
    if (sel.isEmpty()) return;
    QStringList fids;
    for (const QuarkFile &f : sel) fids << f.fid;
    QMessageBox box(this);
    box.setWindowTitle("确认删除");
    box.setIcon(QMessageBox::Warning);
    box.setText(QString("确定要删除选中的 %1 项吗？").arg(sel.size()));
    box.setInformativeText("删除后文件将移入夸克网盘回收站。");
    QPushButton *delBtn = box.addButton("删除", QMessageBox::AcceptRole);
    QPushButton *cancelBtn = box.addButton("取消", QMessageBox::RejectRole);
    box.setDefaultButton(cancelBtn);
    box.exec();
    if (box.clickedButton() != delBtn) return;
    QString err;
    if (!QuarkApi::instance().removeItems(fids, err)) {
        showApiError("删除失败", err);
        return;
    }
    const QString curFid = m_path.value(m_pathPos).fid;
    TransferManager::instance().invalidateRemoteListing(curFid);
    statusBar()->showMessage("已删除所选项目", 4000);
    QTimer::singleShot(1000, this, [this, curFid]() {
        if (m_path.value(m_pathPos).fid == curFid) { loadCurrent(); refreshCapacity(); }
    });
}

void MainWindow::downloadSelected() {
    QVector<QuarkFile> sel = selectedFiles();
    if (sel.isEmpty()) return;
    AppConfig &cfg = AppConfig::instance();
    QString dir = QFileDialog::getExistingDirectory(this, "选择下载保存目录", cfg.downloadDir);
    if (dir.isEmpty()) return;
    cfg.downloadDir = dir;
    cfg.save();
    TransferManager::instance().enqueueDownloadSelection(sel, dir);
    expandTransferPanel();
    statusBar()->showMessage(QString("已加入下载队列，共 %1 项").arg(sel.size()), 5000);
}

void MainWindow::showApiError(const QString &title, const QString &err) {
    bool authErr = err.contains("login", Qt::CaseInsensitive) || err.contains("登录") ||
                   err.contains("未授权") || err.contains("401") || err.contains("require");
    QMessageBox box(this);
    box.setWindowTitle(title);
    box.setIcon(QMessageBox::Warning);
    box.setText(err);
    if (authErr) {
        box.setInformativeText("夸克登录 Cookie 可能已失效，可点击“启动扫码续期”重新扫码登录。");
        QPushButton *loginBtn = box.addButton("启动扫码续期", QMessageBox::ActionRole);
        box.addButton("关闭", QMessageBox::RejectRole);
        box.exec();
        if (box.clickedButton() == loginBtn) {
            QProcess::startDetached("python3", {QDir::homePath() + "/.config/quark-mount/quark_mount_watch.py", "--login"});
        }
    } else {
        box.addButton("确定", QMessageBox::AcceptRole);
        box.exec();
    }
}

void MainWindow::previewFile(const QuarkFile &f) {
    int dot = f.name.lastIndexOf('.');
    QString ext = dot > 0 ? f.name.mid(dot + 1).toLower() : QString();
    static const QStringList imageExts = {"jpg", "jpeg", "png", "gif", "bmp", "webp"};
    static const QStringList textExts = {"txt", "md", "json", "log", "csv", "ini", "conf", "yaml", "yml",
                                         "xml", "py", "cpp", "c", "h", "hpp", "sh", "js", "ts", "css", "sql", "html"};
    if (!imageExts.contains(ext) && !textExts.contains(ext)) {
        statusBar()->showMessage("该类型暂不支持预览，可右键选择“下载”", 5000);
        return;
    }
    QString err, url;
    if (!QuarkApi::instance().downloadUrl(f.fid, url, err)) {
        showApiError("获取预览链接失败", err);
        return;
    }
    QByteArray data;
    qint64 limit = imageExts.contains(ext) ? 50LL * 1024 * 1024 : 2LL * 1024 * 1024;
    if (!QuarkApi::instance().fetchToMemory(url, limit, data, err)) {
        showApiError("读取预览内容失败", err);
        return;
    }
    QDialog dlg(this);
    dlg.setWindowTitle("预览 - " + f.name);
    QVBoxLayout *lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(12, 12, 12, 12);
    if (imageExts.contains(ext)) {
        QPixmap pix;
        if (!pix.loadFromData(data)) {
            QMessageBox::warning(this, "预览失败", "图片解码失败，文件可能已损坏。");
            return;
        }
        dlg.resize(960, 700);
        QScrollArea *scroll = new QScrollArea(&dlg);
        scroll->setWidgetResizable(true);
        QLabel *lbl = new QLabel();
        lbl->setAlignment(Qt::AlignCenter);
        QSize target = pix.size();
        if (target.width() > 900 || target.height() > 620) target.scale(900, 620, Qt::KeepAspectRatio);
        lbl->setPixmap(pix.scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        scroll->setWidget(lbl);
        lay->addWidget(scroll, 1);
    } else {
        dlg.resize(860, 620);
        QPlainTextEdit *edit = new QPlainTextEdit(&dlg);
        edit->setReadOnly(true);
        edit->setPlainText(QString::fromUtf8(data));
        lay->addWidget(edit, 1);
    }
    QHBoxLayout *btnRow = new QHBoxLayout();
    btnRow->addStretch();
    QPushButton *closeBtn = new QPushButton("关闭", &dlg);
    closeBtn->setObjectName("PrimaryBtn");
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    btnRow->addWidget(closeBtn);
    lay->addLayout(btnRow);
    dlg.exec();
}

void MainWindow::buildSidebar() {}

void MainWindow::openSettings() {
    AppConfig &cfg = AppConfig::instance();
    QDialog dlg(this);
    dlg.setWindowTitle("设置");
    dlg.resize(620, 470);
    QVBoxLayout *lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(18, 16, 18, 16);
    lay->setSpacing(12);

    QFormLayout *form = new QFormLayout();
    form->setSpacing(10);
    form->setLabelAlignment(Qt::AlignRight);

    QCheckBox *useCache = new QCheckBox("上传前先写入本地磁盘中转缓存（不勾选则 NFS 直传：校验哈希后直接读源文件上传，节省磁盘空间）");
    useCache->setChecked(cfg.useCache);
    form->addRow("中转缓存：", useCache);

    QWidget *dirRow = new QWidget(&dlg);
    QHBoxLayout *dirLay = new QHBoxLayout(dirRow);
    dirLay->setContentsMargins(0, 0, 0, 0);
    dirLay->setSpacing(6);
    QLineEdit *cacheEdit = new QLineEdit(cfg.cacheDir, dirRow);
    QPushButton *browseBtn = new QPushButton("浏览...", dirRow);
    QObject::connect(browseBtn, &QPushButton::clicked, &dlg, [this, &dlg, cacheEdit]() {
        QString d = QFileDialog::getExistingDirectory(&dlg, "选择中转缓存目录", cacheEdit->text());
        if (!d.isEmpty()) cacheEdit->setText(d);
    });
    dirLay->addWidget(cacheEdit, 1);
    dirLay->addWidget(browseBtn);
    form->addRow("缓存目录：", dirRow);

    QSpinBox *filesSpin = new QSpinBox(&dlg);
    filesSpin->setRange(1, 32);
    filesSpin->setValue(cfg.parallelFiles);
    filesSpin->setSuffix(" 个");
    form->addRow("同时上传文件数：", filesSpin);

    QSpinBox *dlSpin = new QSpinBox(&dlg);
    dlSpin->setRange(1, 16);
    dlSpin->setValue(cfg.downloadConnections);
    dlSpin->setSuffix(" 路");
    form->addRow("下载并发连接数：", dlSpin);

    QCheckBox *autostartCheck = new QCheckBox("开机自启动（启动后最小化到系统托盘）");
    autostartCheck->setChecked(isAutostartEnabled());
    form->addRow("自启动：", autostartCheck);

    QCheckBox *trayCheck = new QCheckBox("关闭窗口时最小化到系统托盘（点击托盘图标显示/隐藏）");
    trayCheck->setChecked(cfg.closeToTray);
    form->addRow("托盘：", trayCheck);

    lay->addLayout(form);

    QLabel *hint = new QLabel(
        "上传流程：勾选中转缓存时先复制到本地缓存并同时计算 MD5/SHA1，再秒传或分片直传夸克服务器；\n"
        "不勾选则为直传模式：先读取源文件校验 MD5/SHA1（用于秒传校验），再直接从源文件顺序分片上传，不复制 17GB 缓存到本地磁盘。\n"
        "夸克服务端要求单个文件的分片按顺序上传（单文件单连接），多个文件可同时并行上传；\n"
        "“同时上传文件数”就是并行连接数，可按带宽调整（建议 4–12）。", &dlg);
    hint->setWordWrap(true);
    hint->setObjectName("Muted");
    lay->addWidget(hint);

    QHBoxLayout *loginRow = new QHBoxLayout();
    QPushButton *reloginBtn = new QPushButton("启动扫码续期", &dlg);
    QObject::connect(reloginBtn, &QPushButton::clicked, &dlg, []() {
        QProcess::startDetached("python3", {QDir::homePath() + "/.config/quark-mount/quark_mount_watch.py", "--login"});
    });
    QLabel *cookieHint = new QLabel("Cookie 自动从 OpenList 同步，续期后自动生效", &dlg);
    cookieHint->setObjectName("Muted");
    loginRow->addWidget(reloginBtn);
    loginRow->addWidget(cookieHint, 1);
    lay->addLayout(loginRow);
    lay->addStretch();

    QHBoxLayout *btnRow = new QHBoxLayout();
    btnRow->addStretch();
    QPushButton *cancelBtn = new QPushButton("取消", &dlg);
    QPushButton *saveBtn = new QPushButton("保存", &dlg);
    saveBtn->setObjectName("PrimaryBtn");
    QObject::connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    QObject::connect(saveBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(saveBtn);
    lay->addLayout(btnRow);

    if (dlg.exec() != QDialog::Accepted) return;
    QString newCacheDir = cacheEdit->text().trimmed();
    if (newCacheDir.isEmpty()) newCacheDir = AppConfig::defaultCacheDir();
    cfg.cacheDir = newCacheDir;
    cfg.useCache = useCache->isChecked();
    cfg.parallelFiles = filesSpin->value();
    cfg.downloadConnections = dlSpin->value();
    cfg.closeToTray = trayCheck->isChecked();
    cfg.save();
    setAutostartEnabled(autostartCheck->isChecked());
    statusBar()->showMessage("设置已保存（并发数对之后开始的任务生效）", 5000);
}

void MainWindow::refreshCapacity() {
    MemberInfo info;
    QString err;
    if (!QuarkApi::instance().memberInfo(info, err)) {
        m_capUsed->setText("容量读取失败：" + err);
        return;
    }
    int permille = info.total > 0 ? (int)qBound<qint64>(0, info.used * 1000 / info.total, 1000) : 0;
    m_capBar->setValue(permille);
    m_capUsed->setText(QString("已用 %1 / %2\n剩余 %3")
                           .arg(humanSize(info.used), humanSize(info.total),
                                humanSize(qMax<qint64>(0, info.total - info.used))));
    m_capUsed->setToolTip(QString("已用 %1 字节，共 %2 字节").arg(info.used).arg(info.total));
    QString member;
    if (info.memberType == "EXP_SVIP" || info.memberType == "SVIP") member = "超级会员";
    else if (info.memberType == "EXP_VIP" || info.memberType == "VIP") member = "会员";
    else member = "普通用户";
    QString line = member;
    if (info.expireAt > 0) line += " · " + QDateTime::fromMSecsSinceEpoch(info.expireAt).toString("yyyy-MM-dd") + " 到期";
    m_capMember->setText(line);
}

void MainWindow::onTasksChanged() {
    if (!m_tasksRebuildTimer) { rebuildTransferTable(); return; }
    if (!m_tasksRebuildTimer->isActive()) m_tasksRebuildTimer->start();
}

void MainWindow::rebuildTransferTable() {
    QVector<TransferTask> tasks = TransferManager::instance().snapshot();
    auto matchesFilter = [this](const TransferTask &t) {
        switch (m_taskFilter) {
        case FilterActive:
            return t.state == TransferTask::Waiting || t.state == TransferTask::Running || t.state == TransferTask::Paused;
        case FilterDone:
            return t.state == TransferTask::Done;
        case FilterFailed:
            return t.state == TransferTask::Failed;
        case FilterCanceled:
            return t.state == TransferTask::Canceled;
        default:
            return true;
        }
    };
    auto isActiveLike = [](const TransferTask &t) {
        return t.state == TransferTask::Waiting || t.state == TransferTask::Running || t.state == TransferTask::Paused;
    };

    // 大量同步任务会累积在内存里，界面只渲染进行中任务和最近 300 条已结束任务，避免创建上万行控件卡死主线程。
    const int kMaxFinishedRows = 300;
    int finishedCount = 0;
    for (const TransferTask &t : tasks) {
        if (matchesFilter(t) && !isActiveLike(t)) ++finishedCount;
    }
    int skipFinished = qMax(0, finishedCount - kMaxFinishedRows);
    QVector<TransferTask> visible;
    visible.reserve(finishedCount + 16);
    for (const TransferTask &t : tasks) {
        if (!matchesFilter(t)) continue;
        if (!isActiveLike(t) && skipFinished > 0) {
            --skipFinished;
            continue;
        }
        visible.append(t);
    }

    bool sameRows = (visible.size() == m_rowOfTask.size());
    if (sameRows) {
        for (int row = 0; row < visible.size(); ++row) {
            if (m_rowOfTask.value(visible.at(row).id, -1) != row) {
                sameRows = false;
                break;
            }
        }
    }
    if (sameRows) {
        onProgressTick();
        return;
    }

    m_taskTable->setRowCount(visible.size());
    m_rowOfTask.clear();
    for (int row = 0; row < visible.size(); ++row) {
        const TransferTask &t = visible.at(row);
        m_rowOfTask.insert(t.id, row);
        QString prefix = (t.kind == TransferTask::Upload) ? "↑ " : "↓ ";
        QTableWidgetItem *nameItem = new QTableWidgetItem(prefix + t.name);
        nameItem->setToolTip((t.kind == TransferTask::Upload ? "上传：" : "下载：") +
                             (t.kind == TransferTask::Upload ? t.sourcePath : t.destPath));
        nameItem->setData(Qt::UserRole, t.id);
        m_taskTable->setItem(row, 0, nameItem);

        QTableWidgetItem *sizeItem = new QTableWidgetItem(humanSize(t.size));
        sizeItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        sizeItem->setFlags(Qt::ItemIsEnabled);
        m_taskTable->setItem(row, 1, sizeItem);

        QProgressBar *bar = new QProgressBar();
        bar->setRange(0, 1000);
        bar->setValue(0);
        bar->setTextVisible(true);
        bar->setFormat("%p%");
        bar->setFixedHeight(18);
        bar->setStyleSheet("QProgressBar { margin: 0 8px; }");
        m_taskTable->setCellWidget(row, 2, bar);

        QLabel *speedLbl = new QLabel("—");
        speedLbl->setAlignment(Qt::AlignCenter);
        speedLbl->setObjectName("Muted");
        m_taskTable->setCellWidget(row, 3, speedLbl);

        QLabel *statusLbl = new QLabel(t.phase);
        statusLbl->setContentsMargins(4, 0, 4, 0);
        statusLbl->setToolTip(t.error);
        m_taskTable->setCellWidget(row, 4, statusLbl);

        QWidget *opCell = new QWidget();
        QHBoxLayout *opLay = new QHBoxLayout(opCell);
        opLay->setContentsMargins(4, 0, 4, 0);
        opLay->setSpacing(4);
        QPushButton *primaryBtn = new QPushButton("暂停");
        primaryBtn->setObjectName("taskPrimaryBtn");
        primaryBtn->setFixedSize(56, 26);
        QPushButton *cancelBtn = new QPushButton("取消");
        cancelBtn->setObjectName("taskCancelBtn");
        cancelBtn->setFixedSize(56, 26);
        int taskId = t.id;
        connect(primaryBtn, &QPushButton::clicked, this, [this, taskId]() { handleTaskPrimaryAction(taskId); });
        connect(cancelBtn, &QPushButton::clicked, this, [this, taskId]() { handleTaskCancelAction(taskId); });
        opLay->addWidget(primaryBtn);
        opLay->addWidget(cancelBtn);
        m_taskTable->setCellWidget(row, 5, opCell);
    }
    onProgressTick();
}

void MainWindow::handleTaskAction(int id) {
    TransferManager &mgr = TransferManager::instance();
    TransferTask t = mgr.taskCopy(id);
    if (t.id == 0) return;
    if (t.state == TransferTask::Waiting || t.state == TransferTask::Running) {
        mgr.cancelTask(id);
    } else if (t.state == TransferTask::Paused) {
        mgr.resumeTask(id);
    } else if (t.state == TransferTask::Failed) {
        m_speedSmoothed.remove(id);
        m_lastDone.remove(id);
        m_lastTickMs.remove(id);
        mgr.retryTask(id);
    } else {
        mgr.removeTask(id);
    }
}

void MainWindow::handleTaskPrimaryAction(int id) {
    TransferManager &mgr = TransferManager::instance();
    TransferTask t = mgr.taskCopy(id);
    if (t.id == 0) return;
    if (t.state == TransferTask::Waiting || t.state == TransferTask::Running) {
        mgr.pauseTask(id);
    } else if (t.state == TransferTask::Paused) {
        mgr.resumeTask(id);
    } else if (t.state == TransferTask::Failed) {
        m_speedSmoothed.remove(id);
        m_lastDone.remove(id);
        m_lastTickMs.remove(id);
        mgr.retryTask(id);
    } else {
        mgr.removeTask(id);
    }
}

void MainWindow::handleTaskCancelAction(int id) {
    TransferManager &mgr = TransferManager::instance();
    TransferTask t = mgr.taskCopy(id);
    if (t.id == 0) return;
    if (t.state == TransferTask::Waiting || t.state == TransferTask::Running || t.state == TransferTask::Paused) {
        mgr.cancelTask(id);
    }
}

void MainWindow::pauseAllTasks() {
    TransferManager &mgr = TransferManager::instance();
    for (const TransferTask &t : mgr.snapshot()) {
        if (t.state == TransferTask::Waiting || t.state == TransferTask::Running) mgr.pauseTask(t.id);
    }
}

void MainWindow::resumeAllTasks() {
    TransferManager &mgr = TransferManager::instance();
    for (const TransferTask &t : mgr.snapshot()) {
        if (t.state == TransferTask::Paused) mgr.resumeTask(t.id);
    }
}

void MainWindow::cancelAllTasks() {
    TransferManager &mgr = TransferManager::instance();
    for (const TransferTask &t : mgr.snapshot()) {
        if (t.state == TransferTask::Waiting || t.state == TransferTask::Running || t.state == TransferTask::Paused)
            mgr.cancelTask(t.id);
    }
}

void MainWindow::showTaskContextMenu(const QPoint &pos) {
    int row = m_taskTable->rowAt(pos.y());
    if (row < 0) return;
    QTableWidgetItem *item = m_taskTable->item(row, 0);
    if (!item) return;
    int id = item->data(Qt::UserRole).toInt();
    TransferManager &mgr = TransferManager::instance();
    TransferTask t = mgr.taskCopy(id);
    if (t.id == 0) return;
    QMenu menu(this);
    if (t.state == TransferTask::Waiting || t.state == TransferTask::Running) {
        QAction *p = menu.addAction("暂停任务");
        connect(p, &QAction::triggered, this, [this, id]() { TransferManager::instance().pauseTask(id); });
        QAction *a = menu.addAction("取消任务");
        connect(a, &QAction::triggered, this, [this, id]() { TransferManager::instance().cancelTask(id); });
    } else if (t.state == TransferTask::Paused) {
        QAction *r = menu.addAction("继续任务");
        connect(r, &QAction::triggered, this, [this, id]() { TransferManager::instance().resumeTask(id); });
        QAction *a = menu.addAction("取消任务");
        connect(a, &QAction::triggered, this, [this, id]() { TransferManager::instance().cancelTask(id); });
    }
    if (t.state == TransferTask::Failed || t.state == TransferTask::Canceled) {
        QAction *a = menu.addAction("重试");
        connect(a, &QAction::triggered, this, [this, id]() { handleTaskAction(id); });
    }
    QAction *rm = menu.addAction("移除任务");
    connect(rm, &QAction::triggered, this, [this, id]() { TransferManager::instance().removeTask(id); });
    menu.exec(m_taskTable->viewport()->mapToGlobal(pos));
}

void MainWindow::setTaskFilter(TaskFilter f) {
    if (m_taskFilter == f) return;
    m_taskFilter = f;
    auto apply = [&](QPushButton *b, bool active) {
        if (!b) return;
        b->setProperty("active", active);
        b->style()->unpolish(b);
        b->style()->polish(b);
    };
    apply(m_filterAllBtn, f == FilterAll);
    apply(m_filterActiveBtn, f == FilterActive);
    apply(m_filterDoneBtn, f == FilterDone);
    apply(m_filterFailedBtn, f == FilterFailed);
    apply(m_filterCanceledBtn, f == FilterCanceled);
    rebuildTransferTable();
}

void MainWindow::onProgressTick() {
    QVector<TransferTask> tasks = TransferManager::instance().snapshot();
    qint64 now = QDateTime::currentMSecsSinceEpoch();
    int active = 0, done = 0, failed = 0, canceled = 0;
    double totalSpeed = 0.0;
    for (const TransferTask &t : tasks) {
        const bool activeLike = (t.state == TransferTask::Waiting || t.state == TransferTask::Running ||
                                 t.state == TransferTask::Paused);
        if (activeLike) ++active;
        else if (t.state == TransferTask::Done) ++done;
        else if (t.state == TransferTask::Failed) ++failed;
        else if (t.state == TransferTask::Canceled) ++canceled;

        const int row = m_rowOfTask.value(t.id, -1);
        if (row < 0 && t.state != TransferTask::Running) continue;

        if (!m_lastTickMs.contains(t.id)) {
            m_lastTickMs.insert(t.id, now);
            m_lastDone.insert(t.id, t.done);
        }
        double spd = 0.0;
        if (t.state == TransferTask::Running) {
            qint64 lastDone = m_lastDone.value(t.id, t.done);
            qint64 lastTick = m_lastTickMs.value(t.id, now);
            qint64 delta = t.done - lastDone;
            double dt = (now - lastTick) / 1000.0;
            if (dt > 0.0) {
                double inst = delta > 0 ? (double)delta / dt : 0.0;
                double prev = m_speedSmoothed.value(t.id, inst);
                double s = prev * 0.55 + inst * 0.45;
                if (s < 0) s = 0;
                m_speedSmoothed.insert(t.id, s);
                spd = s;
            } else {
                spd = m_speedSmoothed.value(t.id, 0.0);
            }
            totalSpeed += spd;
        }
        m_lastDone.insert(t.id, t.done);
        m_lastTickMs.insert(t.id, now);
        if (row < 0) continue;

        QProgressBar *bar = qobject_cast<QProgressBar *>(m_taskTable->cellWidget(row, 2));
        QLabel *speedLbl = qobject_cast<QLabel *>(m_taskTable->cellWidget(row, 3));
        QLabel *statusLbl = qobject_cast<QLabel *>(m_taskTable->cellWidget(row, 4));
        QWidget *opCell = m_taskTable->cellWidget(row, 5);
        QPushButton *primaryBtn = opCell ? opCell->findChild<QPushButton *>("taskPrimaryBtn") : nullptr;
        QPushButton *cancelBtn = opCell ? opCell->findChild<QPushButton *>("taskCancelBtn") : nullptr;

        if (bar) {
            int phasePermille = 0;
            if (t.size > 0) phasePermille = (int)qBound<qint64>(0, t.done * 1000 / t.size, 1000);
            int overallPermille = phasePermille;
            if (t.kind == TransferTask::Upload && t.state != TransferTask::Done) {
                const int kFirstPhaseWeight = 100; // 缓存/校验占前 10%，上传占后 90%
                bool firstPhase = (t.md5.isEmpty() && t.sha1.isEmpty());
                if (firstPhase) overallPermille = phasePermille * kFirstPhaseWeight / 1000;
                else overallPermille = kFirstPhaseWeight + phasePermille * (1000 - kFirstPhaseWeight) / 1000;
            }
            if (t.state == TransferTask::Done) overallPermille = 1000;
            if (bar->value() != overallPermille) bar->setValue(overallPermille);
            if (bar->format() != "%p%") bar->setFormat("%p%");
        }
        if (speedLbl) {
            bool running = (t.state == TransferTask::Running);
            QString txt = running && spd > 0.5 ? humanSize((qint64)spd) + "/s" : "—";
            if (speedLbl->text() != txt) speedLbl->setText(txt);
        }
        if (statusLbl) {
            int phasePct = 0;
            if (t.size > 0) phasePct = (int)qBound<qint64>(0, (t.done * 100 + t.size / 2) / t.size, 100);
            QString st;
            if (t.state == TransferTask::Failed) {
                st = "失败：" + t.error;
            } else if (t.state == TransferTask::Canceled) {
                st = "已取消";
            } else if (t.state == TransferTask::Done) {
                st = t.phase;
            } else if (t.state == TransferTask::Paused) {
                if (t.kind == TransferTask::Upload) {
                    bool first = (t.md5.isEmpty() && t.sha1.isEmpty());
                    QString base = first ? (t.cachePath.isEmpty() ? "校验" : "缓存") : "上传";
                    st = QString("已暂停(%1 %2%)").arg(base).arg(phasePct);
                } else {
                    st = QString("已暂停(下载 %1%)").arg(phasePct);
                }
            } else {
                QString ph = t.phase;
                if (ph.isEmpty() || ph == "等待中") {
                    st = ph.isEmpty() ? "等待中" : ph;
                } else {
                    if (ph.startsWith("继续上传")) ph = "继续上传";
                    else if (ph.startsWith("继续下载")) ph = "继续下载";
                    if (ph == "获取下载链接" || ph.startsWith("失败重试") || ph.startsWith("传输无响应"))
                        st = ph;
                    else st = QString("%1(%2%)").arg(ph).arg(phasePct);
                }
            }
            if (statusLbl->text() != st) statusLbl->setText(st);
            if (statusLbl->toolTip() != t.error) statusLbl->setToolTip(t.error);
            QString style;
            if (t.state == TransferTask::Failed) style = "color:#d93025;";
            else if (t.state == TransferTask::Done) style = "color:#12a150;";
            if (statusLbl->styleSheet() != style) statusLbl->setStyleSheet(style);
        }
        if (primaryBtn) {
            QString txt;
            if (t.state == TransferTask::Waiting || t.state == TransferTask::Running) txt = "暂停";
            else if (t.state == TransferTask::Paused) txt = "继续";
            else if (t.state == TransferTask::Failed) txt = "重试";
            else txt = "移除";
            if (primaryBtn->text() != txt) primaryBtn->setText(txt);
        }
        if (cancelBtn) {
            bool showCancel = (t.state == TransferTask::Waiting || t.state == TransferTask::Running ||
                               t.state == TransferTask::Paused);
            if (cancelBtn->isVisibleTo(opCell) != showCancel) cancelBtn->setVisible(showCancel);
        }
    }
    if (m_filterActiveBtn) m_filterActiveBtn->setText(QString("进行中 %1").arg(active));
    if (m_filterDoneBtn) m_filterDoneBtn->setText(QString("已完成 %1").arg(done));
    if (m_filterFailedBtn) m_filterFailedBtn->setText(QString("失败 %1").arg(failed));
    if (m_filterCanceledBtn) m_filterCanceledBtn->setText(QString("已取消 %1").arg(canceled));
    if (m_speedSummary) {
        if (tasks.isEmpty()) m_speedSummary->setText("暂无传输任务");
        else if (totalSpeed > 0.5) m_speedSummary->setText(QString("总速度 %1/s").arg(humanSize((qint64)totalSpeed)));
        else m_speedSummary->setText("总速度 0 B/s");
    }
    qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (nowMs - m_lastTasksStateSaveMs > 5000 && TransferManager::instance().activeCount() > 0) {
        m_lastTasksStateSaveMs = nowMs;
        TransferManager::instance().saveTasksState();
    }
    if (m_shutdownCheck && m_shutdownCheck->isChecked()) {
        if (active > 0) {
            m_shutdownArmed = true;
            if (m_shutdownTimer && m_shutdownTimer->isActive()) {
                m_shutdownTimer->stop();
                m_shutdownTriggered = false;
                statusBar()->showMessage("检测到新的传输任务，已取消关机倒计时", 4000);
            }
        } else if (m_shutdownArmed && !m_shutdownTriggered) {
            if (failed > 0) {
                m_shutdownArmed = false;
                QSignalBlocker b(m_shutdownCheck);
                m_shutdownCheck->setChecked(false);
                statusBar()->showMessage("有传输任务失败，已取消自动关机", 6000);
                if (m_tray) m_tray->showMessage("夸克网盘", "有传输任务失败，已取消自动关机", QSystemTrayIcon::Warning, 4000);
            } else if (done > 0) {
                m_shutdownTriggered = true;
                if (m_shutdownTimer) m_shutdownTimer->start();
                statusBar()->showMessage("所有传输任务已完成，5 秒后自动关机（取消请取消勾选）", 6000);
                if (m_tray) m_tray->showMessage("夸克网盘", "所有传输任务已完成，5 秒后自动关机（取消请取消勾选）", QSystemTrayIcon::Information, 5000);
            } else if (canceled > 0) {
                m_shutdownArmed = false;
                QSignalBlocker b(m_shutdownCheck);
                m_shutdownCheck->setChecked(false);
                statusBar()->showMessage("任务已全部取消，未自动关机", 5000);
            }
        }
    }
}

void MainWindow::triggerShutdownAfterDone() {
    if (!m_shutdownCheck || !m_shutdownCheck->isChecked() || !m_shutdownArmed) return;
    QVector<TransferTask> tasks = TransferManager::instance().snapshot();
    int active = 0, failed = 0;
    for (const TransferTask &t : tasks) {
        if (t.state == TransferTask::Waiting || t.state == TransferTask::Running ||
            t.state == TransferTask::Paused) ++active;
        else if (t.state == TransferTask::Failed) ++failed;
    }
    if (active > 0 || failed > 0) {
        m_shutdownTriggered = false;
        statusBar()->showMessage("传输状态有变化，已取消自动关机", 5000);
        return;
    }
    TransferManager::instance().saveTasksState();
    statusBar()->showMessage("所有传输任务已完成，正在关机...", 5000);
    if (m_tray) m_tray->showMessage("夸克网盘", "所有传输任务已完成，正在关机...", QSystemTrayIcon::Information, 3000);
    QProcess::startDetached("systemctl", {"poweroff"});
}

void MainWindow::onDirectoryChanged(const QString &fid) {
    TransferManager::instance().invalidateRemoteListing(fid);
    if (m_pathPos < 0 || m_pathPos >= m_path.size() || m_path[m_pathPos].fid != fid) return;
    m_pendingDirReload = true;
    if (m_dirReloadTimer) m_dirReloadTimer->start();
}

void MainWindow::onStatusMessage(const QString &msg) {
    statusBar()->showMessage(msg, 8000);
}

void MainWindow::expandTransferPanel() {
    if (m_transferCollapsed) setTransferCollapsed(false);
}

void MainWindow::setTransferCollapsed(bool collapsed) {
    if (collapsed && !m_transferCollapsed && m_mainSplitter) {
        auto sz = m_mainSplitter->sizes();
        if (sz.size() > 1 && sz[1] > 60) m_transferExpandedHeight = sz[1];
    }
    m_transferCollapsed = collapsed;
    m_taskTable->setVisible(!collapsed);
    if (m_shutdownBar) m_shutdownBar->setVisible(!collapsed);
    m_collapseBtn->setText(collapsed ? "展开 ▴" : "收起 ▾");
    m_transferPanel->setMaximumHeight(collapsed ? 52 : QWIDGETSIZE_MAX);
    if (m_mainSplitter) {
        auto sz = m_mainSplitter->sizes();
        if (sz.size() > 1) {
            int total = sz[0] + sz[1];
            int want = collapsed ? 52 : qBound(80, m_transferExpandedHeight, qMax(80, total - 120));
            m_mainSplitter->setSizes({total - want, want});
        }
    }
}


static QString runRemoteDirPicker(QWidget *parent, const QString &initialRel) {
    QDialog dlg(parent);
    dlg.setWindowTitle("选择网盘目录");
    dlg.resize(520, 420);
    QVBoxLayout *lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(16, 14, 16, 14);
    lay->setSpacing(10);

    QHBoxLayout *navRow = new QHBoxLayout();
    navRow->setSpacing(8);
    QPushButton *upBtn = new QPushButton("上一级", &dlg);
    QLabel *pathLabel = new QLabel(&dlg);
    pathLabel->setObjectName("Breadcrumb");
    navRow->addWidget(upBtn);
    navRow->addWidget(pathLabel, 1);
    lay->addLayout(navRow);

    QListWidget *list = new QListWidget(&dlg);
    list->setStyleSheet("QListWidget { background:#ffffff; border:1px solid #e4e8f0; border-radius:8px; } QListWidget::item { padding:6px 8px; }");
    lay->addWidget(list, 1);

    QLabel *hint = new QLabel("双击文件夹进入下一级；当前所在的文件夹即为所选目录。", &dlg);
    hint->setObjectName("Muted");
    lay->addWidget(hint);

    QHBoxLayout *btnRow = new QHBoxLayout();
    btnRow->addStretch();
    QPushButton *cancelBtn = new QPushButton("取消", &dlg);
    QPushButton *okBtn = new QPushButton("确定", &dlg);
    okBtn->setObjectName("PrimaryBtn");
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(okBtn);
    lay->addLayout(btnRow);

    QStringList relParts;
    QStringList fidStack;
    fidStack << "0";

    auto loadCurrent = [&]() {
        list->clear();
        pathLabel->setText("夸克网盘" + (relParts.isEmpty() ? QString() : "/" + relParts.join("/")));
        upBtn->setEnabled(!relParts.isEmpty());
        okBtn->setEnabled(!relParts.isEmpty());
        QVector<QuarkFile> entries;
        QString err;
        if (!QuarkApi::instance().listDir(fidStack.last(), entries, err)) {
            hint->setText("读取网盘目录失败：" + err);
            hint->setStyleSheet("color:#d93025;");
            return;
        }
        hint->setText("双击文件夹进入下一级；当前所在的文件夹即为所选目录。");
        hint->setStyleSheet("");
        QVector<QuarkFile> dirs;
        for (const QuarkFile &f : entries)
            if (f.dir) dirs.append(f);
        std::sort(dirs.begin(), dirs.end(), [](const QuarkFile &a, const QuarkFile &b) {
            return QString::localeAwareCompare(a.name, b.name) < 0;
        });
        for (const QuarkFile &f : dirs) {
            QListWidgetItem *it = new QListWidgetItem(f.name, list);
            it->setData(Qt::UserRole, f.fid);
            it->setToolTip(f.name);
        }
        if (dirs.isEmpty())
            list->addItem(new QListWidgetItem("（当前文件夹下没有子文件夹）", list));
    };

    auto stepInto = [&](const QuarkFile &f) {
        relParts << f.name;
        fidStack << f.fid;
        loadCurrent();
    };

    // 从当前填写的网盘目录开始浏览（解析不到则回到根目录）
    {
        QStringList segs;
        for (const QString &seg : initialRel.split('/', Qt::SkipEmptyParts)) {
            QString t = seg.trimmed();
            if (!t.isEmpty() && t != "." && t != "..") segs << t;
        }
        for (const QString &seg : segs) {
            QVector<QuarkFile> entries;
            QString err;
            if (!QuarkApi::instance().listDir(fidStack.last(), entries, err)) break;
            bool found = false;
            for (const QuarkFile &f : entries) {
                if (f.dir && f.name == seg) {
                    relParts << f.name;
                    fidStack << f.fid;
                    found = true;
                    break;
                }
            }
            if (!found) break;
        }
        loadCurrent();
    }

    QObject::connect(upBtn, &QPushButton::clicked, &dlg, [&]() {
        if (relParts.isEmpty()) return;
        relParts.removeLast();
        fidStack.removeLast();
        loadCurrent();
    });
    QObject::connect(list, &QListWidget::itemDoubleClicked, &dlg, [&](QListWidgetItem *it) {
        QString fid = it ? it->data(Qt::UserRole).toString() : QString();
        if (fid.isEmpty()) return;
        QuarkFile f;
        f.fid = fid;
        f.name = it->text();
        f.dir = true;
        stepInto(f);
    });
    QObject::connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    QObject::connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);

    if (dlg.exec() != QDialog::Accepted) return QString();
    return relParts.join("/");
}

static bool runSyncGroupDialog(QWidget *parent, SyncGroup &g, bool isNew) {
    QDialog dlg(parent);
    dlg.setWindowTitle(isNew ? "添加同步组" : "修改同步组");
    dlg.resize(600, 330);
    QVBoxLayout *lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(18, 16, 18, 16);
    lay->setSpacing(12);
    QFormLayout *form = new QFormLayout();
    form->setSpacing(10);
    form->setLabelAlignment(Qt::AlignRight);

    QWidget *localRow = new QWidget(&dlg);
    QHBoxLayout *localLay = new QHBoxLayout(localRow);
    localLay->setContentsMargins(0, 0, 0, 0);
    localLay->setSpacing(6);
    QLineEdit *localEdit = new QLineEdit(g.localDir, localRow);
    localEdit->setPlaceholderText("例如：/media/chenchao/家庭存储/图片");
    QPushButton *browseBtn = new QPushButton("浏览...", localRow);
    QObject::connect(browseBtn, &QPushButton::clicked, &dlg, [&dlg, localEdit]() {
        QString d = QFileDialog::getExistingDirectory(&dlg, "选择本地目录", localEdit->text());
        if (!d.isEmpty()) localEdit->setText(d);
    });
    localLay->addWidget(localEdit, 1);
    localLay->addWidget(browseBtn);
    form->addRow("本地目录：", localRow);

    QWidget *remoteRow = new QWidget(&dlg);
    QHBoxLayout *remoteLay = new QHBoxLayout(remoteRow);
    remoteLay->setContentsMargins(0, 0, 0, 0);
    remoteLay->setSpacing(6);
    QLineEdit *remoteEdit = new QLineEdit(g.remotePath, remoteRow);
    remoteEdit->setPlaceholderText("例如：图片 或 备份恢复/deepin备份");
    QPushButton *remoteBrowseBtn = new QPushButton("浏览...", remoteRow);
    QObject::connect(remoteBrowseBtn, &QPushButton::clicked, &dlg, [&dlg, remoteEdit]() {
        QString rel = runRemoteDirPicker(&dlg, remoteEdit->text());
        if (!rel.isEmpty()) remoteEdit->setText(rel);
    });
    remoteLay->addWidget(remoteEdit, 1);
    remoteLay->addWidget(remoteBrowseBtn);
    form->addRow("网盘目录：", remoteRow);

    QCheckBox *enabledCheck = new QCheckBox("启用该同步组", &dlg);
    enabledCheck->setChecked(g.enabled);
    form->addRow("状态：", enabledCheck);
    lay->addLayout(form);

    QLabel *hint = new QLabel(
        "以本地目录为准单向同步到“夸克网盘/<网盘目录>”：本地新增或修改的文件会上传并覆盖远程同名文件，"
        "本地删除的文件也会从远程删除。\n"
        "首次同步时同名且大小相同的文件视为一致；之后按文件大小与修改时间判断是否变化。", &dlg);
    hint->setWordWrap(true);
    hint->setObjectName("Muted");
    lay->addWidget(hint);
    lay->addStretch();

    QHBoxLayout *btnRow = new QHBoxLayout();
    btnRow->addStretch();
    QPushButton *cancelBtn = new QPushButton("取消", &dlg);
    QPushButton *saveBtn = new QPushButton("保存", &dlg);
    saveBtn->setObjectName("PrimaryBtn");
    QObject::connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    QObject::connect(saveBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(saveBtn);
    lay->addLayout(btnRow);

    if (dlg.exec() != QDialog::Accepted) return false;
    g.localDir = localEdit->text().trimmed();
    g.remotePath = remoteEdit->text().trimmed();
    g.enabled = enabledCheck->isChecked();
    return true;
}

QWidget *MainWindow::createSyncPage() {
    QWidget *page = new QWidget();
    QVBoxLayout *lay = new QVBoxLayout(page);
    lay->setContentsMargins(16, 14, 16, 12);
    lay->setSpacing(10);

    QLabel *desc = new QLabel(
        "以本地目录为准单向同步到夸克网盘：本地新增或修改的文件会上传（覆盖远程同名文件），本地删除的文件也会从远程删除。"
        "自动同步开启时：启动自动检查、每 5 分钟定期检查、并监控本地目录变化。");
    desc->setWordWrap(true);
    desc->setObjectName("Muted");
    lay->addWidget(desc);

    m_autoSyncBox = new QCheckBox("自动同步（启动检查 + 每 5 分钟检查 + 本地变化监控）");
    m_autoSyncBox->setChecked(SyncManager::instance().autoSync());
    connect(m_autoSyncBox, &QCheckBox::toggled, this, &MainWindow::onAutoSyncToggled);
    lay->addWidget(m_autoSyncBox);

    m_syncList = new QListWidget(page);
    m_syncList->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_syncList->setStyleSheet("QListWidget { background:#ffffff; border:1px solid #e4e8f0; border-radius:8px; } QListWidget::item { padding:0px; }");
    m_syncList->setMinimumHeight(180);
    connect(m_syncList, &QListWidget::itemSelectionChanged, this, &MainWindow::onSyncSelectionChanged);
    lay->addWidget(m_syncList, 1);

    QHBoxLayout *btnRow = new QHBoxLayout();
    btnRow->setSpacing(8);
    QPushButton *addBtn = new QPushButton("添加组...");
    connect(addBtn, &QPushButton::clicked, this, &MainWindow::addSyncGroup);
    m_syncEditBtn = new QPushButton("修改...");
    connect(m_syncEditBtn, &QPushButton::clicked, this, &MainWindow::editSyncGroup);
    m_syncDelBtn = new QPushButton("删除");
    connect(m_syncDelBtn, &QPushButton::clicked, this, &MainWindow::deleteSyncGroup);
    btnRow->addWidget(addBtn);
    btnRow->addWidget(m_syncEditBtn);
    btnRow->addWidget(m_syncDelBtn);
    btnRow->addStretch();
    QPushButton *checkAllBtn = new QPushButton("立即检查全部");
    connect(checkAllBtn, &QPushButton::clicked, this, &MainWindow::checkAllSyncGroups);
    m_syncSelectedBtn = new QPushButton("立即同步所选");
    m_syncSelectedBtn->setObjectName("PrimaryBtn");
    connect(m_syncSelectedBtn, &QPushButton::clicked, this, &MainWindow::syncSelectedGroups);
    btnRow->addWidget(checkAllBtn);
    btnRow->addWidget(m_syncSelectedBtn);
    lay->addLayout(btnRow);

    QLabel *note = new QLabel(
        "网盘目录填写网盘内相对路径即可，例如：图片 或 备份恢复/deepin备份（实际对应“夸克网盘/”下的目录）。"
        "勾选表示启用该组；取消勾选只暂停自动检查，不会删除配置。同步上传会复用下方“传输列表”。");
    note->setWordWrap(true);
    note->setObjectName("Muted");
    lay->addWidget(note);
    return page;
}

void MainWindow::updateSyncSelectionButtons() {
    int n = m_syncList ? m_syncList->selectedItems().size() : 0;
    if (m_syncEditBtn) m_syncEditBtn->setEnabled(n == 1);
    if (m_syncDelBtn) m_syncDelBtn->setEnabled(n >= 1);
    if (m_syncSelectedBtn) m_syncSelectedBtn->setEnabled(n >= 1);
}

void MainWindow::onSyncSelectionChanged() {
    updateSyncSelectionButtons();
}

void MainWindow::refreshSyncList() {
    if (!m_syncList) return;
    SyncManager &sm = SyncManager::instance();
    QVector<SyncGroup> groups = sm.groups();
    if (m_autoSyncBox) {
        QSignalBlocker b(m_autoSyncBox);
        m_autoSyncBox->setChecked(sm.autoSync());
    }
    QStringList oldIds, newIds;
    for (int i = 0; i < m_syncList->count(); ++i)
        oldIds << m_syncList->item(i)->data(Qt::UserRole).toString();
    for (const SyncGroup &g : groups) newIds << g.id;
    if (oldIds == newIds) {
        for (const SyncGroup &g : groups) {
            QLabel *l2 = m_syncStatusLabels.value(g.id, nullptr);
            if (!l2) continue;
            SyncGroupStatus st = sm.status(g.id);
            l2->setText(QString("→ 夸克网盘/%1  [%2] %3")
                            .arg(g.remotePath, g.enabled ? "已启用" : "已停用", st.text));
            l2->setToolTip(st.text);
            l2->setStyleSheet(st.state == "error" ? "color:#d93025;" : "color:#5a6474;");
        }
        return;
    }

    QSet<QString> selectedIds;
    for (QListWidgetItem *it : m_syncList->selectedItems())
        selectedIds.insert(it->data(Qt::UserRole).toString());
    m_syncList->blockSignals(true);
    m_syncList->clear();
    m_syncStatusLabels.clear();
    for (const SyncGroup &g : groups) {
        QListWidgetItem *item = new QListWidgetItem();
        item->setData(Qt::UserRole, g.id);
        item->setSizeHint(QSize(100, 58));
        QWidget *row = new QWidget();
        row->setAttribute(Qt::WA_TranslucentBackground);
        row->setAutoFillBackground(false);
        QHBoxLayout *rl = new QHBoxLayout(row);
        rl->setContentsMargins(10, 6, 10, 6);
        rl->setSpacing(8);
        QCheckBox *cb = new QCheckBox();
        cb->setChecked(g.enabled);
        cb->setToolTip(g.enabled ? "已启用，取消勾选可暂停自动检查" : "已停用，勾选可启用");
        QString gid = g.id;
        connect(cb, &QCheckBox::toggled, this, [gid](bool on) {
            SyncManager::instance().setGroupEnabled(gid, on);
        });
        rl->addWidget(cb);
        QVBoxLayout *vl = new QVBoxLayout();
        vl->setSpacing(2);
        QLabel *l1 = new QLabel(g.localDir);
        l1->setStyleSheet("font-weight:600; color:#1f2329; background: transparent;");
        l1->setToolTip(g.localDir);
        SyncGroupStatus st = sm.status(g.id);
        QLabel *l2 = new QLabel(QString("→ 夸克网盘/%1  [%2] %3")
                                    .arg(g.remotePath, g.enabled ? "已启用" : "已停用", st.text));
        l2->setStyleSheet(st.state == "error" ? "color:#d93025; background: transparent;" : "color:#5a6474; background: transparent;");
        l2->setToolTip(st.text);
        m_syncStatusLabels.insert(g.id, l2);
        vl->addWidget(l1);
        vl->addWidget(l2);
        rl->addLayout(vl, 1);
        m_syncList->addItem(item);
        m_syncList->setItemWidget(item, row);
    }
    m_syncList->blockSignals(false);
    if (!selectedIds.isEmpty()) {
        for (int i = 0; i < m_syncList->count(); ++i) {
            QListWidgetItem *it = m_syncList->item(i);
            if (selectedIds.contains(it->data(Qt::UserRole).toString())) it->setSelected(true);
        }
    } else if (m_syncList->count() > 0) {
        m_syncList->setCurrentRow(0);
    }
    updateSyncSelectionButtons();
}

void MainWindow::onAutoSyncToggled(bool on) {
    SyncManager::instance().setAutoSync(on);
}

void MainWindow::addSyncGroup() {
    SyncGroup g;
    g.enabled = true;
    if (!runSyncGroupDialog(this, g, true)) return;
    QString err;
    if (!SyncManager::instance().addGroup(g, &err)) {
        QMessageBox::warning(this, "添加同步组失败", err);
        return;
    }
    statusBar()->showMessage("已添加同步组：" + g.localDir + " → 夸克网盘/" + g.remotePath, 5000);
}

void MainWindow::editSyncGroup() {
    QListWidgetItem *item = m_syncList->currentItem();
    if (!item) return;
    QString id = item->data(Qt::UserRole).toString();
    SyncGroup g = SyncManager::instance().groupById(id);
    if (g.id.isEmpty()) return;
    if (!runSyncGroupDialog(this, g, false)) return;
    QString err;
    if (!SyncManager::instance().updateGroup(g, &err)) {
        QMessageBox::warning(this, "修改同步组失败", err);
        return;
    }
    statusBar()->showMessage("已保存同步组修改", 5000);
}

void MainWindow::deleteSyncGroup() {
    QStringList ids;
    for (QListWidgetItem *it : m_syncList->selectedItems())
        ids << it->data(Qt::UserRole).toString();
    if (ids.isEmpty()) return;
    QMessageBox box(this);
    box.setWindowTitle("确认删除");
    box.setIcon(QMessageBox::Warning);
    box.setText(QString("确定删除选中的 %1 个同步组吗？").arg(ids.size()));
    box.setInformativeText("只会删除同步配置，不会删除本地文件或网盘文件。");
    QPushButton *delBtn = box.addButton("删除", QMessageBox::AcceptRole);
    QPushButton *cancelBtn = box.addButton("取消", QMessageBox::RejectRole);
    box.setDefaultButton(cancelBtn);
    box.exec();
    if (box.clickedButton() != delBtn) return;
    for (const QString &id : ids) SyncManager::instance().removeGroup(id);
    refreshSyncList();
}

void MainWindow::checkAllSyncGroups() {
    SyncManager::instance().checkAll();
    statusBar()->showMessage("开始检查全部同步组...", 4000);
}

void MainWindow::syncSelectedGroups() {
    QStringList ids;
    for (QListWidgetItem *it : m_syncList->selectedItems())
        ids << it->data(Qt::UserRole).toString();
    if (ids.isEmpty()) {
        statusBar()->showMessage("请先选择要同步的同步组", 4000);
        return;
    }
    SyncManager::instance().syncGroups(ids);
    expandTransferPanel();
    statusBar()->showMessage("开始检查并同步所选同步组（上传任务会出现在传输列表）...", 5000);
}

void MainWindow::setupTray() {
    if (!QSystemTrayIcon::isSystemTrayAvailable()) {
        qApp->setQuitOnLastWindowClosed(true);
        return;
    }
    QIcon trayIcon = QIcon::fromTheme("quark-netdisk", QIcon(":/quark-netdisk.png"));
    m_tray = new QSystemTrayIcon(trayIcon, this);
    m_tray->setToolTip("夸克网盘");
    m_trayMenu = new QMenu();
    m_trayToggleAction = m_trayMenu->addAction("隐藏主窗口");
    connect(m_trayToggleAction, &QAction::triggered, this, &MainWindow::toggleWindowVisibility);
    QAction *syncAct = m_trayMenu->addAction("手动同步");
    connect(syncAct, &QAction::triggered, this, &MainWindow::manualSyncFromTray);
    m_trayMenu->addSeparator();
    QAction *quitAct = m_trayMenu->addAction("退出");
    connect(quitAct, &QAction::triggered, this, &MainWindow::quitApplication);
    m_tray->setContextMenu(m_trayMenu);
    connect(m_trayMenu, &QMenu::aboutToShow, this, [this]() {
        if (m_trayToggleAction)
            m_trayToggleAction->setText(isVisible() && !isMinimized() ? "隐藏主窗口" : "显示主窗口");
    });
    connect(m_tray, &QSystemTrayIcon::activated, this, &MainWindow::onTrayActivated);
    m_tray->show();
    qApp->setQuitOnLastWindowClosed(false);
}

void MainWindow::onTrayActivated(QSystemTrayIcon::ActivationReason reason) {
    if (reason == QSystemTrayIcon::Trigger) toggleWindowVisibility();
}

void MainWindow::toggleWindowVisibility() {
    if (isVisible() && !isMinimized()) {
        hide();
    } else {
        showNormal();
        raise();
        activateWindow();
    }
}

void MainWindow::manualSyncFromTray() {
    SyncManager::instance().checkAndSyncAll();
    if (m_tray) m_tray->showMessage("夸克网盘", "已开始手动同步：检查并同步所有启用的同步组", QSystemTrayIcon::Information, 3000);
    statusBar()->showMessage("已开始手动同步（托盘触发）", 5000);
}

void MainWindow::quitApplication() {
    TransferManager &mgr = TransferManager::instance();
    int active = mgr.activeCount();
    if (active > 0) {
        QMessageBox box(this);
        box.setWindowTitle("确认退出");
        box.setIcon(QMessageBox::Warning);
        box.setText(QString("还有 %1 个传输任务正在进行，退出前会自动暂停并保存进度。").arg(active));
        box.setInformativeText("下次启动时这些任务会恢复为已暂停状态，可以继续传输。确定要退出夸克网盘吗？");
        QPushButton *quitBtn = box.addButton("退出", QMessageBox::AcceptRole);
        QPushButton *cancelBtn = box.addButton("取消", QMessageBox::RejectRole);
        box.setDefaultButton(cancelBtn);
        box.exec();
        if (box.clickedButton() != quitBtn) return;
    }
    m_quitRequested = true;
    if (m_shutdownTimer) m_shutdownTimer->stop();
    pauseAllTasks();
    mgr.waitForRunningStop(5000);
    mgr.saveTasksState();
    SyncManager::instance().shutdown();
    if (m_tray) m_tray->hide();
    QApplication::quit();
}

void MainWindow::closeEvent(QCloseEvent *event) {
    AppConfig &cfg = AppConfig::instance();
    TransferManager &mgr = TransferManager::instance();
    if (!m_quitRequested && cfg.closeToTray && m_tray && m_tray->isVisible()) {
        event->ignore();
        bool hadActive = mgr.activeCount() > 0;
        pauseAllTasks();
        mgr.saveTasksState();
        hide();
        if (hadActive && m_tray) {
            m_tray->showMessage("夸克网盘", "已最小化到系统托盘并自动暂停传输任务；点击托盘图标可继续", QSystemTrayIcon::Information, 4000);
        } else if (!m_trayHintShown && m_tray) {
            m_trayHintShown = true;
            m_tray->showMessage("夸克网盘", "已最小化到系统托盘，点击托盘图标可显示/隐藏窗口", QSystemTrayIcon::Information, 3000);
        }
        return;
    }
    pauseAllTasks();
    mgr.waitForRunningStop(5000);
    mgr.saveTasksState();
    SyncManager::instance().shutdown();
    event->accept();
}

void MainWindow::startMinimized() {
    if (m_tray && m_tray->isVisible()) {
        hide();
    } else {
        showNormal();
    }
}
