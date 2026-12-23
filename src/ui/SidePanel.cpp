// SPDX-License-Identifier: GPL-3.0-only
#include "SidePanel.h"
#include "Busy.h"

#include "../app/AppSettings.h"
#include "../app/Icons.h"
#include "../app/Theme.h"
#include "../audio/Player.h"
#include "../core/AudioFile.h"
#include "../core/Source.h"
#include "BlockPanel.h"
#include "Hardware.h"
#include "WaveformView.h"

#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QFileDialog>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QProcess>
#include <QProgressBar>
#include <QSettings>
#include <QStandardPaths>
#include <QTabWidget>
#include <QThreadPool>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace tc {

namespace {

// Keys a list uses itself, before the window's shortcuts (Delete, arrows, Space…) take them.
class ListKeys : public QObject {
public:
    ListKeys(QObject* parent, std::vector<int> keys, std::function<bool(QKeyEvent*)> press)
        : QObject(parent), m_keys(std::move(keys)), m_press(std::move(press)) {}

protected:
    bool eventFilter(QObject* o, QEvent* e) override
    {
        if (e->type() == QEvent::ShortcutOverride) {
            auto* k = static_cast<QKeyEvent*>(e);
            if ((k->modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier &&
                std::find(m_keys.begin(), m_keys.end(), k->key()) != m_keys.end()) {
                e->accept();
                return true;
            }
        } else if (e->type() == QEvent::KeyPress && m_press) {
            if (m_press(static_cast<QKeyEvent*>(e)))
                return true;
        }
        return QObject::eventFilter(o, e);
    }

private:
    std::vector<int> m_keys;
    std::function<bool(QKeyEvent*)> m_press;
};

QToolButton* smallButton(const QString& text, const QString& icon, const QString& tip, QWidget* parent)
{
    auto* b = new QToolButton(parent);
    b->setText(text);
    if (!icon.isEmpty())
        b->setIcon(Icons::make(icon));
    b->setToolButtonStyle(text.isEmpty() ? Qt::ToolButtonIconOnly : (icon.isEmpty() ? Qt::ToolButtonTextOnly : Qt::ToolButtonTextBesideIcon));
    b->setIconSize(QSize(16, 16));
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}

QString shortTime(int64_t frames, int rate)
{
    return timeText(frames, rate);
}

// Shows the file in Windows Explorer, selected.
void revealInExplorer(const QString& path)
{
#ifdef Q_OS_WIN
    QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,"), QDir::toNativeSeparators(path)});
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
}

class MarkerTree : public QTreeWidget {
public:
    using QTreeWidget::QTreeWidget;
    bool editing() const { return state() == EditingState; }
};

// A list that drags its audio files out as file links (drop them on the waveform to import).
class FileTree : public QTreeWidget {
public:
    using QTreeWidget::QTreeWidget;

protected:
    QStringList mimeTypes() const override { return {QStringLiteral("text/uri-list")}; }
    QMimeData* mimeData(const QList<QTreeWidgetItem*>& items) const override
    {
        QList<QUrl> urls;
        for (QTreeWidgetItem* it : items)
            if (!it->data(0, Qt::UserRole + 1).toBool())
                urls << QUrl::fromLocalFile(it->data(0, Qt::UserRole).toString());
        if (urls.isEmpty())
            return nullptr;
        auto* m = new QMimeData;
        m->setUrls(urls);
        return m;
    }
    Qt::DropActions supportedDragActions() const { return Qt::CopyAction; }
};

} // namespace

// ================================================================ markers

MarkerPanel::MarkerPanel(Project* project, QWidget* parent) : QWidget(parent), m_project(project)
{
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(6, 6, 6, 6);
    lay->setSpacing(5);

    auto* bar = new QHBoxLayout;
    bar->setSpacing(3);
    auto* add = smallButton(tr("Add"), QStringLiteral("marker"), tr("Add a marker at the cursor or the position heard (M)"), this);
    auto* rename = smallButton(tr("Rename"), QString(), tr("Change the name of the marker (F2, or double-click the name)"), this);
    auto* del = smallButton(tr("Delete"), QString(), tr("Delete the chosen markers (Delete)"), this);
    bar->addWidget(add);
    bar->addWidget(rename);
    bar->addWidget(del);
    bar->addStretch();
    bar->addWidget(new HelpButton(QStringLiteral("markers"), this));
    lay->addLayout(bar);

    m_filter = new QLineEdit(this);
    m_filter->setPlaceholderText(tr("Find a marker by name"));
    m_filter->setClearButtonEnabled(true);
    lay->addWidget(m_filter);

    m_list = new MarkerTree(this);
    m_list->setColumnCount(3);
    m_list->setHeaderLabels({QStringLiteral("#"), tr("Time"), tr("Name")});
    m_list->setRootIsDecorated(false);
    m_list->setUniformRowHeights(true);
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_list->setEditTriggers(QAbstractItemView::EditKeyPressed);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_list->header()->setStretchLastSection(true);
    m_list->setToolTip(tr("Click a marker to go there. Double-click the name to change it; double-click the time to play from there."));
    lay->addWidget(m_list, 1);

    m_count = Theme::makeLabel(QString(), "muted", this);
    m_count->setWordWrap(true);
    lay->addWidget(m_count);

    m_list->installEventFilter(new ListKeys(m_list, {Qt::Key_Delete, Qt::Key_Backspace, Qt::Key_F2, Qt::Key_Return, Qt::Key_Enter, Qt::Key_Up,
                                                     Qt::Key_Down, Qt::Key_Home, Qt::Key_End, Qt::Key_PageUp, Qt::Key_PageDown},
                                            [this](QKeyEvent* k) {
                                                if (static_cast<MarkerTree*>(m_list)->editing())
                                                    return false;
                                                if (k->key() == Qt::Key_Delete || k->key() == Qt::Key_Backspace) {
                                                    removeSelected();
                                                    return true;
                                                }
                                                if ((k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) && m_list->currentItem()) {
                                                    emit playRequested(m_project->markers()[size_t(indexOf(m_list->currentItem()))].at);
                                                    return true;
                                                }
                                                if (k->key() == Qt::Key_F2 && m_list->currentItem()) {
                                                    m_list->editItem(m_list->currentItem(), 2);
                                                    return true;
                                                }
                                                return false;
                                            }));

    connect(add, &QToolButton::clicked, this, &MarkerPanel::addRequested);
    connect(rename, &QToolButton::clicked, this, [this]() {
        if (QTreeWidgetItem* it = m_list->currentItem())
            m_list->editItem(it, 2);
    });
    connect(del, &QToolButton::clicked, this, &MarkerPanel::removeSelected);
    connect(m_filter, &QLineEdit::textChanged, this, &MarkerPanel::rebuild);
    connect(m_list, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* it) {
        if (!m_rebuilding && it)
            emit jumpRequested(m_project->markers()[size_t(indexOf(it))].at);
    });
    connect(m_list, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* it) {
        emit jumpRequested(m_project->markers()[size_t(indexOf(it))].at);
    });
    connect(m_list, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it, int column) {
        if (column == 2)
            m_list->editItem(it, 2);
        else
            emit playRequested(m_project->markers()[size_t(indexOf(it))].at);
    });
    connect(m_list, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* it, int column) {
        if (m_rebuilding || column != 2)
            return;
        const int i = indexOf(it);
        MarkerList ms = m_project->markers();
        const QString name = it->text(2).trimmed();
        if (i < 0 || i >= int(ms.size()) || name.isEmpty() || name == ms[size_t(i)].name) {
            QTimer::singleShot(0, this, &MarkerPanel::rebuild);
            return;
        }
        ms[size_t(i)].name = name;
        m_project->applyMarkers(tr("Rename marker"), ms);
    });
    connect(m_list, &QWidget::customContextMenuRequested, this, &MarkerPanel::contextMenu);
    connect(project, &Project::changed, this, &MarkerPanel::rebuild);
    rebuild();
}

