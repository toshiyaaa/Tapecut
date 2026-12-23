// SPDX-License-Identifier: GPL-3.0-only
#include "BlockPanel.h"

#include "../app/AppSettings.h"
#include "../app/Icons.h"
#include "../app/Theme.h"
#include "Hardware.h"
#include "TimeBox.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <map>

namespace tc {

namespace {
class BlockTree : public QTreeWidget {
public:
    using QTreeWidget::QTreeWidget;
    bool editing() const { return state() == EditingState; }

protected:
    bool event(QEvent* e) override
    {
        if (e->type() == QEvent::ShortcutOverride) { // the list's own keys, before the window's shortcuts
            const auto* k = static_cast<QKeyEvent*>(e);
            const bool plain = (k->modifiers() & ~(Qt::KeypadModifier | Qt::ShiftModifier)) == Qt::NoModifier;
            if (plain && (k->key() == Qt::Key_Up || k->key() == Qt::Key_Down || k->key() == Qt::Key_F2)) {
                e->accept();
                return true;
            }
        }
        return QTreeWidget::event(e);
    }
};

bool has(const std::vector<int>& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); }
} // namespace

QColor BlockPanel::color(int index)
{
    static const QColor colors[kBlockColors] = {QColor(0x4F, 0x8E, 0xF0), QColor(0xB0, 0x7B, 0xEE), QColor(0x5C, 0xB8, 0x5C), QColor(0xE8, 0x6F, 0xA6),
                                                QColor(0xB9, 0x8A, 0x55), QColor(0x3F, 0xB4, 0xDC), QColor(0x9F, 0xAE, 0x3E), QColor(0x8A, 0x94, 0xA6)};
    return colors[std::clamp(index, 0, kBlockColors - 1)];
}

QIcon BlockPanel::swatch(int index)
{
    QPixmap px(36, 36);
    px.fill(Qt::transparent);
    QPainter p(&px);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(color(index));
    p.drawRoundedRect(QRectF(5, 5, 26, 26), 6, 6);
    return QIcon(px);
}

