// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The panel on the left of the window: the list of markers (to jump to them, name and
// delete them) and the media explorer (audio files in a folder: details, listening, import).

#include "../core/Project.h"

#include <QWidget>

#include <memory>

class QLabel;
class QLineEdit;
class QProgressBar;
class QTabWidget;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class QFileSystemWatcher;

namespace tc {

class BlockPanel;
class Player;

class MarkerPanel : public QWidget {
    Q_OBJECT
public:
    explicit MarkerPanel(Project* project, QWidget* parent = nullptr);
    // The position heard or the cursor: the marker at or before it is shown as the current one.
    void setPosition(int64_t t);
    void renameMarker(int index); // starts editing its name in the list

signals:
    void jumpRequested(int64_t t);
    void playRequested(int64_t t);
    void selectRequested(int64_t a, int64_t b);
    void addRequested();

private:
    void rebuild();
    int indexOf(QTreeWidgetItem* item) const;
    void removeSelected();
    void contextMenu(const QPoint& pos);

    Project* m_project;
    QTreeWidget* m_list;
    QLineEdit* m_filter;
    QLabel* m_count;
    int64_t m_position = 0;
    int m_current = -1;
    bool m_rebuilding = false;
};

class MediaPanel : public QWidget {
    Q_OBJECT
public:
    MediaPanel(Project* project, QWidget* parent = nullptr);
    ~MediaPanel() override;
    void setFolder(const QString& path);
    QString folder() const { return m_folder; }
    void stopPreview();
    bool isPreviewing() const;

signals:
    void importRequested(const QStringList& paths);
    void previewStarted(); // the main playback stops

private:
    void refresh();
    void applyFilter();
    void loadInfo(const QStringList& files, int generation);
    QStringList selectedFiles() const;
    void activate(QTreeWidgetItem* item);
    void contextMenu(const QPoint& pos);
    void preview(const QString& path);
    void tickPreview();
    void markUsed();

    Project* m_project;
    QString m_folder;
    QLineEdit* m_path;
    QLineEdit* m_filter;
    QTreeWidget* m_list;
    QToolButton* m_playBtn;
    QLabel* m_previewName;
    QProgressBar* m_previewPos;
    QFileSystemWatcher* m_watcher;
    std::unique_ptr<Player> m_player;
    QString m_previewPath;
    int64_t m_previewFrames = 0;
    int m_generation = 0;
    int m_previewGen = 0;
    std::shared_ptr<std::atomic<bool>> m_previewCancel;
};

class SidePanel : public QWidget {
    Q_OBJECT
public:
    SidePanel(Project* project, QWidget* parent = nullptr);
    MarkerPanel* markers() const { return m_markers; }
    MediaPanel* media() const { return m_media; }
    BlockPanel* blocks() const { return m_blocks; }
    void showMarkers();
    void showMedia();
    void showBlocks();
    // Folded: only a narrow strip with the open button stays.
    void setFolded(bool folded);
    bool isFolded() const { return m_folded; }

signals:
    void foldRequested(bool folded); // its fold or open button was pressed

private:
    bool m_folded = false;
    QToolButton* m_fold;
    QToolButton* m_unfold;
    QTabWidget* m_tabs;
    MarkerPanel* m_markers;
    MediaPanel* m_media;
    BlockPanel* m_blocks;
};

} // namespace tc