int MarkerPanel::indexOf(QTreeWidgetItem* item) const
{
    return item ? item->data(0, Qt::UserRole).toInt() : -1;
}

void MarkerPanel::rebuild()
{
    if (static_cast<MarkerTree*>(m_list)->editing())
        return;
    m_rebuilding = true;
    const int keep = indexOf(m_list->currentItem());
    const MarkerList& ms = m_project->markers();
    const QString filter = m_filter->text().trimmed();
    m_list->clear();
    const QColor mc = WaveformView::markerColor();
    QTreeWidgetItem* current = nullptr;
    for (int i = 0; i < int(ms.size()); ++i) {
        if (!filter.isEmpty() && !ms[size_t(i)].name.contains(filter, Qt::CaseInsensitive))
            continue;
        auto* it = new QTreeWidgetItem(m_list);
        it->setData(0, Qt::UserRole, i);
        it->setText(0, QString::number(i + 1));
        it->setForeground(0, mc);
        it->setText(1, shortTime(ms[size_t(i)].at, m_project->rate()));
        it->setText(2, ms[size_t(i)].name);
        it->setFlags(it->flags() | Qt::ItemIsEditable);
        if (i == m_current) {
            QFont f = it->font(0);
            f.setBold(true);
            for (int c = 0; c < 3; ++c)
                it->setFont(c, f);
            it->setText(0, QStringLiteral("▶ %1").arg(i + 1));
        }
        if (i == keep)
            current = it;
    }
    if (current)
        m_list->setCurrentItem(current);
    m_count->setText(ms.empty() ? tr("No markers yet. Press M (or Add) while playing or at the cursor.")
                                : tr("Markers: %1").arg(ms.size()));
    m_rebuilding = false;
}