BlockPanel::BlockPanel(Project* project, QWidget* parent) : QWidget(parent), m_project(project)
{
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(6, 6, 6, 6);
    lay->setSpacing(5);
    const auto button = [this](QHBoxLayout* row, const QString& text, const QString& tip, void (BlockPanel::*signal)()) {
        auto* b = new QToolButton(this);
        b->setText(text);
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::NoFocus);
        b->setProperty("kind", QStringLiteral("tight"));
        connect(b, &QToolButton::clicked, this, signal);
        row->addWidget(b);
        return b;
    };
    auto* row = new QHBoxLayout;
    row->setSpacing(3);
    button(row, tr("Split"), tr("Split the block at the cursor (Ctrl+K)"), &BlockPanel::splitRequested);
    m_join = button(row, tr("Join"), tr("Make one block of the chosen ones that lie side by side (Ctrl+J)"), &BlockPanel::joinRequested);
    m_group = button(row, tr("Group"), tr("Put the chosen blocks into one group; groups chosen together are joined (Ctrl+G)"), &BlockPanel::groupRequested);
    m_ungroup = button(row, tr("Ungroup"), tr("Take the chosen blocks out of their group (Ctrl+Shift+G)"), &BlockPanel::ungroupRequested);
    row->addStretch();
    row->addWidget(new HelpButton(QStringLiteral("blocks"), this));
    lay->addLayout(row);

    m_list = new BlockTree(this);
    m_list->setColumnCount(3);
    m_list->setHeaderLabels({tr("Name"), tr("Start"), tr("Length")});
    m_list->setUniformRowHeights(true);
    m_list->setIndentation(16);
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_list->setEditTriggers(QAbstractItemView::EditKeyPressed);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);
    m_list->header()->setStretchLastSection(false);
    m_list->header()->setMinimumSectionSize(20);
    m_list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_list->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_list->setToolTip(tr("Click a block to select it (Ctrl or Shift: several). Double-click the name to change it; double-click a time to play it."));
    lay->addWidget(m_list, 1);

    auto* row2 = new QHBoxLayout;
    row2->setSpacing(3);
    m_up = button(row2, tr("↑ Earlier"), tr("Move the chosen blocks one place earlier"), &BlockPanel::exportRequested);
    m_down = button(row2, tr("↓ Later"), tr("Move the chosen blocks one place later"), &BlockPanel::exportRequested);
    for (QToolButton* b : {m_up, m_down}) {
        b->disconnect(this);
        connect(b, &QToolButton::clicked, this, [this, b]() { emit moveRequested(b == m_up ? -1 : 1); });
    }
    m_export = button(row2, tr("Export each"), tr("Export every group (or block) as a file of its own (Ctrl+Alt+E)"), &BlockPanel::exportRequested);
    row2->addStretch();
    lay->addLayout(row2);

    m_edges = new QWidget(this);
    auto* g = new QGridLayout(m_edges);
    g->setContentsMargins(0, 4, 0, 0);
    g->setHorizontalSpacing(6);
    g->setVerticalSpacing(5);
    m_title = new QLabel(m_edges);
    QFont bold = m_title->font();
    bold.setBold(true);
    m_title->setFont(bold);
    g->addWidget(m_title, 0, 0, 1, 3);
    for (int e = 0; e < 2; ++e) {
        const int line = 2 + e * 2;
        m_edgeName[e] = new QLabel(m_edges);
        g->addWidget(m_edgeName[e], line, 0);
        m_mode[e] = new QComboBox(m_edges);
        m_mode[e]->addItems({tr("As it is"), e == 0 ? tr("Fade in") : tr("Fade out"), tr("Crossfade")});
        m_mode[e]->setToolTip(tr("Crossfade: laid over the block next to it. Where a recording ends at the join, the blocks overlap and what follows moves up, as far as the next gap."));
        g->addWidget(m_mode[e], line, 1);
        m_length[e] = new QDoubleSpinBox(m_edges);
        m_length[e]->setRange(0.01, 60.0);
        m_length[e]->setDecimals(2);
        m_length[e]->setSingleStep(0.1);
        m_length[e]->setSuffix(tr(" s"));
        m_length[e]->setKeyboardTracking(false);
        g->addWidget(m_length[e], line, 2);
        m_shapeName[e] = new QLabel(tr("Curve"), m_edges);
        m_shapeName[e]->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        g->addWidget(m_shapeName[e], line + 1, 0);
        m_shape[e] = new QComboBox(m_edges);
        m_shape[e]->addItem(tr("As in the settings"));
        for (int s = 0; s < kFadeShapeCount; ++s)
            m_shape[e]->addItem(fadeShapeName(FadeShape(s)));
        m_shape[e]->setToolTip(tr("How the sound rises and falls in the fade or crossfade"));
        g->addWidget(m_shape[e], line + 1, 1, 1, 2);
        connect(m_shape[e], &QComboBox::activated, this, [this, e]() { ++m_key; setEdge(e == 0); });
        connect(m_mode[e], &QComboBox::activated, this, [this, e]() {
            ++m_key;
            m_shape[e]->setCurrentIndex(0);
            setEdge(e == 0);
        });
        connect(m_length[e], &QDoubleSpinBox::valueChanged, this, [this, e]() { setEdge(e == 0); });
    }
    m_placeName = new QLabel(tr("Starts at"), m_edges);
    g->addWidget(m_placeName, 1, 0);
    m_place = new TimeBox(m_edges);
    m_place->setRange(0, 24 * 3600);
    m_place->setDecimals(3);
    m_place->setSingleStep(0.1);
    m_place->setKeyboardTracking(false);
    m_place->setToolTip(tr("Where the block begins. Type a time to move it there; the other blocks stay, and where it comes to lie over one of them a crossfade is made."));
    g->addWidget(m_place, 1, 1, 1, 2);
    connect(m_place, &QDoubleSpinBox::valueChanged, this, [this](double s) {
        const int64_t delta = int64_t(std::llround(s * m_project->rate())) - m_placeIs;
        if (!m_busy && std::llabs(delta) * 2000 >= m_project->rate()) // half a millisecond: what the box shows
            emit shiftRequested(delta);
    });
    m_gainName = new QLabel(tr("Level"), m_edges);
    g->addWidget(m_gainName, 6, 0);
    m_gain = new QDoubleSpinBox(m_edges);
    m_gain->setRange(-48, 24);
    m_gain->setDecimals(1);
    m_gain->setSingleStep(0.5);
    m_gain->setSuffix(QStringLiteral(" dB"));
    m_gain->setKeyboardTracking(false);
    g->addWidget(m_gain, 6, 1, 1, 2);
    g->setColumnStretch(1, 1);
    lay->addWidget(m_edges);
    connect(m_gain, &QDoubleSpinBox::valueChanged, this, [this](double db) {
        if (m_busy)
            return;
        ClipList c = m_project->clips();
        for (int id : m_chosen)
            setBlockGain(c, id, db);
        m_project->applyBlocks(tr("Block level"), c, m_project->blocks(), m_key * 4 + 2);
    });

    m_count = Theme::makeLabel(QString(), "muted", this);
    m_count->setWordWrap(true);
    lay->addWidget(m_count);

    connect(m_list, &QTreeWidget::itemSelectionChanged, this, [this]() {
        if (m_busy)
            return;
        std::vector<int> ids;
        for (const BlockSpan& s : blockSpans(m_project->clips())) // in the order of the program
            for (QTreeWidgetItem* it : m_list->selectedItems())
                if (has(idsOf(it), s.id)) {
                    ids.push_back(s.id);
                    break;
                }
        // A group stands for its blocks: they are shown as chosen, once the list has finished with the click
        for (QTreeWidgetItem* it : m_list->selectedItems())
            if (it->childCount() > 0) {
                QTimer::singleShot(0, this, &BlockPanel::rebuild);
                break;
            }
        m_chosen = ids;
        ++m_key;
        showEdges();
        emit chosen(ids);
    });
    connect(m_list, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it, int column) {
        if (column == 0)
            m_list->editItem(it, 0);
        else if (const auto ids = idsOf(it); !ids.empty())
            emit playRequested(ids.front());
    });
    connect(m_list, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* it, int column) {
        if (m_busy || column != 0)
            return;
        const int id = it->data(0, Qt::UserRole).toInt();
        const QString name = it->text(0).trimmed();
        BlockData d = m_project->blocks();
        QString* old = id < 0 ? (d.group(-id) ? &d.group(-id)->name : nullptr) : (d.find(id) ? &d.find(id)->name : nullptr);
        if (!old || name.isEmpty() || name == *old) {
            QTimer::singleShot(0, this, &BlockPanel::rebuild);
            return;
        }
        *old = name;
        // Not from inside the list's own signal: it is filled again
        QTimer::singleShot(0, this, [this, d, id]() { m_project->applyBlocks(id < 0 ? tr("Rename group") : tr("Rename block"), m_project->clips(), d); });
    });
    connect(m_list, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) { emit menuRequested(m_list->viewport()->mapToGlobal(pos)); });
    connect(project, &Project::changed, this, &BlockPanel::rebuild);
    rebuild();
}

