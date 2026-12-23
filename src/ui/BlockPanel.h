// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The list of blocks and groups on the left, and the ends and level of the chosen ones.

#include "../core/Project.h"

#include <QWidget>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace tc {

class BlockPanel : public QWidget {
    Q_OBJECT
public:
    explicit BlockPanel(Project* project, QWidget* parent = nullptr);
    void setChosen(const std::vector<int>& ids);
    void setGap(int left, int right, int64_t length); // a gap is selected: the blocks at its sides; length 0: none
    void setPosition(int64_t t); // its block is shown as the current one
    void renameBlock(int id);    // starts editing the name in the list
    static QColor color(int index);
    static QIcon swatch(int index);

signals:
    void chosen(const std::vector<int>& ids);
    void playRequested(int id);
    void splitRequested();
    void joinRequested();
    void groupRequested();
    void ungroupRequested();
    void moveRequested(int direction);
    void shiftRequested(int64_t delta); // the chosen blocks, in time
    void exportRequested();
    void menuRequested(const QPoint& globalPos);

private:
    void rebuild();
    void showEdges();
    void setEdge(bool start);
    std::vector<int> idsOf(QTreeWidgetItem* item) const;

    Project* m_project;
    QTreeWidget* m_list;
    QLabel *m_count, *m_title;
    QToolButton *m_join, *m_group, *m_ungroup, *m_up, *m_down, *m_export;
    QWidget* m_edges;
    QComboBox* m_mode[2];
    QDoubleSpinBox* m_length[2];
    QLabel* m_shapeName[2];
    QComboBox* m_shape[2];
    QDoubleSpinBox* m_place;
    int64_t m_placeIs = 0;
    QLabel *m_edgeName[2], *m_placeName, *m_gainName;
    int m_gapLeft = 0, m_gapRight = 0;
    int64_t m_gapLength = 0;
    bool gapShown() const { return m_chosen.empty() && m_gapLength > 0; }
    QDoubleSpinBox* m_gain;
    std::vector<int> m_chosen;
    int m_current = 0;
    int m_key = 700000; // undo step of one control on one choice of blocks
    bool m_busy = false;
};

} // namespace tc