void MarkerPanel::setPosition(int64_t t)
{
    m_position = t;
    const MarkerList& ms = m_project->markers();
    int cur = -1;
    for (int i = 0; i < int(ms.size()) && ms[size_t(i)].at <= t; ++i)
        cur = i;
    if (cur != m_current) {
        m_current = cur;
        rebuild();
    }
}

void MarkerPanel::renameMarker(int index)
{
    m_filter->clear();
    for (int r = 0; r < m_list->topLevelItemCount(); ++r) {
        QTreeWidgetItem* it = m_list->topLevelItem(r);
        if (indexOf(it) == index) {
            m_rebuilding = true;
            m_list->setCurrentItem(it);
            m_rebuilding = false;
            m_list->setFocus();
            m_list->editItem(it, 2);
            return;
        }
    }
}

void MarkerPanel::removeSelected()
{
    std::vector<int> drop;
    for (QTreeWidgetItem* it : m_list->selectedItems())
        drop.push_back(indexOf(it));
    if (drop.empty() && m_list->currentItem())
        drop.push_back(indexOf(m_list->currentItem()));
    if (drop.empty())
        return;
    MarkerList ms;
    const MarkerList& old = m_project->markers();
    for (int i = 0; i < int(old.size()); ++i)
        if (std::find(drop.begin(), drop.end(), i) == drop.end())
            ms.push_back(old[size_t(i)]);
    m_project->applyMarkers(drop.size() == 1 ? tr("Delete marker") : tr("Delete markers"), ms);
}

void MarkerPanel::contextMenu(const QPoint& pos)
{
    QTreeWidgetItem* it = m_list->itemAt(pos);
    QMenu menu(this);
    const MarkerList& ms = m_project->markers();
    if (it) {
        const int i = indexOf(it);
        const int64_t at = ms[size_t(i)].at;
        connect(menu.addAction(tr("Go here")), &QAction::triggered, this, [this, at]() { emit jumpRequested(at); });
        connect(menu.addAction(tr("Play from here")), &QAction::triggered, this, [this, at]() { emit playRequested(at); });
        const int64_t end = i + 1 < int(ms.size()) ? ms[size_t(i + 1)].at : m_project->length();
        if (end > at)
            connect(menu.addAction(tr("Select up to the next marker")), &QAction::triggered, this, [this, at, end]() { emit selectRequested(at, end); });
        menu.addSeparator();
        connect(menu.addAction(tr("Rename")), &QAction::triggered, this, [this, it]() { m_list->editItem(it, 2); });
        connect(menu.addAction(tr("Delete")), &QAction::triggered, this, &MarkerPanel::removeSelected);
        menu.addSeparator();
    }
    connect(menu.addAction(tr("Add a marker here (M)")), &QAction::triggered, this, &MarkerPanel::addRequested);
    QAction* all = menu.addAction(tr("Delete all markers…"));
    all->setEnabled(!ms.empty());
    connect(all, &QAction::triggered, this, [this]() {
        if (QMessageBox::question(this, tr("Markers"), tr("Delete all markers (%1)?").arg(m_project->markers().size())) == QMessageBox::Yes)
            m_project->applyMarkers(tr("Delete all markers"), {});
    });
    menu.exec(m_list->viewport()->mapToGlobal(pos));
}

// ================================================================ media explorer