std::vector<int> BlockPanel::idsOf(QTreeWidgetItem* item) const
{
    std::vector<int> ids;
    if (!item)
        return ids;
    if (const int id = item->data(0, Qt::UserRole).toInt(); id > 0)
        ids.push_back(id);
    for (int i = 0; i < item->childCount(); ++i)
        ids.push_back(item->child(i)->data(0, Qt::UserRole).toInt());
    return ids;
}

void BlockPanel::rebuild()
{
    if (static_cast<BlockTree*>(m_list)->editing())
        return;
    m_busy = true;
    const auto spans = blockSpans(m_project->clips());
    const BlockData& d = m_project->blocks();
    std::erase_if(m_chosen, [&](int id) { return !spanOf(spans, id); });
    m_list->clear();
    const int rate = m_project->rate();
    std::map<int, QTreeWidgetItem*> groups;
    std::map<int, int64_t> lengths;
    for (const BlockSpan& s : spans) {
        const Block* b = d.find(s.id);
        if (!b)
            continue;
        const BlockGroup* g = d.group(b->group);
        QTreeWidgetItem* top = nullptr;
        if (g) {
            QTreeWidgetItem*& slot = groups[g->id];
            if (!slot) {
                slot = new QTreeWidgetItem(m_list, {g->name, timeText(s.from, rate, false)});
                slot->setData(0, Qt::UserRole, -g->id);
                slot->setIcon(0, swatch(g->color));
                slot->setFlags(slot->flags() | Qt::ItemIsEditable);
                slot->setToolTip(0, g->name);
                QFont f = slot->font(0);
                f.setBold(true);
                slot->setFont(0, f);
                slot->setExpanded(true);
            }
            top = slot;
            lengths[g->id] += s.to - s.from;
            top->setText(2, timeText(lengths[g->id], rate, false));
        }
        const QStringList texts{b->name, timeText(s.from, rate, false), timeText(s.to - s.from, rate, false)};
        auto* it = top ? new QTreeWidgetItem(top, texts) : new QTreeWidgetItem(m_list, texts);
        it->setData(0, Qt::UserRole, s.id);
        it->setIcon(0, swatch(b->color));
        it->setFlags(it->flags() | Qt::ItemIsEditable);
        it->setToolTip(0, b->name);
        if (s.id == m_current) {
            QFont f = it->font(0);
            f.setBold(true);
            for (int c = 0; c < 3; ++c)
                it->setFont(c, f);
        }
        it->setSelected(has(m_chosen, s.id));
    }
    m_count->setText(spans.empty() ? tr("Imported files appear here as blocks.") : tr("Blocks: %1 · Groups: %2").arg(spans.size()).arg(groups.size()));
    m_export->setEnabled(!spans.empty());
    m_busy = false;
    showEdges();
}

void BlockPanel::setChosen(const std::vector<int>& ids)
{
    if (ids == m_chosen)
        return;
    m_chosen = ids;
    ++m_key;
    rebuild();
    for (QTreeWidgetItem* it : m_list->selectedItems()) {
        m_list->scrollToItem(it);
        break;
    }
}

void BlockPanel::setGap(int left, int right, int64_t length)
{
    if (left == m_gapLeft && right == m_gapRight && length == m_gapLength)
        return;
    m_gapLeft = left;
    m_gapRight = right;
    m_gapLength = length;
    ++m_key;
    showEdges();
}

void BlockPanel::setPosition(int64_t t)
{
    const int id = blockAt(m_project->clips(), t);
    if (id == m_current)
        return;
    m_current = id;
    rebuild();
}

void BlockPanel::renameBlock(int id)
{
    for (QTreeWidgetItemIterator i(m_list); *i; ++i)
        if ((*i)->data(0, Qt::UserRole).toInt() == id) {
            m_list->setFocus();
            m_list->scrollToItem(*i);
            m_list->editItem(*i, 0);
            return;
        }
}

void BlockPanel::showEdges()
{
    const auto spans = blockSpans(m_project->clips());
    const BlockData& d = m_project->blocks();
    const bool gap = gapShown() && (spanOf(spans, m_gapLeft) || spanOf(spans, m_gapRight));
    m_edges->setVisible(!m_chosen.empty() || gap);
    for (QWidget* w : std::initializer_list<QWidget*>{m_placeName, m_place, m_gainName, m_gain})
        w->setVisible(!gap);
    // Beside a gap: the end of the block at the left, and the beginning of the one at the right
    m_edgeName[0]->setText(gap ? tr("Left block") : tr("Beginning"));
    m_edgeName[1]->setText(gap ? tr("Right block") : tr("End"));
    m_mode[0]->setItemText(1, gap ? tr("Fade out") : tr("Fade in"));
    m_mode[1]->setItemText(1, gap ? tr("Fade in") : tr("Fade out"));
    int grouped = 0;
    for (int id : m_chosen)
        if (const Block* b = d.find(id); b && b->group)
            ++grouped;
    bool sideBySide = false;
    for (size_t i = 1; i < spans.size(); ++i)
        sideBySide = sideBySide || (spans[i - 1].last == spans[i].first && has(m_chosen, spans[i - 1].id) && has(m_chosen, spans[i].id));
    m_join->setEnabled(sideBySide);
    m_group->setEnabled(!m_chosen.empty());
    m_ungroup->setEnabled(grouped > 0);
    m_up->setEnabled(!m_chosen.empty() && !has(m_chosen, spans.front().id));
    m_down->setEnabled(!m_chosen.empty() && !has(m_chosen, spans.back().id));
    const auto show = [this](int e, const Edge& edge) {
        m_mode[e]->setCurrentIndex(int(edge.mode));
        m_length[e]->setEnabled(edge.mode != EdgeMode::Plain && m_mode[e]->isEnabled());
        m_shape[e]->setVisible(edge.mode != EdgeMode::Plain);
        m_shapeName[e]->setVisible(edge.mode != EdgeMode::Plain);
        m_shape[e]->setCurrentIndex(edge.shape + 1);
        if (edge.mode != EdgeMode::Plain)
            m_length[e]->setValue(double(edge.frames) / m_project->rate());
        else if (!m_length[e]->hasFocus())
            m_length[e]->setValue(1.0);
    };
    if (gap) {
        m_busy = true;
        m_title->setText(tr("Gap %1").arg(timeText(m_gapLength, m_project->rate())));
        for (int e = 0; e < 2; ++e) {
            const int id = e == 0 ? m_gapLeft : m_gapRight;
            m_mode[e]->setEnabled(id != 0);
            static_cast<QStandardItemModel*>(m_mode[e]->model())->item(2)->setEnabled(false);
            show(e, id ? blockEdge(m_project->clips(), id, e == 1) : Edge{});
        }
        m_busy = false;
        return;
    }
    if (m_chosen.empty())
        return;
    m_busy = true;
    const Block* first = d.find(m_chosen.front());
    m_title->setText(m_chosen.size() == 1 && first ? m_title->fontMetrics().elidedText(first->name, Qt::ElideMiddle, 280) : tr("%1 blocks: set for each").arg(m_chosen.size()));
    for (const BlockSpan& s : fullSpans(m_project->clips(), m_chosen))
        if (s.id == m_chosen.front())
            m_placeIs = s.from;
    m_place->setValue(double(m_placeIs) / m_project->rate());
    for (int e = 0; e < 2; ++e) {
        const Edge edge = blockEdge(m_project->clips(), m_chosen.front(), e == 0);
        bool alone = m_chosen.size() == 1; // nothing beside it
        for (size_t i = 1; i < spans.size() && alone; ++i)
            alone = spans[i - 1].last != spans[i].first || spans[e == 0 ? i : i - 1].id != m_chosen.front();
        static_cast<QStandardItemModel*>(m_mode[e]->model())->item(2)->setEnabled(!alone && spans.size() > 1);
        m_mode[e]->setEnabled(true);
        show(e, edge);
    }
    m_gain->setValue(blockGain(m_project->clips(), m_chosen.front()));
    m_busy = false;
}