MediaPanel::MediaPanel(Project* project, QWidget* parent) : QWidget(parent), m_project(project), m_player(std::make_unique<Player>())
{
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(6, 6, 6, 6);
    lay->setSpacing(5);

    auto* bar = new QHBoxLayout;
    bar->setSpacing(3);
    auto* up = smallButton(QString(), QStringLiteral("folderUp"), tr("Up one folder (Backspace)"), this);
    auto* browse = smallButton(QString(), QStringLiteral("open"), tr("Choose a folder…"), this);
    auto* reload = smallButton(QString(), QStringLiteral("refresh"), tr("Read the folder again"), this);
    m_path = new QLineEdit(this);
    m_path->setToolTip(tr("Folder shown. Type a path and press Enter to go there."));
    bar->addWidget(up);
    bar->addWidget(m_path, 1);
    bar->addWidget(browse);
    bar->addWidget(reload);
    bar->addWidget(new HelpButton(QStringLiteral("media"), this));
    lay->addLayout(bar);

    m_filter = new QLineEdit(this);
    m_filter->setPlaceholderText(tr("Find by file name"));
    m_filter->setClearButtonEnabled(true);
    lay->addWidget(m_filter);

    m_list = new FileTree(this);
    m_list->setColumnCount(3);
    m_list->setHeaderLabels({tr("Name"), tr("Length"), tr("Format")});
    m_list->setRootIsDecorated(false);
    m_list->setUniformRowHeights(true);
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_list->setDragEnabled(true);
    m_list->setDragDropMode(QAbstractItemView::DragOnly);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->setSortingEnabled(false);
    m_list->header()->setStretchLastSection(false);
    m_list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_list->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_list->setToolTip(tr("Double-click a file to import it, or drag it onto the waveform. Space listens to it. "
                          "Files used in this project are shown in bold."));
    lay->addWidget(m_list, 1);

    // Listening
    auto* pv = new QHBoxLayout;
    pv->setSpacing(5);
    m_playBtn = smallButton(QString(), QStringLiteral("play"), tr("Listen to the chosen file (Space in the list)"), this);
    m_playBtn->setFixedSize(30, 26);
    m_previewName = Theme::makeLabel(tr("Choose a file to listen to it"), "muted", this);
    m_previewName->setMinimumWidth(40);
    pv->addWidget(m_playBtn);
    pv->addWidget(m_previewName, 1);
    lay->addLayout(pv);
    m_previewPos = new QProgressBar(this);
    m_previewPos->setRange(0, 1000);
    m_previewPos->setTextVisible(false);
    m_previewPos->setFixedHeight(6);
    lay->addWidget(m_previewPos);

    auto* importBtn = new QToolButton(this);
    importBtn->setText(tr("Import the chosen files"));
    importBtn->setIcon(Icons::make(QStringLiteral("import")));
    importBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    importBtn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    importBtn->setFocusPolicy(Qt::NoFocus);
    lay->addWidget(importBtn);

    m_watcher = new QFileSystemWatcher(this);
    auto* refreshLater = new QTimer(this);
    refreshLater->setSingleShot(true);
    refreshLater->setInterval(400);
    connect(refreshLater, &QTimer::timeout, this, &MediaPanel::refresh);
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, refreshLater, qOverload<>(&QTimer::start));

    m_list->installEventFilter(new ListKeys(m_list, {Qt::Key_Space, Qt::Key_Return, Qt::Key_Enter, Qt::Key_Backspace, Qt::Key_Delete, Qt::Key_F2,
                                                     Qt::Key_Up, Qt::Key_Down, Qt::Key_Home, Qt::Key_End, Qt::Key_PageUp, Qt::Key_PageDown},
                                            [this](QKeyEvent* k) {
                                                switch (k->key()) {
                                                case Qt::Key_Space:
                                                    m_playBtn->click();
                                                    return true;
                                                case Qt::Key_Return:
                                                case Qt::Key_Enter:
                                                    activate(m_list->currentItem());
                                                    return true;
                                                case Qt::Key_Backspace:
                                                    setFolder(QFileInfo(m_folder).absolutePath());
                                                    return true;
                                                case Qt::Key_Delete:
                                                case Qt::Key_F2:
                                                    return true; // from the menu only (files are not removed by one key)
                                                default:
                                                    return false;
                                                }
                                            }));

    connect(up, &QToolButton::clicked, this, [this]() {
        QDir d(m_folder);
        if (d.cdUp())
            setFolder(d.absolutePath());
    });
    connect(browse, &QToolButton::clicked, this, [this]() {
        const QString f = QFileDialog::getExistingDirectory(this, tr("Choose a folder"), m_folder);
        if (!f.isEmpty())
            setFolder(f);
    });
    connect(reload, &QToolButton::clicked, this, &MediaPanel::refresh);
    connect(m_path, &QLineEdit::returnPressed, this, [this]() {
        const QString p = QDir::fromNativeSeparators(m_path->text().trimmed());
        if (QFileInfo(p).isDir())
            setFolder(p);
        else
            m_path->setText(QDir::toNativeSeparators(m_folder));
    });
    connect(m_filter, &QLineEdit::textChanged, this, &MediaPanel::applyFilter);
    connect(m_list, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it) { activate(it); });
    connect(m_list, &QWidget::customContextMenuRequested, this, &MediaPanel::contextMenu);
    connect(m_playBtn, &QToolButton::clicked, this, [this]() {
        if (isPreviewing() || m_previewCancel) {
            stopPreview();
            return;
        }
        const QStringList files = selectedFiles();
        if (!files.isEmpty())
            preview(files.first());
    });
    connect(importBtn, &QToolButton::clicked, this, [this]() {
        const QStringList files = selectedFiles();
        if (!files.isEmpty())
            emit importRequested(files);
    });
    connect(m_player.get(), &Player::finished, this, [this](const QString&) { stopPreview(); });
    auto* timer = new QTimer(this);
    timer->setInterval(50);
    connect(timer, &QTimer::timeout, this, &MediaPanel::tickPreview);
    timer->start();
    connect(project, &Project::changed, this, &MediaPanel::markUsed);

    QString start = QSettings().value(QStringLiteral("media/folder")).toString();
    if (start.isEmpty() || !QFileInfo(start).isDir())
        start = AppSettings::lastFolder("import");
    if (start.isEmpty() || !QFileInfo(start).isDir())
        start = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    setFolder(start);
}

MediaPanel::~MediaPanel()
{
    if (m_previewCancel)
        *m_previewCancel = true;
    m_player->stop();
}

void MediaPanel::setFolder(const QString& path)
{
    if (path.isEmpty() || !QFileInfo(path).isDir())
        return;
    if (!m_watcher->directories().isEmpty())
        m_watcher->removePaths(m_watcher->directories());
    m_folder = QDir(path).absolutePath();
    m_watcher->addPath(m_folder);
    m_path->setText(QDir::toNativeSeparators(m_folder));
    QSettings().setValue(QStringLiteral("media/folder"), m_folder);
    m_filter->clear();
    refresh();
}

void MediaPanel::refresh()
{
    const int gen = ++m_generation;
    QStringList keep;
    for (QTreeWidgetItem* it : m_list->selectedItems())
        keep << it->data(0, Qt::UserRole).toString();
    m_list->clear();
    QFileIconProvider icons;
    const QDir dir(m_folder);
    QStringList audio;
    for (const QFileInfo& fi : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Files, QDir::DirsFirst | QDir::Name | QDir::IgnoreCase)) {
        const bool isDir = fi.isDir();
        if (!isDir && !isAudioFileName(fi.fileName()))
            continue;
        auto* it = new QTreeWidgetItem(m_list);
        it->setText(0, fi.fileName());
        it->setIcon(0, isDir ? icons.icon(QFileIconProvider::Folder) : Icons::make(QStringLiteral("wave")));
        it->setData(0, Qt::UserRole, fi.absoluteFilePath());
        it->setData(0, Qt::UserRole + 1, isDir);
        it->setToolTip(0, QDir::toNativeSeparators(fi.absoluteFilePath()));
        if (isDir) {
            it->setFlags(it->flags() & ~Qt::ItemIsDragEnabled);
        } else {
            it->setText(1, QStringLiteral("…"));
            audio << fi.absoluteFilePath();
        }
        if (keep.contains(fi.absoluteFilePath()))
            it->setSelected(true);
    }
    applyFilter();
    markUsed();
    if (!audio.isEmpty())
        loadInfo(audio, gen);
}