void BlockPanel::setEdge(bool start)
{
    const int e = start ? 0 : 1;
    if (!m_busy && gapShown()) { // the left block's end, the right block's beginning
        if (const int id = start ? m_gapLeft : m_gapRight) {
            ClipList c = m_project->clips();
            setBlockEdge(c, id, !start, {EdgeMode(m_mode[e]->currentIndex()), int64_t(m_length[e]->value() * m_project->rate()), m_shape[e]->currentIndex() - 1},
                         AppSettings::fadeShape(), m_project->sources());
            mergeAdjacent(c);
            m_project->applyBlocks(start ? tr("End of the block") : tr("Beginning of the block"), c, m_project->blocks(), m_key * 4 + e);
        }
        return;
    }
    if (m_busy || m_chosen.empty())
        return;
    const Edge edge{EdgeMode(m_mode[e]->currentIndex()), int64_t(m_length[e]->value() * m_project->rate()), m_shape[e]->currentIndex() - 1};
    ClipList c = m_project->clips();
    for (int id : m_chosen)
        setBlockEdge(c, id, start, edge, AppSettings::fadeShape(), m_project->sources());
    mergeAdjacent(c);
    const std::vector<int> ids = m_chosen;
    m_project->applyBlocks(edge.mode == EdgeMode::Crossfade ? tr("Crossfade") : start ? tr("Beginning of the block") : tr("End of the block"), c, m_project->blocks(), m_key * 4 + e);
    emit chosen(ids); // it may have moved
}

} // namespace tc