void MediaPanel::loadInfo(const QStringList& files, int generation)
{
    QPointer<MediaPanel> self(this);
    QThreadPool::globalInstance()->start([self, files, generation]() {
        for (const QString& path : files) {
            if (!self || self->m_generation != generation)
                return;
            QString err;
            auto r = openAudio(path, &err);
            const AudioInfo info = r ? r->info() : AudioInfo{};
            const bool ok = bool(r);
            r.reset();
            QMetaObject::invokeMethod(qApp, [self, path, info, ok, err, generation]() {
                if (!self || self->m_generation != generation)
                    return;
                for (int i = 0; i < self->m_list->topLevelItemCount(); ++i) {
                    QTreeWidgetItem* it = self->m_list->topLevelItem(i);
                    if (it->data(0, Qt::UserRole).toString() != path)
                        continue;
                    if (!ok) {
                        it->setText(1, QString());
                        it->setText(2, tr("Cannot read"));
                        it->setToolTip(2, err);
                        it->setForeground(2, Theme::colors().missing);
                        break;
                    }
                    it->setText(1, timeText(info.frames, info.sampleRate, false));
                    // Short, so the names have room; the full format is in the tooltip.
                    const QString khz = QString::number(info.sampleRate / 1000.0);
                    QString fmt = info.type == FileType::Mp3 ? QStringLiteral("MP3 %1k").arg(khz)
                                                             : QStringLiteral("%1k/%2").arg(khz).arg(info.bits);
                    fmt += QStringLiteral(" %1CH").arg(info.channels);
                    const QString full = info.type == FileType::Mp3
                                             ? QStringLiteral("MP3 · %1 kHz · %2 kbps · %3CH").arg(khz).arg(info.mp3Kbps).arg(info.channels)
                                             : QStringLiteral("%1 · %2 kHz · %3-bit%4 · %5CH")
                                                   .arg(fileTypeName(info.type), khz)
                                                   .arg(info.bits)
                                                   .arg(info.floatSamples ? QStringLiteral(" float") : QString())
                                                   .arg(info.channels);
                    for (int c = 0; c < 3; ++c)
                        it->setToolTip(c, QDir::toNativeSeparators(path) + QLatin1Char('\n') + full);
                    it->setText(2, fmt);
                    it->setData(1, Qt::UserRole, qint64(info.frames));
                    it->setData(1, Qt::UserRole + 1, info.sampleRate);
                    break;
                }
            }, Qt::QueuedConnection);
        }
    });
}

void MediaPanel::applyFilter()
{
    const QString f = m_filter->text().trimmed();
    for (int i = 0; i < m_list->topLevelItemCount(); ++i) {
        QTreeWidgetItem* it = m_list->topLevelItem(i);
        it->setHidden(!f.isEmpty() && !it->text(0).contains(f, Qt::CaseInsensitive));
    }
}

void MediaPanel::markUsed()
{
    QSet<QString> used;
    for (const auto& [id, s] : m_project->sources())
        used.insert(QFileInfo(s->path).absoluteFilePath().toLower());
    for (int i = 0; i < m_list->topLevelItemCount(); ++i) {
        QTreeWidgetItem* it = m_list->topLevelItem(i);
        if (it->data(0, Qt::UserRole + 1).toBool())
            continue;
        const bool u = used.contains(it->data(0, Qt::UserRole).toString().toLower());
        QFont f = it->font(0);
        f.setBold(u);
        it->setFont(0, f);
        it->setData(0, Qt::UserRole + 2, u);
    }
}

QStringList MediaPanel::selectedFiles() const
{
    QStringList out;
    for (int i = 0; i < m_list->topLevelItemCount(); ++i) {
        QTreeWidgetItem* it = m_list->topLevelItem(i);
        if (it->isSelected() && !it->isHidden() && !it->data(0, Qt::UserRole + 1).toBool())
            out << it->data(0, Qt::UserRole).toString();
    }
    if (out.isEmpty() && m_list->currentItem() && !m_list->currentItem()->data(0, Qt::UserRole + 1).toBool())
        out << m_list->currentItem()->data(0, Qt::UserRole).toString();
    return out;
}

void MediaPanel::activate(QTreeWidgetItem* item)
{
    if (!item)
        return;
    const QString path = item->data(0, Qt::UserRole).toString();
    if (item->data(0, Qt::UserRole + 1).toBool())
        setFolder(path);
    else
        emit importRequested(selectedFiles().contains(path) ? selectedFiles() : QStringList{path});
}

void MediaPanel::contextMenu(const QPoint& pos)
{
    QTreeWidgetItem* it = m_list->itemAt(pos);
    QMenu menu(this);
    if (it) {
        const QString path = it->data(0, Qt::UserRole).toString();
        const bool isDir = it->data(0, Qt::UserRole + 1).toBool();
        const bool used = it->data(0, Qt::UserRole + 2).toBool();
        if (isDir) {
            connect(menu.addAction(tr("Open")), &QAction::triggered, this, [this, path]() { setFolder(path); });
        } else {
            connect(menu.addAction(Icons::make(QStringLiteral("play")), tr("Listen")), &QAction::triggered, this, [this, path]() { preview(path); });
            connect(menu.addAction(Icons::make(QStringLiteral("import")), tr("Import")), &QAction::triggered, this,
                    [this]() { emit importRequested(selectedFiles()); });
        }
        connect(menu.addAction(tr("Show in Explorer")), &QAction::triggered, this, [path]() { revealInExplorer(path); });
        menu.addSeparator();
        QAction* ren = menu.addAction(tr("Rename…"));
        QAction* del = menu.addAction(tr("Move to the Recycle Bin…"));
        if (used) {
            ren->setEnabled(false);
            del->setEnabled(false);
            ren->setToolTip(tr("This file is used in the project."));
        }
        connect(ren, &QAction::triggered, this, [this, path]() {
            const QFileInfo fi(path);
            bool ok = false;
            const QString name = QInputDialog::getText(this, tr("Rename"), tr("New name:"), QLineEdit::Normal, fi.fileName(), &ok).trimmed();
            if (!ok || name.isEmpty() || name == fi.fileName())
                return;
            if (name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\')) || QFileInfo::exists(fi.dir().filePath(name))) {
                QMessageBox::warning(this, tr("Rename"), tr("This name cannot be used, or a file with this name is already there."));
                return;
            }
            if (path == m_previewPath)
                stopPreview();
            if (!QFile::rename(path, fi.dir().filePath(name)))
                QMessageBox::warning(this, tr("Rename"), tr("The name could not be changed."));
            refresh();
        });
        connect(del, &QAction::triggered, this, [this, path, isDir]() {
            const QString name = QFileInfo(path).fileName();
            if (QMessageBox::question(this, tr("Move to the Recycle Bin"),
                                      isDir ? tr("Move the folder “%1” and everything in it to the Recycle Bin?").arg(name)
                                            : tr("Move “%1” to the Recycle Bin?").arg(name)) != QMessageBox::Yes)
                return;
            if (path == m_previewPath)
                stopPreview();
            if (!QFile::moveToTrash(path))
                QMessageBox::warning(this, tr("Move to the Recycle Bin"), tr("“%1” could not be moved to the Recycle Bin.").arg(name));
            refresh();
        });
        menu.addSeparator();
    }
    connect(menu.addAction(tr("New folder…")), &QAction::triggered, this, [this]() {
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("New folder"), tr("Name:"), QLineEdit::Normal, tr("New folder"), &ok).trimmed();
        if (ok && !name.isEmpty() && !QDir(m_folder).mkdir(name))
            QMessageBox::warning(this, tr("New folder"), tr("The folder could not be made."));
        refresh();
    });
    connect(menu.addAction(tr("Open the folder in Explorer")), &QAction::triggered, this,
            [this]() { QDesktopServices::openUrl(QUrl::fromLocalFile(m_folder)); });
    connect(menu.addAction(tr("Read the folder again")), &QAction::triggered, this, &MediaPanel::refresh);
    menu.exec(m_list->viewport()->mapToGlobal(pos));
}

bool MediaPanel::isPreviewing() const { return m_player->isPlaying(); }

void MediaPanel::stopPreview()
{
    if (m_previewCancel) {
        *m_previewCancel = true;
        m_previewCancel.reset();
        Busy::clear(QStringLiteral("preview"));
    }
    ++m_previewGen;
    m_player->stop();
    m_playBtn->setIcon(Icons::make(QStringLiteral("play")));
    m_previewPos->setValue(0);
    if (!m_previewPath.isEmpty())
        m_previewName->setText(QFileInfo(m_previewPath).fileName());
}

void MediaPanel::preview(const QString& path)
{
    stopPreview();
    emit previewStarted();
    m_previewPath = path;
    Busy::set(QStringLiteral("preview"), tr("Reading %1…").arg(QFileInfo(path).fileName()));
    m_previewName->setText(tr("Reading %1…").arg(QFileInfo(path).fileName()));
    m_playBtn->setIcon(Icons::make(QStringLiteral("stop")));
    const int gen = m_previewGen;
    const int rate = m_project->rate();
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    m_previewCancel = cancel;
    QPointer<MediaPanel> self(this);
    const QString cacheDir = AppSettings::cacheDir();
    QThreadPool::globalInstance()->start([self, path, rate, cancel, gen, cacheDir]() {
        LoadProgress lp;
        lp.cancel = cancel.get();
        QString err;
        std::shared_ptr<Source> src = loadSource(path, rate, cacheDir, lp, &err);
        QMetaObject::invokeMethod(qApp, [self, src, err, gen, rate, path]() {
            if (!self || self->m_previewGen != gen)
                return;
            self->m_previewCancel.reset();
            Busy::clear(QStringLiteral("preview"));
            if (!src) {
                self->m_playBtn->setIcon(Icons::make(QStringLiteral("play")));
                self->m_previewName->setText(tr("Cannot read: %1").arg(err));
                return;
            }
            src->id = 1;
            SourceMap map;
            map[1] = src;
            self->m_player->setPlan(std::make_shared<RenderPlan>(ClipList{Clip{1, 0, src->frames}}, map, FadeShape::EqualPower));
            self->m_player->setParams(std::make_shared<ChainParams>());
            self->m_player->setDevice(AppSettings::outputDevice());
            self->m_previewFrames = src->frames;
            QString perr;
            if (!self->m_player->play(rate, 0, -1, -1, -1, &perr)) {
                self->m_playBtn->setIcon(Icons::make(QStringLiteral("play")));
                self->m_previewName->setText(perr);
                return;
            }
            self->m_previewName->setText(QFileInfo(path).fileName());
        }, Qt::QueuedConnection);
    });
}

void MediaPanel::tickPreview()
{
    if (!m_player->isPlaying() || m_previewFrames <= 0)
        return;
    m_previewPos->setValue(int(std::clamp<int64_t>(m_player->position() * 1000 / m_previewFrames, 0, 1000)));
    m_previewName->setText(QStringLiteral("%1   %2 / %3")
                               .arg(QFileInfo(m_previewPath).fileName(), timeText(m_player->position(), m_project->rate(), false),
                                    timeText(m_previewFrames, m_project->rate(), false)));
}

// ================================================================ the panel

SidePanel::SidePanel(Project* project, QWidget* parent) : QWidget(parent)
{
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    m_tabs = new QTabWidget(this);
    m_markers = new MarkerPanel(project, m_tabs);
    m_media = new MediaPanel(project, m_tabs);
    m_tabs->addTab(m_markers, tr("Markers"));
    m_tabs->addTab(m_media, tr("Media"));
    m_blocks = new BlockPanel(project, m_tabs);
    m_tabs->addTab(m_blocks, tr("Blocks"));
    m_tabs->setCurrentIndex(QSettings().value(QStringLiteral("side/tab"), 0).toInt());
    connect(m_tabs, &QTabWidget::currentChanged, this, [](int i) { QSettings().setValue(QStringLiteral("side/tab"), i); });
    lay->addWidget(m_tabs);
    const auto foldButton = [this](const char* name, const QString& tip, bool folded) {
        auto* b = new QToolButton(this);
        b->setObjectName(QLatin1String(name));
        b->setIcon(Icons::make(QLatin1String(name)));
        b->setIconSize(QSize(20, 20));
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::NoFocus);
        connect(Theme::Notifier::instance(), &Theme::Notifier::changed, b, [b, name]() { b->setIcon(Icons::make(QLatin1String(name))); });
        connect(b, &QToolButton::clicked, this, [this, folded]() { emit foldRequested(folded); });
        return b;
    };
    m_fold = foldButton("panelFold", tr("Fold the panel away (Ctrl+Shift+B)"), true);
    m_tabs->setCornerWidget(m_fold, Qt::TopRightCorner);
    m_unfold = foldButton("panelOpen", tr("Show the panel (Ctrl+Shift+B)"), false);
    lay->addWidget(m_unfold, 0, Qt::AlignTop | Qt::AlignHCenter);
    setFolded(false);
}

void SidePanel::setFolded(bool folded)
{
    m_folded = folded;
    m_tabs->setVisible(!folded);
    m_unfold->setVisible(folded);
    setFixedWidth(folded ? 38 : 310);
}

void SidePanel::showMarkers() { m_tabs->setCurrentWidget(m_markers); }
void SidePanel::showMedia() { m_tabs->setCurrentWidget(m_media); }
void SidePanel::showBlocks() { m_tabs->setCurrentWidget(m_blocks); }

} // namespace tc
