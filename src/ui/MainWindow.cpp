// SPDX-License-Identifier: GPL-3.0-only
#include "MainWindow.h"
#include "../core/Bounce.h"
#include "Busy.h"

#include "../app/AppSettings.h"
#include "../app/Icons.h"
#include "../app/Theme.h"
#include "../core/Exporter.h"
#include "../dsp/Analysis.h"
#include "Dialogs.h"
#include "EffectsPanel.h"
#include "Hardware.h"
#include "MeterPanel.h"
#include "SidePanel.h"
#include "WaveData.h"
#include "BlockPanel.h"
#include "Presets.h"
#include "UiHelpers.h"
#include "WaveformView.h"
#include "version.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QProgressDialog>
#include <QScreen>
#include <QScrollBar>
#include <QSettings>
#include <QGuiApplication>
#include <QTimer>
#include <QSplitter>
#include <QStatusBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <cmath>
#include <thread>

namespace tc {

// ---------------------------------------------------------------- overview strip

class OverviewBar : public QWidget {
public:
    OverviewBar(Project* project, WaveformView* view, QWidget* parent) : QWidget(parent), m_project(project), m_view(view)
    {
        setFixedHeight(34);
        setCursor(Qt::PointingHandCursor);
        setToolTip(ui::tr2("The whole program. Click or drag to move the view."));
        connect(project, &Project::changed, this, [this]() { m_valid = false; update(); });
        connect(Theme::Notifier::instance(), &Theme::Notifier::changed, this, qOverload<>(&QWidget::update));
    }
    void setPlayhead(int64_t t) { if (t != m_playhead) { m_playhead = t; update(); } }
    void setView(WaveformView* v) { m_view = v; update(); }

protected:
    double fpp() const { return double(std::max<int64_t>(1, m_project->length())) / std::max(1, width()); }
    void resizeEvent(QResizeEvent*) override { m_valid = false; }
    void paintEvent(QPaintEvent*) override
    {
        const Theme::Colors& c = Theme::colors();
        QPainter p(this);
        p.fillRect(rect(), c.waveBg);
        const int64_t len = m_project->length();
        if (len <= 0)
            return;
        if (!m_valid) {
            m_cols = computeColumns(*m_project->playPlan(), *m_project->playParams(), 0, fpp(), width());
            m_valid = true;
        }
        for (const BlockSpan& s : blockSpans(m_project->clips())) // the blocks along the bottom
            if (const Block* b = m_project->blocks().find(s.id)) {
                const BlockGroup* g = m_project->blocks().group(b->group);
                p.fillRect(QRectF(s.from / fpp(), height() - 4, std::max(1.0, (s.to - s.from) / fpp() - 1.0), 4), BlockPanel::color(g ? g->color : b->color));
            }
        const double mid = height() / 2.0;
        QColor wc = c.wave;
        wc.setAlpha(170);
        p.setPen(wc);
        for (int x = 0; x < width() && x < int(m_cols.mn[0].size()); ++x) {
            float mn = m_cols.mn[0][size_t(x)], mx = m_cols.mx[0][size_t(x)];
            if (m_cols.lanes == 2) {
                mn = std::min(mn, m_cols.mn[1][size_t(x)]);
                mx = std::max(mx, m_cols.mx[1][size_t(x)]);
            }
            p.drawLine(QPointF(x + 0.5, mid - mx * (mid - 2)), QPointF(x + 0.5, mid - mn * (mid - 2) + 0.01));
        }
        if (m_view->hasSelection()) {
            p.fillRect(QRectF(m_view->selStart() / fpp(), 0, (m_view->selEnd() - m_view->selStart()) / fpp(), height()), c.waveSelFill);
        }
        // The view can run past the end of the program (empty space after it): keep the frame inside the bar.
        const double x0 = std::clamp(m_view->viewStart() / fpp(), 0.0, width() - 4.0);
        const double x1 = std::clamp((m_view->viewStart() + m_view->visibleFrames()) / fpp(), x0 + 4.0, double(width()));
        const QRectF win(x0, 1, x1 - x0, height() - 2);
        QColor fill = c.accent;
        fill.setAlpha(35);
        p.fillRect(win, fill);
        p.setPen(QPen(c.accent, 1.5));
        p.drawRect(win.adjusted(0, 0, -1, -1));
        if (m_playhead >= 0) {
            p.setPen(QPen(c.playhead, 1.5));
            p.drawLine(QPointF(m_playhead / fpp(), 0), QPointF(m_playhead / fpp(), height()));
        }
    }
    void move(int x)
    {
        const double center = x * fpp();
        m_view->setView(center - m_view->visibleFrames() / 2.0, m_view->framesPerPixel());
    }
    void mousePressEvent(QMouseEvent* e) override { move(e->pos().x()); }
    void mouseMoveEvent(QMouseEvent* e) override { if (e->buttons() & Qt::LeftButton) move(e->pos().x()); }

private:
    Project* m_project;
    WaveformView* m_view;
    WaveColumns m_cols;
    bool m_valid = false;
    int64_t m_playhead = -1;
};

// The program and the meters. The meters keep the width the user gave them; they give way only
// while the window is too small for it.
class MeterSplitter : public QSplitter {
public:
    explicit MeterSplitter(QWidget* parent) : QSplitter(Qt::Horizontal, parent)
    {
        connect(this, &QSplitter::splitterMoved, this, [this]() { m_wish = sizes().value(1, m_wish); });
    }
    int meterWidth() const { return m_wish; }
    void setMeterWidth(int w)
    {
        m_wish = w;
        place();
    }

protected:
    void resizeEvent(QResizeEvent* e) override
    {
        QSplitter::resizeEvent(e);
        place();
    }

private:
    void place()
    {
        if (count() == 2)
            setSizes({std::max(1, width() - handleWidth() - m_wish), m_wish});
    }
    int m_wish = 360;
};

// Waveform over effects. The effects get the height their tallest tab needs, or the one the user has chosen;
// all the rest is the waveform's.
class EffectSplitter : public QSplitter {
public:
    explicit EffectSplitter(QWidget* parent) : QSplitter(Qt::Vertical, parent)
    {
        connect(this, &QSplitter::splitterMoved, this, [this]() {
            m_wish = sizes().value(1, m_wish);
            QSettings().setValue("window/effects", m_wish);
        });
    }
    void setEffects(EffectsPanel* e, int wish) // wish 0: what the tabs need
    {
        m_effects = e;
        m_wish = wish;
        place();
    }

protected:
    void resizeEvent(QResizeEvent* e) override
    {
        QSplitter::resizeEvent(e);
        place();
    }
    void showEvent(QShowEvent* e) override // the sizes are known only now
    {
        QSplitter::showEvent(e);
        QTimer::singleShot(0, this, [this]() { place(); });
    }

private:
    void place()
    {
        if (!m_effects || count() != 2)
            return;
        const int h = m_wish > 0 ? m_wish : m_effects->fullHeight();
        setSizes({std::max(1, height() - handleWidth() - h), h});
    }
    EffectsPanel* m_effects = nullptr;
    int m_wish = 0;
};

// ---------------------------------------------------------------- construction

MainWindow::MainWindow()
{
    m_project = new Project(this);
    m_player = new Player(this);
    m_stepPlayer = new Player(this);
    m_stepRest.setSingleShot(true);
    m_stepRest.setInterval(1500);
    connect(&m_stepRest, &QTimer::timeout, m_stepPlayer, &Player::stop);
    m_project->setCrossfadeShape(AppSettings::crossfadeShape());
    setAcceptDrops(true);
    buildActions();

    auto* central = new QWidget(this);
    auto* root = new QHBoxLayout(central);
    root->setContentsMargins(8, 6, 8, 6);
    root->setSpacing(8);
    // The toolbar and the playback bar run over the side panel (markers, media) and the waveform;
    // the meters stand on the right.
    auto* left = new QWidget(central);
    auto* leftLay = new QVBoxLayout(left);
    leftLay->setContentsMargins(0, 0, 0, 0);
    leftLay->setSpacing(6);

    auto* tools = Theme::makePanel(left);
    buildToolbar(tools);
    leftLay->addWidget(tools);
    auto* transport = Theme::makePanel(left);
    buildTransport(transport);
    leftLay->addWidget(transport);

    auto* body = new QHBoxLayout;
    body->setSpacing(8);
    m_side = new SidePanel(m_project, left);
    connect(m_side, &SidePanel::foldRequested, this, [this](bool folded) { showSide(!folded); });
    body->addWidget(m_side);
    auto* effectSplit = new EffectSplitter(left);
    m_split = effectSplit;
    m_split->setObjectName(QStringLiteral("effectSplit"));
    auto* waveBox = Theme::makePanel(m_split);
    m_waveBox = waveBox;
    auto* wl = new QVBoxLayout(waveBox);
    m_waveLay = wl;
    wl->setContentsMargins(6, 6, 6, 6);
    wl->setSpacing(4);
    m_sequenceBar = new SequenceBar(m_project, aSeqNew, aDual, aMasterTrack, aAutomation, waveBox);
    wl->addWidget(m_sequenceBar);
    m_autoBar = new AutomationBar(m_project, waveBox);
    m_autoBar->hide();
    wl->addWidget(m_autoBar);
    m_masterSound = new MasterSound(m_project, this);
    QHBoxLayout* rows[3];
    for (int k = 0; k < 3; ++k) {
        m_rows[k] = new QWidget(waveBox);
        rows[k] = new QHBoxLayout(m_rows[k]);
        rows[k]->setContentsMargins(0, 0, 0, 0);
        rows[k]->setSpacing(4);
        m_heads[k] = new DeckHead(m_project, k, waveBox);
        WaveformView* v = new WaveformView(m_project, k, waveBox, k == WaveformView::kMaster ? m_masterSound : nullptr);
        (k == WaveformView::kMaster ? m_masterWave : m_waves[k]) = v;
        rows[k]->addWidget(m_heads[k]);
        rows[k]->addWidget(v, 1);
        connect(m_heads[k], &DeckHead::chosen, this, [this, k]() { activateTrack(k); });
    }
    m_masterWave->setObjectName(QStringLiteral("masterTrack"));
    m_masterWave->setMinimumHeight(64);
    m_rows[2]->hide();
    m_wave = m_waves[0];
    m_masterShown = QSettings().value(QStringLiteral("window/masterTrack"), false).toBool();
    m_overview = new OverviewBar(m_project, m_wave, waveBox);
    m_hscroll = new QScrollBar(Qt::Horizontal, waveBox);
    wl->addWidget(m_overview);
    wl->addWidget(m_rows[0], 1);
    wl->addWidget(m_rows[1], 1);
    wl->addWidget(m_rows[2], 1);
    wl->addWidget(m_hscroll);
    m_effects = new EffectsPanel(m_project, m_split);
    connect(m_effects, &EffectsPanel::touched, this, [this](int param) {
        if (aAutomation->isChecked())
            m_autoBar->choose(param);
    });
    connect(m_autoBar, &AutomationBar::paramChosen, this, &MainWindow::showAutomation);
    connect(m_autoBar, &AutomationBar::listChosen, m_effects, &EffectsPanel::showParam);
    connect(m_project, &Project::fxPlaceChanged, this, &MainWindow::placeMaster);
    connect(m_autoBar, &AutomationBar::pointChosen, this, [this](int index) {
        lineView()->setAutoPoint(index);
        updateActions();
    });
    connect(m_autoBar, &AutomationBar::deleteRequested, this, [this]() { m_autoBar->deletePoints(lineView()->autoChosen()); });
    m_split->addWidget(waveBox);
    m_split->addWidget(m_effects);
    m_split->setStretchFactor(0, 1);
    m_split->setStretchFactor(1, 0);
    m_split->setChildrenCollapsible(false);
    m_toolStrip = Theme::makePanel(left);
    auto* stripLay = new QVBoxLayout(m_toolStrip);
    stripLay->setContentsMargins(0, 0, 0, 0);
    stripLay->addStretch(1);
    body->addWidget(m_toolStrip);
    body->addWidget(m_split, 1);
    buildTools();
    leftLay->addLayout(body, 1);
    // The border between the program and the meters can be dragged; narrow meters are all digital.
    auto* meterSplit = new MeterSplitter(central);
    m_meterSplit = meterSplit;
    m_meterSplit->setObjectName(QStringLiteral("meterSplit"));
    m_meterSplit->setChildrenCollapsible(false);
    m_meterSplit->setHandleWidth(8);
    m_meterSplit->addWidget(left);
    auto* meterBox = Theme::makePanel(m_meterSplit);
    auto* ml = new QVBoxLayout(meterBox);
    ml->setContentsMargins(4, 6, 4, 6);
    auto* meterTag = Theme::makeLabel(tr("OUTPUT"), "deckTag", meterBox);
    ml->addWidget(meterTag, 0, Qt::AlignHCenter);
    m_meters = new MeterPanel(meterBox);
    ml->addWidget(m_meters, 1);
    meterBox->setMinimumWidth(MeterPanel::kNarrowest + 8);
    meterBox->setMaximumWidth(480);
    m_meterSplit->addWidget(meterBox);
    m_meterSplit->setStretchFactor(0, 1);
    m_meterSplit->setStretchFactor(1, 0);
    m_meterSplit->handle(1)->setToolTip(tr("Drag to make the meters wider or narrower. Narrow: digital meters only, with VU bars at both sides."));
    root->addWidget(m_meterSplit);
    setCentralWidget(central);

    m_message = new QLabel(this);
    statusBar()->addWidget(m_message, 1);
    statusBar()->addPermanentWidget(new BusyLabel(this));

    buildMenus();
    m_effects->setBypassAction(aBypass);

    // Wiring
    connect(m_project, &Project::changed, this, [this]() {
        followProject();
        {
            const auto spans = blockSpans(m_project->clips());
            std::vector<int> ids = m_chosen;
            std::erase_if(ids, [&](int id) { return !spanOf(spans, id); });
            chooseBlocks(ids, false);
            showGap();
        }
        // A range after the end stays, but what was selected does not become one when the program gets shorter
        if (const int64_t len = m_project->length(); len < m_lastLength) {
            m_wave->setSelection(std::min(m_wave->selStart(), len), std::min(m_wave->selEnd(), len));
            if (m_wave->cursor() > len) // else the next sound would leave empty space before it
                m_wave->setCursorFrame(len);
        } else {
            m_wave->setSelection(m_wave->selStart(), m_wave->selEnd());
        }
        m_lastLength = m_project->length();
        updateActions();
        updateTimes();
        updateTitle();
    });
    connect(m_project, &Project::formatChanged, this, &MainWindow::updateFormatLabel);
    connect(m_project, &Project::modifiedChanged, this, &MainWindow::updateTitle);
    connect(m_project->undoStack(), &QUndoStack::indexChanged, this, &MainWindow::updateActions);
    connect(m_masterWave, &WaveformView::selectionChanged, this, [this]() {
        if (masterTarget()) // the same time on all tracks
            m_wave->setSelection(m_masterWave->selStart(), m_masterWave->selEnd());
    });
    for (WaveformView* v : m_waves) { // what is edited
        WaveformView* other = m_waves[1 - v->deck()];
        connect(v, &WaveformView::overOtherDeck, other, &WaveformView::setDropHere);
        connect(v, &WaveformView::blocksToOtherDeck, this, &MainWindow::toOtherDeck);
        connect(v, &WaveformView::selectionChanged, this, [this, v]() {
            m_overview->update();
            if (v != m_wave)
                return;
            m_masterWave->setSelection(v->selStart(), v->selEnd());
            if (!m_choosing && !masterTarget()) { // the blocks that are selected as a whole
                std::vector<int> ids;
                for (const BlockSpan& s : blockSpans(m_project->clips()))
                    if (m_wave->hasSelection() && s.from >= m_wave->selStart() && s.to <= m_wave->selEnd())
                        ids.push_back(s.id);
                chooseBlocks(ids, false);
            }
            showGap();
            updateTimes();
            updateActions();
        });
        connect(v, &WaveformView::blocksChosen, this, [this](const std::vector<int>& ids) { chooseBlocks(ids); });
        connect(v, &WaveformView::splitRequested, this, &MainWindow::splitAt);
        connect(v, &WaveformView::eraseRequested, this, &MainWindow::eraseChosen);
        connect(v, &WaveformView::contextMenuAt, this, &MainWindow::contextMenu);
    }
    for (WaveformView* v : allViews()) {
        connect(v, &WaveformView::activated, this, [this, v]() { activateTrack(v->deck()); });
        connect(v, &WaveformView::cursorMoved, this, [this, v](int64_t t) {
            for (WaveformView* o : allViews())
                if (o != v)
                    o->setCursorFrame(t);
            updateTimes();
        });
        connect(v, &WaveformView::scrubStarted, this, &MainWindow::startScrub);
        connect(v, &WaveformView::scrubMoved, this, [this](int64_t t) {
            if (m_scrubbing)
                m_player->scrubTo(t);
        });
        connect(v, &WaveformView::scrubEnded, this, [this]() {
            if (m_scrubbing)
                stopPlay();
            m_scrubbing = false;
        });
        connect(v, &WaveformView::seekRequested, this, &MainWindow::seek);
        connect(v, &WaveformView::autoPointChosen, this, [this, v](int index) {
            for (WaveformView* o : allViews())
                if (o != v)
                    o->setAutoPoint(-1);
            m_autoBar->setPoint(index);
            updateActions();
        });
        connect(v, &WaveformView::autoMenuAt, this, [this](const QPoint& at) {
            QMenu menu(this);
            m_autoBar->fillMenu(&menu);
            menu.exec(at);
        });
        connect(v, &WaveformView::message, this, [this](const QString& t) { m_message->setText(t); });
    }
    for (WaveformView* v : allViews()) {
        connect(v, &WaveformView::verticalZoomChanged, this, [this, v](double z) {
            for (WaveformView* o : allViews())
                if (o != v && o->verticalZoom() != z)
                    o->setVerticalZoom(z);
            showVerticalZoom(z);
        });
        connect(v, &WaveformView::viewChanged, this, [this, v]() {
            if (v != m_wave && !v->isVisible())
                return; // of a deck that is not shown
            if (!m_syncing) {
                m_syncing = true;
                for (WaveformView* o : allViews())
                    if (o != v && (o == m_wave || o->isVisible()) && (o->viewStart() != v->viewStart() || o->framesPerPixel() != v->framesPerPixel()))
                        o->setView(v->viewStart(), v->framesPerPixel());
                m_syncing = false;
            }
            m_overview->update();
            if (v != m_wave)
                return;
            m_updatingScroll = true;
            const double fpp = m_wave->framesPerPixel();
            const int total = int(std::min<double>(2e9, m_project->length() / fpp));
            const int page = m_wave->width();
            m_hscroll->setRange(0, std::max(0, total - page / 2));
            m_hscroll->setPageStep(page);
            m_hscroll->setSingleStep(std::max(1, page / 20));
            m_hscroll->setValue(int(m_wave->viewStart() / fpp));
            m_updatingScroll = false;
        });
        connect(v, &WaveformView::markerRenameRequested, this, [this](int i) {
            showSide(true);
            m_side->showMarkers();
            m_side->markers()->renameMarker(i);
        });
        connect(v, &WaveformView::blockClicked, this, [this](int id, Qt::KeyboardModifiers m) {
            std::vector<int> ids{id};
            if (m & (Qt::ControlModifier | Qt::ShiftModifier)) {
                const auto spans = blockSpans(m_project->clips());
                ids.clear();
                int a = -1, b = -1;
                for (int i = 0; i < int(spans.size()); ++i) {
                    const bool was = std::find(m_chosen.begin(), m_chosen.end(), spans[size_t(i)].id) != m_chosen.end();
                    if (spans[size_t(i)].id == id ? !was || (m & Qt::ShiftModifier) : was)
                        ids.push_back(spans[size_t(i)].id);
                    if (was || spans[size_t(i)].id == id) {
                        a = a < 0 ? i : a;
                        b = i;
                    }
                }
                if (m & Qt::ShiftModifier) { // everything between them
                    ids.clear();
                    for (int i = a; i <= b && a >= 0; ++i)
                        ids.push_back(spans[size_t(i)].id);
                }
            }
            // A group goes together; with Alt only the block itself
            if (!(m & (Qt::AltModifier | Qt::ShiftModifier))) {
                const auto group = withGroups(m_project->clips(), m_project->blocks(), {id});
                if (std::find(ids.begin(), ids.end(), id) != ids.end())
                    ids = withGroups(m_project->clips(), m_project->blocks(), ids);
                else // Ctrl on one that was chosen
                    std::erase_if(ids, [&](int x) { return std::find(group.begin(), group.end(), x) != group.end(); });
            }
            chooseBlocks(ids);
        });
        connect(v, &WaveformView::crossfadeClicked, this, [this](int join, const QPoint& at) {
            auto* menu = new QMenu(this);
            menu->setObjectName(QStringLiteral("crossfadeMenu"));
            menu->setAttribute(Qt::WA_DeleteOnClose);
            fillCrossfadeMenu(menu, join);
            menu->popup(at + QPoint(6, 6));
        });
        connect(v, &WaveformView::blockRenameRequested, this, &MainWindow::renameBlock);
        connect(v, &WaveformView::blocksMoveRequested, this, &MainWindow::moveBlocksBefore);
        connect(v, &WaveformView::blocksShiftRequested, this, &MainWindow::shiftBlocks);
    }
    connect(m_sequenceBar, &SequenceBar::chosen, this, &MainWindow::showSequence);
    connect(m_sequenceBar, &SequenceBar::renameRequested, this, &MainWindow::renameSequence);
    connect(m_sequenceBar, &SequenceBar::menuRequested, this, [this](int index, const QPoint& at) {
        showSequence(index);
        QMenu menu(this);
        menu.addActions({aSeqRename, aSeqCopy, aSeqDelete});
        menu.exec(at);
    });
    connect(m_effects->target(), &FxTargetBar::deckChosen, this, [this](int deck) {
        activateDeck(deck);
        m_project->setFxPlace({Project::FxTarget::Deck, 0});
    });
    connect(m_project, &Project::fxPlaceChanged, this, &MainWindow::watchFx);
    connect(m_effects, &EffectsPanel::learnNoiseRequested, this, &MainWindow::learnNoise);
    connect(m_effects, &EffectsPanel::message, this, [this](const QString& t) { m_message->setText(t); });
    connect(m_player, &Player::finished, this, &MainWindow::onPlayerFinished);
    connect(m_meters, &MeterPanel::referenceChanged, this, [this](double db) {
        for (DeckHead* h : findChildren<DeckHead*>())
            h->setReference(db);
    });
    connect(m_meters, &MeterPanel::resetLoudness, this, [this]() {
        if (m_player->analyzer()) m_player->analyzer()->resetIntegrated();
    });
    connect(m_hscroll, &QScrollBar::valueChanged, this, [this](int v) {
        if (!m_updatingScroll)
            m_wave->setView(v * m_wave->framesPerPixel(), m_wave->framesPerPixel());
    });
    connect(Theme::Notifier::instance(), &Theme::Notifier::changed, this, &MainWindow::retheme);

    // Markers and media
    MarkerPanel* mp = m_side->markers();
    connect(mp, &MarkerPanel::jumpRequested, this, [this](int64_t t) {
        seek(t);
        m_wave->setCursorFrame(t);
        m_wave->scrollToFrame(t);
    });
    connect(mp, &MarkerPanel::playRequested, this, [this](int64_t t) {
        m_wave->setSelection(t, t);
        m_wave->setCursorFrame(t);
        m_wave->scrollToFrame(t);
        startPlay(t);
    });
    connect(mp, &MarkerPanel::selectRequested, this, [this](int64_t a, int64_t b) {
        m_wave->setSelection(a, b);
        m_wave->setCursorFrame(a);
        m_wave->scrollToFrame(a);
    });
    connect(mp, &MarkerPanel::addRequested, this, [this]() { addMarker(); });
    BlockPanel* bp = m_side->blocks();
    connect(bp, &BlockPanel::chosen, this, [this](const std::vector<int>& ids) { chooseBlocks(ids); });
    connect(bp, &BlockPanel::playRequested, this, [this](int id) {
        const auto spans = blockSpans(m_project->clips());
        if (const BlockSpan* s = spanOf(spans, id))
            startPlay(s->from);
    });
    connect(bp, &BlockPanel::splitRequested, this, &MainWindow::splitAtCursor);
    connect(bp, &BlockPanel::joinRequested, this, &MainWindow::joinChosen);
    connect(bp, &BlockPanel::groupRequested, this, &MainWindow::groupChosen);
    connect(bp, &BlockPanel::ungroupRequested, this, &MainWindow::ungroupChosen);
    connect(bp, &BlockPanel::moveRequested, this, &MainWindow::moveChosen);
    connect(bp, &BlockPanel::exportRequested, this, &MainWindow::exportBlocksDialog);
    connect(bp, &BlockPanel::menuRequested, this, [this](const QPoint& pos) {
        QMenu menu(this);
        fillBlockMenu(&menu)->exec(pos);
    });
    connect(bp, &BlockPanel::shiftRequested, this, &MainWindow::shiftBlocks);
    connect(m_side->media(), &MediaPanel::importRequested, this, [this](const QStringList& paths) { importFiles(paths); });
    connect(m_side->media(), &MediaPanel::previewStarted, this, &MainWindow::stopPlay);
    showSide(QSettings().value(QStringLiteral("side/visible"), true).toBool());

    m_timer.setInterval(33);
    connect(&m_timer, &QTimer::timeout, this, &MainWindow::tick);
    m_timer.start();

    QSettings s;
    restoreGeometry(s.value("window/geometry").toByteArray());
    effectSplit->setEffects(m_effects, s.value("window/effects", 0).toInt());
    meterSplit->setMeterWidth(std::clamp(s.value("window/meters", 360).toInt(), MeterPanel::kNarrowest + 8, 480));
    connect(m_meterSplit, &QSplitter::splitterMoved, this, [meterSplit]() { QSettings().setValue("window/meters", meterSplit->meterWidth()); });
    if (!s.contains("window/geometry"))
        resize(QSize(1860, 940).boundedTo(screen()->availableSize() - QSize(40, 80)));
    placeFollow();
    m_project->setFormat(48000, SampleFormat::Int24, 2);
    followProject();
    m_project->undoStack()->clear();
    updateTitle();
    updateFormatLabel();
    updateActions();
    updateTimes();
    m_message->setText(tr("Start with File > New project, or drop audio files here."));
}

MainWindow::~MainWindow()
{
    m_player->stop();
}

void MainWindow::buildActions()
{
    const auto act = [this](const QString& text, const QString& icon, const QKeySequence& key, auto slot) {
        auto* a = new QAction(text, this);
        if (!icon.isEmpty())
            a->setIcon(Icons::make(icon));
        if (!key.isEmpty())
            a->setShortcut(key);
        a->setShortcutContext(Qt::WindowShortcut);
        connect(a, &QAction::triggered, this, slot);
        addAction(a);
        return a;
    };
    aNew = act(tr("New project…"), QStringLiteral("newProject"), QKeySequence::New, &MainWindow::newProject);
    aNew->setShortcuts({QKeySequence(QStringLiteral("Ctrl+N")), QKeySequence(QStringLiteral("Ctrl+Alt+N"))});
    aOpen = act(tr("Open project…"), QStringLiteral("open"), QKeySequence::Open, &MainWindow::open);
    aSave = act(tr("Save project"), QStringLiteral("save"), QKeySequence::Save, [this]() { save(); });
    aSaveAs = act(tr("Save project as…"), QString(), QKeySequence(QStringLiteral("Ctrl+Shift+S")), [this]() { saveAs(); });
    aImport = act(tr("Import audio…"), QStringLiteral("import"), QKeySequence(QStringLiteral("Ctrl+I")), &MainWindow::importDialog);
    aImport->setIconText(tr("Import audio")); // on the toolbar button: without the dots
    aExport = act(tr("Export…"), QStringLiteral("export"), QKeySequence(QStringLiteral("Ctrl+M")), &MainWindow::exportDialog);
    aExport->setShortcuts({QKeySequence(QStringLiteral("Ctrl+M")), QKeySequence(QStringLiteral("Ctrl+E"))});
    aExport->setIconText(tr("Export audio"));
    aQuit = act(tr("Exit"), QString(), QKeySequence(QStringLiteral("Ctrl+Q")), &QWidget::close);

    aUndo = act(tr("Undo"), QStringLiteral("undo"), QKeySequence::Undo, [this]() { m_project->undoStack()->undo(); });
    aRedo = act(tr("Redo"), QStringLiteral("redo"), QKeySequence(QStringLiteral("Ctrl+Y")), [this]() { m_project->undoStack()->redo(); });
    aRedo->setShortcuts({QKeySequence(QStringLiteral("Ctrl+Shift+Z")), QKeySequence(QStringLiteral("Ctrl+Y"))});
    aCut = act(tr("Cut"), QStringLiteral("cut"), QKeySequence::Cut, &MainWindow::cutSel);
    aCopy = act(tr("Copy"), QStringLiteral("copy"), QKeySequence::Copy, &MainWindow::copySel);
    aPaste = act(tr("Paste"), QStringLiteral("paste"), QKeySequence::Paste, &MainWindow::paste);
    aDelete = act(tr("Delete"), QStringLiteral("delete"), QKeySequence(Qt::Key_Delete), &MainWindow::deleteSel);
    aSilence = act(tr("Make silent"), QString(), QKeySequence(Qt::Key_Semicolon), &MainWindow::silenceSel);
    aTrim = act(tr("Keep only the selection"), QString(), QKeySequence(QStringLiteral("Ctrl+T")), &MainWindow::trimToSel);
    aSplit = act(tr("Split at the cursor"), QStringLiteral("split"), QKeySequence(QStringLiteral("Ctrl+K")), &MainWindow::splitAtCursor);
    aSelAll = act(tr("Select all"), QString(), QKeySequence::SelectAll, [this]() { m_wave->setSelection(0, m_project->length()); });
    aSelNone = act(tr("Select none"), QString(), QKeySequence(Qt::Key_Escape), [this]() {
        m_wave->setSelection(m_wave->cursor(), m_wave->cursor());
        chooseBlocks({}, false);
    });
    aSelNone->setShortcuts({QKeySequence(QStringLiteral("Ctrl+Shift+A")), QKeySequence(QStringLiteral("Ctrl+Shift+X")), QKeySequence(Qt::Key_Escape)});
    aFadeIn = act(tr("Fade in"), QStringLiteral("fadeIn"), QKeySequence(QStringLiteral("Alt+I")), &MainWindow::fadeIn);
    aFadeOut = act(tr("Fade out"), QStringLiteral("fadeOut"), QKeySequence(QStringLiteral("Alt+O")), &MainWindow::fadeOut);
    aNoFades = act(tr("Remove fades in the selection"), QString(), QKeySequence(), &MainWindow::removeFades);
    aXfade = act(tr("Crossfade at the cut nearest the cursor"), QString(), QKeySequence(QStringLiteral("Ctrl+Shift+D")), &MainWindow::crossfadeAtCursor);
    aGain = act(tr("Clip gain…"), QString(), QKeySequence(Qt::Key_G), &MainWindow::clipGain);
    aNormalize = act(tr("Normalize (peak) to −1 dBFS"), QString(), QKeySequence(QStringLiteral("Alt+N")), &MainWindow::normalize);
    aNormalizeAvg = act(tr("Normalize (average)…"), QString(), QKeySequence(QStringLiteral("Alt+A")), &MainWindow::normalizeAverage);
    aTimeShift = act(tr("Time shift…"), QStringLiteral("timeShift"), QKeySequence(QStringLiteral("Alt+S")), &MainWindow::timeShift);
    aRestore = act(tr("Old recording to high resolution…"), QStringLiteral("restore"), QKeySequence(QStringLiteral("Alt+Shift+R")), &MainWindow::restoreRecording);
    aDeclick = act(tr("Momentary peak reduction…"), QStringLiteral("peak"), QKeySequence(QStringLiteral("Alt+K")), &MainWindow::declick);
    aUndeclick = act(tr("Bring back the original waveform (undo peak reduction and DC removal)"), QString(), QKeySequence(), &MainWindow::removeClickRepairs);
    aExportSplit = act(tr("Export L and R as two mono files…"), QStringLiteral("export"), QKeySequence(QStringLiteral("Ctrl+Shift+E")), &MainWindow::exportSplitDialog);

    aZoomIn = act(tr("Zoom in"), QStringLiteral("zoomIn"), QKeySequence(QStringLiteral("Ctrl+=")), [this]() {
        m_wave->zoomBy(2.0, double(m_player->isPlaying() ? m_player->position() : m_wave->cursor()));
    });
    aZoomOut = act(tr("Zoom out"), QStringLiteral("zoomOut"), QKeySequence(QStringLiteral("Ctrl+-")), [this]() {
        m_wave->zoomBy(0.5, double(m_player->isPlaying() ? m_player->position() : m_wave->cursor()));
    });
    aZoomFit = act(tr("Whole program"), QStringLiteral("zoomFit"), QKeySequence(Qt::Key_Backslash), [this]() { m_wave->zoomFit(); });
    aZoomFit->setShortcuts({QKeySequence(Qt::Key_Backslash), QKeySequence(QStringLiteral("Ctrl+0"))});
    aZoomSel = act(tr("Zoom to the selection"), QStringLiteral("zoomSel"), QKeySequence(QStringLiteral("Ctrl+9")), [this]() { m_wave->zoomToSelection(); });

    aPlay = act(tr("Play / stop"), QStringLiteral("play"), QKeySequence(Qt::Key_Space), &MainWindow::togglePlay);
    aLoop = act(tr("Loop the selection"), QStringLiteral("loop"), QKeySequence(QStringLiteral("Ctrl+L")), [this](bool on) {
        if (m_player->isPlaying())
            m_player->setLoop(on && m_wave->hasSelection() ? m_wave->selStart() : -1, on && m_wave->hasSelection() ? m_wave->selEnd() : -1);
    });
    aLoop->setCheckable(true);
    aHome = act(tr("Go to the start"), QStringLiteral("start"), QKeySequence(Qt::Key_Home), [this]() { seek(0); m_wave->scrollToFrame(0); });
    aEnd = act(tr("Go to the end"), QStringLiteral("end"), QKeySequence(Qt::Key_End), [this]() {
        seek(m_project->length());
        m_wave->scrollToFrame(m_project->length());
    });

    aStereo = act(tr("2CH (stereo)"), QString(), QKeySequence(), [this]() { setChannels(2, m_project->playParams()->monoMode); });
    aMonoMix = act(tr("1CH: mix L + R"), QStringLiteral("mono"), QKeySequence(), [this]() { setChannels(1, MonoMode::Mix); });
    aMonoL = act(tr("1CH: left only"), QString(), QKeySequence(), [this]() { setChannels(1, MonoMode::Left); });
    aMonoR = act(tr("1CH: right only"), QString(), QKeySequence(), [this]() { setChannels(1, MonoMode::Right); });
    aInvL = act(tr("Invert polarity of L"), QString(), QKeySequence(), [this]() { toggleInvert(0); });
    aInvR = act(tr("Invert polarity of R"), QString(), QKeySequence(), [this]() { toggleInvert(1); });
    aTone = act(tr("Make a test signal…"), QString(), QKeySequence(), &MainWindow::makeTestSignal);
    aTone->setStatusTip(tr("A tone of any frequency, white noise or pink noise, 1 minute long"));
    aInvM = act(tr("Invert polarity of 1CH"), QString(), QKeySequence(), [this]() { toggleInvert(2); });
    for (QAction* a : {aStereo, aMonoMix, aMonoL, aMonoR, aInvL, aInvR, aInvM})
        a->setCheckable(true);

    aLearnSel = act(tr("Learn noise from the selection"), QStringLiteral("learn"), QKeySequence(QStringLiteral("Shift+P")), [this]() { learnNoise(true); });
    aLearnAuto = act(tr("Find the noise automatically"), QString(), QKeySequence(), [this]() { learnNoise(false); });
    aRemoveDc = act(tr("Remove DC offset"), QString(), QKeySequence(QStringLiteral("Alt+D")), &MainWindow::removeDc);
    aSettings = act(tr("Settings…"), QStringLiteral("settings"), QKeySequence(QStringLiteral("Ctrl+,")), &MainWindow::showSettings);
    aAbout = act(tr("About Tapecut"), QString(), QKeySequence(), [this]() { showAbout(this); });
    aShortcuts = act(tr("Keyboard shortcuts"), QString(), QKeySequence(Qt::Key_F1), &MainWindow::showShortcuts);
    aShortcuts->setShortcuts({QKeySequence(Qt::Key_F1), QKeySequence(QStringLiteral("Ctrl+Alt+K"))});
    aHelpStart = act(tr("Getting started"), QString(), QKeySequence(QStringLiteral("Shift+F1")), [this]() { showHelp(this, QStringLiteral("start")); });

    // More ways to move, select and play (most work without a mouse)
    aDelete->setShortcuts({QKeySequence(Qt::Key_Delete), QKeySequence(QStringLiteral("Shift+Delete")), QKeySequence(Qt::Key_Apostrophe), QKeySequence(Qt::Key_Backspace)});
    // "^" is where "=" is on a Japanese keyboard
    aZoomIn->setShortcuts({QKeySequence(Qt::Key_Equal), QKeySequence(Qt::Key_AsciiCircum), QKeySequence(QStringLiteral("Ctrl+=")), QKeySequence(QStringLiteral("Ctrl++"))});
    aZoomOut->setShortcuts({QKeySequence(Qt::Key_Minus), QKeySequence(QStringLiteral("Ctrl+-"))});
    aPlayFrom = act(tr("Play from the start of the selection again"), QString(), QKeySequence(Qt::Key_Return), [this]() {
        startPlay(m_wave->hasSelection() ? m_wave->selStart() : m_wave->cursor());
    });
    aPlayFrom->setShortcuts({QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter)});
    aPlayToEnd = act(tr("Play from the cursor to the end"), QString(), QKeySequence(QStringLiteral("Shift+Space")), &MainWindow::playToEnd);
    aPlayAround = act(tr("Play around the cursor (2 s before and after)"), QString(), QKeySequence(QStringLiteral("Shift+K")), &MainWindow::playAroundCursor);
    aShuttleFwd = act(tr("Play forward (again: faster)"), QStringLiteral("faster"), QKeySequence(Qt::Key_L), [this]() { shuttle(1); });
    aShuttleBack = act(tr("Play backward (again: faster)"), QStringLiteral("fasterBack"), QKeySequence(Qt::Key_J), [this]() { shuttle(-1); });
    aShuttleStop = act(tr("Stop where it is heard"), QString(), QKeySequence(Qt::Key_K), &MainWindow::stopHere);
    for (QAction* a : {aShuttleFwd, aShuttleBack}) // one press, one step
        a->setAutoRepeat(false);
    aSelStart = act(tr("Go to the start of the selection"), QString(), QKeySequence(Qt::Key_BracketLeft), [this]() { moveTo(m_wave->selStart(), false); });
    aSelStart->setShortcuts({QKeySequence(QStringLiteral("Shift+I")), QKeySequence(Qt::Key_BracketLeft)});
    aSelEnd = act(tr("Go to the end of the selection"), QString(), QKeySequence(Qt::Key_BracketRight), [this]() { moveTo(m_wave->selEnd(), false); });
    aSelEnd->setShortcuts({QKeySequence(QStringLiteral("Shift+O")), QKeySequence(Qt::Key_BracketRight)});
    aSelClip = act(tr("Select the clip at the cursor"), QString(), QKeySequence(Qt::Key_X), &MainWindow::selectClipHere);
    aSelToStart = act(tr("Select to the start"), QString(), QKeySequence(QStringLiteral("Shift+Home")), [this]() { moveTo(0, true); });
    aSelToEnd = act(tr("Select to the end"), QString(), QKeySequence(QStringLiteral("Shift+End")), [this]() { moveTo(m_project->length(), true); });
    const auto sec = [this](double s) { return int64_t(s * m_project->rate()); };
    aLeft = act(tr("Back 1 second"), QString(), QKeySequence(Qt::Key_Left), [this, sec]() { stepTo(here() - sec(1), false); });
    aRight = act(tr("Forward 1 second"), QString(), QKeySequence(Qt::Key_Right), [this, sec]() { stepTo(here() + sec(1), false); });
    aLeftFine = act(tr("Back 10 ms"), QString(), QKeySequence(QStringLiteral("Alt+Left")), [this, sec]() { stepTo(here() - sec(0.01), false); });
    aRightFine = act(tr("Forward 10 ms"), QString(), QKeySequence(QStringLiteral("Alt+Right")), [this, sec]() { stepTo(here() + sec(0.01), false); });
    aPrevCut = act(tr("Previous cut"), QString(), QKeySequence(Qt::Key_Up), [this]() { moveTo(cutBefore(here()), false); });
    aNextCut = act(tr("Next cut"), QString(), QKeySequence(Qt::Key_Down), [this]() { moveTo(cutAfter(here()), false); });
    aPrevEdge = act(tr("Previous marker, cut or selection edge"), QString(), QKeySequence(QStringLiteral("Ctrl+Left")), [this]() { stepTo(edgeFrom(-1), false); });
    aNextEdge = act(tr("Next marker, cut or selection edge"), QString(), QKeySequence(QStringLiteral("Ctrl+Right")), [this]() { stepTo(edgeFrom(1), false); });
    aExtLeft = act(tr("Extend the selection back 1 second"), QString(), QKeySequence(QStringLiteral("Shift+Left")), [this, sec]() { stepTo(m_wave->cursor() - sec(1), true); });
    aExtRight = act(tr("Extend the selection forward 1 second"), QString(), QKeySequence(QStringLiteral("Shift+Right")), [this, sec]() { stepTo(m_wave->cursor() + sec(1), true); });
    aExtPrevCut = act(tr("Extend the selection to the previous cut"), QString(), QKeySequence(QStringLiteral("Ctrl+Shift+Left")), [this]() { stepTo(cutBefore(m_wave->cursor()), true); });
    aExtNextCut = act(tr("Extend the selection to the next cut"), QString(), QKeySequence(QStringLiteral("Ctrl+Shift+Right")), [this]() { stepTo(cutAfter(m_wave->cursor()), true); });
    aInPoint = act(tr("Selection starts here (in point)"), QString(), QKeySequence(Qt::Key_I), &MainWindow::setInPoint);
    aOutPoint = act(tr("Selection ends here (out point)"), QString(), QKeySequence(Qt::Key_O), &MainWindow::setOutPoint);
    aPageLeft = act(tr("Scroll back one screen"), QString(), QKeySequence(Qt::Key_PageUp), [this]() {
        m_wave->setView(m_wave->viewStart() - m_wave->visibleFrames() * 0.9, m_wave->framesPerPixel());
    });
    aPageRight = act(tr("Scroll forward one screen"), QString(), QKeySequence(Qt::Key_PageDown), [this]() {
        m_wave->setView(m_wave->viewStart() + m_wave->visibleFrames() * 0.9, m_wave->framesPerPixel());
    });
    aTaller = act(tr("Zoom in vertically"), QStringLiteral("vzoomIn"), QKeySequence(QStringLiteral("Ctrl+Up")), [this]() { m_wave->zoomVerticalStep(2); });
    aTaller->setShortcuts({QKeySequence(QStringLiteral("Alt+=")), QKeySequence(QStringLiteral("Alt+^")), QKeySequence(QStringLiteral("Ctrl+Up"))});
    aShorter = act(tr("Zoom out vertically"), QStringLiteral("vzoomOut"), QKeySequence(QStringLiteral("Ctrl+Down")), [this]() { m_wave->zoomVerticalStep(-2); });
    aShorter->setShortcuts({QKeySequence(QStringLiteral("Alt+-")), QKeySequence(QStringLiteral("Ctrl+Down"))});
    aVFit = act(tr("Fit vertically to the loudest part on screen"), QStringLiteral("vzoomFit"), QKeySequence(QStringLiteral("Ctrl+8")), [this]() { m_wave->fitVertical(); });
    aVReset = act(tr("Vertical zoom back to full scale"), QString(), QKeySequence(QStringLiteral("Ctrl+7")), [this]() { m_wave->setVerticalZoom(1.0); });
    aDuplicate = act(tr("Duplicate the selection"), QString(), QKeySequence(QStringLiteral("Ctrl+Shift+/")), &MainWindow::duplicateSel);
    aBypass = act(tr("Turn all effects off for now (compare)"), QString(), QKeySequence(QStringLiteral("Ctrl+B")), [this](bool on) { setBypass(on); });
    aBypass->setCheckable(true);
    aBypass->setIconText(tr("Effects off"));
    aToggleMono = act(tr("Switch 1CH / 2CH"), QString(), QKeySequence(QStringLiteral("Alt+M")), [this]() {
        setChannels(m_project->channels() == 1 ? 2 : 1, m_project->playParams()->monoMode);
    });
    aMeterReset = act(tr("Reset the peak values and loudness"), QString(), QKeySequence(Qt::Key_R), [this]() { m_meters->resetHolds(); });
    const QStringList tabNames = {tr("Channels"), tr("Noise reduction"), tr("Gate"), tr("EQ"), tr("De-esser"), tr("Compressor"), tr("Limiter / output")};
    for (int i = 0; i < tabNames.size(); ++i)
        aTabs << act(tabNames[i], QString(), QKeySequence(QStringLiteral("Alt+%1").arg(i + 1)), [this, i]() { m_effects->showTab(i); });

    aAddMarker = act(tr("Add a marker"), QStringLiteral("marker"), QKeySequence(Qt::Key_M), [this]() { addMarker(); });
    aAddMarker->setShortcuts({QKeySequence(Qt::Key_M), QKeySequence(Qt::Key_Asterisk)});
    aPrevMarker = act(tr("Previous marker"), QString(), QKeySequence(QStringLiteral("Ctrl+Alt+Left")), [this]() { goToMarker(-1); });
    aPrevMarker->setShortcuts({QKeySequence(QStringLiteral("Ctrl+Alt+Left")), QKeySequence(QStringLiteral("Ctrl+Shift+M"))});
    aNextMarker = act(tr("Next marker"), QString(), QKeySequence(QStringLiteral("Ctrl+Alt+Right")), [this]() { goToMarker(1); });
    aNextMarker->setShortcuts({QKeySequence(QStringLiteral("Ctrl+Alt+Right")), QKeySequence(QStringLiteral("Shift+M"))});
    aSidePanel = act(tr("Show the panel on the left"), QString(), QKeySequence(QStringLiteral("Ctrl+Shift+B")), [this](bool on) { showSide(on); });
    aSidePanel->setCheckable(true);
    aShowMarkers = act(tr("Marker list"), QString(), QKeySequence(QStringLiteral("Alt+8")), [this]() {
        showSide(true);
        m_side->showMarkers();
    });
    aShowMedia = act(tr("Media explorer"), QString(), QKeySequence(QStringLiteral("Alt+9")), [this]() {
        showSide(true);
        m_side->showMedia();
    });

    aBlockFromSel = act(tr("Make the selection a block"), QString(), QKeySequence(QStringLiteral("Ctrl+Shift+K")), &MainWindow::blockFromSelection);
    aJoinBlocks = act(tr("Join the chosen blocks into one"), QString(), QKeySequence(QStringLiteral("Ctrl+J")), &MainWindow::joinChosen);
    aGroup = act(tr("Group the blocks"), QString(), QKeySequence(QStringLiteral("Ctrl+G")), &MainWindow::groupChosen);
    aUngroup = act(tr("Ungroup"), QString(), QKeySequence(QStringLiteral("Ctrl+Shift+G")), &MainWindow::ungroupChosen);
    aBounce = act(tr("Bounce the blocks…"), QString(), QKeySequence(QStringLiteral("Ctrl+Alt+G")), &MainWindow::bounceChosen);
    aBounce->setStatusTip(tr("The chosen blocks, or their group, become one waveform with their effects in it, in a new file. The recordings are not changed."));
    aBlockEarlier = act(tr("Move one place earlier"), QString(), QKeySequence(QStringLiteral("Ctrl+Alt+[")), [this]() { moveChosen(-1); });
    aBlockLater = act(tr("Move one place later"), QString(), QKeySequence(QStringLiteral("Ctrl+Alt+]")), [this]() { moveChosen(1); });
    aSeqNew = act(tr("New sequence"), QString(), QKeySequence(), &MainWindow::newSequence);
    aSeqNew->setIconText(tr("＋ Sequence"));
    aSeqNew->setStatusTip(tr("A new, empty timeline in this project"));
    aSeqCopy = act(tr("Copy the sequence"), QString(), QKeySequence(), [this]() { m_project->addSequence(freeSequenceName(m_project->sequence().name), true); });
    aSeqRename = act(tr("Rename the sequence…"), QString(), QKeySequence(), [this]() { renameSequence(m_project->currentSequence()); });
    aSeqDelete = act(tr("Delete the sequence"), QString(), QKeySequence(), [this]() {
        const QString name = m_project->sequence().name;
        m_project->removeSequence(m_project->currentSequence());
        m_message->setText(tr("Deleted “%1”. Ctrl+Z brings it back.").arg(name));
    });
    aSeqPrev = act(tr("Previous sequence"), QString(), QKeySequence(QStringLiteral("Ctrl+PgUp")), [this]() { showSequence(m_project->currentSequence() - 1); });
    aSeqNext = act(tr("Next sequence"), QString(), QKeySequence(QStringLiteral("Ctrl+PgDown")), [this]() { showSequence(m_project->currentSequence() + 1); });
    aDual = act(tr("Dual deck mode"), QString(), QKeySequence(QStringLiteral("Ctrl+Alt+D")), &MainWindow::setDual);
    aDual->setCheckable(true);
    aDual->setStatusTip(tr("Two decks, one above the other, in the same time. Both are mixed into the master."));
    aAutomation = act(tr("Automation"), QString(), QKeySequence(QStringLiteral("Ctrl+Alt+A")), &MainWindow::setAutomation);
    aAutomation->setCheckable(true);
    aAutomation->setStatusTip(tr("Lets the effect settings change along the timeline: a line over the waveform, one for each setting."));
    aMasterTrack = act(tr("Master track"), QString(), QKeySequence(QStringLiteral("Ctrl+Alt+M")), &MainWindow::showMaster);
    aMasterTrack->setCheckable(true);
    aMasterTrack->setStatusTip(tr("Shows or hides the track of the master below the decks. It appears by itself while the master is automated."));
    aOtherDeck = act(tr("Edit the other deck"), QString(), QKeySequence(Qt::Key_D), [this]() { activateDeck(1 - m_project->sequence().active); });
    aToOtherDeck = act(tr("Move the blocks to the other deck"), QString(), QKeySequence(QStringLiteral("Shift+D")), [this]() { toOtherDeck(0); });
    // As in Premiere, with the same keys where the work is the same
    struct Tool { QString name, icon; Qt::Key key; QString hint; };
    const Tool tools[] = {
        {tr("Selection tool"), QStringLiteral("toolMove"), Qt::Key_V, tr("Click a block to choose it, drag it to move it, drag its ends to make it shorter or longer.")},
        {tr("Range tool"), QStringLiteral("toolRange"), Qt::Key_T, tr("Drag over the waveform to select a range. Drag the ends of a block to make it shorter or longer, and its name to move it.")},
        {tr("Everything from here on"), QStringLiteral("toolForward"), Qt::Key_A, tr("Click a block to choose it and all that follow; drag to move them together.")},
        {tr("Ripple tool"), QStringLiteral("toolRipple"), Qt::Key_B, tr("Drag the end of a block; what follows moves along.")},
        {tr("Scissors"), QStringLiteral("toolRazor"), Qt::Key_C, tr("Click where the block is to be split.")},
        {tr("Eraser"), QStringLiteral("toolErase"), Qt::Key_E, tr("Click a block to take it out; its place stays empty. With Shift, or on empty space: what follows closes up.")},
        {tr("Level tool"), QStringLiteral("toolLevel"), Qt::Key_P, tr("Drag up or down on a block to change its level.")},
        {tr("Scrub tool"), QStringLiteral("toolScrub"), Qt::Key_S, tr("Move over the waveform with the button held: you hear what you pass, forward and backward, as fast as you go.")},
        {tr("Hand"), QStringLiteral("toolHand"), Qt::Key_H, tr("Drag to scroll the waveform.")},
        {tr("Magnifier"), QStringLiteral("toolZoom"), Qt::Key_Z, tr("Click to zoom in, with Alt to zoom out; drag over a part to fill the view with it.")}};
    auto* toolGroup = new QActionGroup(this);
    for (int i = 0; i < int(std::size(tools)); ++i) {
        QAction* a = act(tools[i].name, tools[i].icon, QKeySequence(tools[i].key), [this, i]() { chooseTool(i); });
        a->setCheckable(true);
        a->setData(tools[i].icon);
        a->setStatusTip(tools[i].hint);
        toolGroup->addAction(a);
        aTools << a;
    }
    aTools[1]->setChecked(true);
    auto* placeGroup = new QActionGroup(this);
    const QString places[] = {tr("Left of the waveform"), tr("Above the waveform"), tr("Below the waveform"), tr("Floating")};
    for (int i = 0; i < int(std::size(places)); ++i) {
        QAction* a = act(places[i], QString(), QKeySequence(), [this, i]() { placeTools(ToolPalette::Place(i)); });
        a->setCheckable(true);
        placeGroup->addAction(a);
        aToolPlaces << a;
    }
    aToolTurn = act(tr("Turn the floating tools"), QString(), QKeySequence(), [this]() {
        AppSettings::setToolsUpright(!m_tools->isUpright());
        placeTools(ToolPalette::Place::Floating);
    });
    aReturn = act(tr("When stopped, return to the start"), QStringLiteral("playReturn"), QKeySequence(QStringLiteral("Shift+X")), [this](bool on) {
        AppSettings::setReturnOnStop(on);
        aReturn->setIconText(on ? tr("Return") : tr("Stay"));
        aReturn->setIcon(Icons::make(on ? QStringLiteral("playReturn") : QStringLiteral("playStay")));
        m_message->setText(on ? tr("When stopped, the cursor returns to where playback started.") : tr("When stopped, the cursor stays there and playback goes on from there."));
    });
    aReturn->setCheckable(true);
    aReturn->setChecked(AppSettings::returnOnStop());
    aReturn->setIconText(aReturn->isChecked() ? tr("Return") : tr("Stay"));
    aReturn->setIcon(Icons::make(aReturn->isChecked() ? QStringLiteral("playReturn") : QStringLiteral("playStay")));
    aCloseGaps = act(tr("Close the gaps"), QString(), QKeySequence(), &MainWindow::closeAllGaps);
    aMemo = act(tr("Memo"), QString(), QKeySequence(QStringLiteral("Ctrl+Shift+N")), &MainWindow::showMemo);
    aRenameBlock = act(tr("Rename the block"), QString(), QKeySequence(), [this]() { renameBlock(0); });
    aExportBlocks = act(tr("Export by block…"), QStringLiteral("export"), QKeySequence(QStringLiteral("Ctrl+Alt+E")), &MainWindow::exportBlocksDialog);
    aShowBlocks = act(tr("Block list"), QString(), QKeySequence(QStringLiteral("Alt+0")), [this]() {
        showSide(true);
        m_side->showBlocks();
    });
}

QMenu* MainWindow::fillBlockMenu(QMenu* menu)
{
    for (QAction* a : {aSplit, aBlockFromSel, aJoinBlocks})
        menu->addAction(a);
    menu->addSeparator();
    menu->addAction(aGroup);
    menu->addAction(aUngroup);
    menu->addAction(aBounce);
    menu->addSeparator();
    menu->addAction(aBlockEarlier);
    menu->addAction(aBlockLater);
    menu->addAction(aCloseGaps);
    menu->addAction(aRenameBlock);
    QMenu* colors = menu->addMenu(tr("Color"));
    const QStringList names = {tr("Blue"), tr("Purple"), tr("Green"), tr("Pink"), tr("Brown"), tr("Light blue"), tr("Olive"), tr("Gray")};
    for (int i = 0; i < kBlockColors; ++i)
        connect(colors->addAction(BlockPanel::swatch(i), names[i]), &QAction::triggered, this, [this, i]() { colorChosen(i); });
    menu->addSeparator();
    menu->addAction(aExportBlocks);
    return menu;
}

void MainWindow::buildMenus()
{
    QMenu* file = menuBar()->addMenu(tr("&File"));
    file->addAction(aNew);
    file->addAction(aOpen);
    m_recentMenu = file->addMenu(tr("Recent projects"));
    rebuildRecent();
    file->addSeparator();
    file->addAction(aSave);
    file->addAction(aSaveAs);
    file->addSeparator();
    file->addAction(aImport);
    file->addAction(aExport);
    file->addAction(aExportBlocks);
    file->addSeparator();
    file->addAction(aQuit);

    QMenu* edit = menuBar()->addMenu(tr("&Edit"));
    edit->addAction(aUndo);
    edit->addAction(aRedo);
    edit->addSeparator();
    edit->addAction(aCut);
    edit->addAction(aCopy);
    edit->addAction(aPaste);
    edit->addAction(aDelete);
    edit->addAction(aSilence);
    edit->addAction(aTrim);
    edit->addAction(aSplit);
    edit->addSeparator();
    edit->addAction(aUndeclick);
    edit->addAction(aDuplicate);
    edit->addSeparator();
    edit->addAction(aSelAll);
    edit->addAction(aSelNone);
    edit->addAction(aSelClip);
    edit->addAction(aInPoint);
    edit->addAction(aOutPoint);
    edit->addAction(aSelToStart);
    edit->addAction(aSelToEnd);
    QMenu* ext = edit->addMenu(tr("Extend the selection"));
    for (QAction* a : {aExtLeft, aExtRight, aExtPrevCut, aExtNextCut})
        ext->addAction(a);
    edit->addSeparator();
    edit->addAction(aAddMarker);

    QMenu* blocks = menuBar()->addMenu(tr("&Blocks"));
    fillBlockMenu(blocks);
    blocks->addSeparator();
    blocks->addAction(aShowBlocks);

    QMenu* view = menuBar()->addMenu(tr("&View"));
    view->addAction(aZoomIn);
    view->addAction(aZoomOut);
    view->addAction(aZoomFit);
    view->addAction(aZoomSel);
    view->addSeparator();
    view->addAction(aTaller);
    view->addAction(aShorter);
    view->addAction(aVFit);
    view->addAction(aVReset);
    view->addSeparator();
    view->addAction(aPageLeft);
    view->addAction(aPageRight);
    view->addSeparator();
    view->addAction(aMeterReset);
    view->addSeparator();
    view->addAction(aSidePanel);
    view->addAction(aShowMarkers);
    view->addAction(aShowMedia);
    view->addAction(aShowBlocks);
    view->addSeparator();
    QMenu* look = view->addMenu(tr("Look"));
    auto* lookGroup = new QActionGroup(this);
    const QStringList names = {tr("Same as Windows"), tr("Dark"), tr("Light")};
    for (int i = 0; i < 3; ++i) {
        QAction* a = look->addAction(names[i]);
        a->setCheckable(true);
        a->setChecked(int(AppSettings::theme()) == i);
        lookGroup->addAction(a);
        connect(a, &QAction::triggered, this, [i]() {
            AppSettings::setTheme(Theme::Mode(i));
            Theme::apply(*qApp, Theme::Mode(i));
        });
        aThemes << a;
    }

    QMenu* seq = menuBar()->addMenu(tr("&Sequence"));
    seq->addActions({aSeqNew, aSeqCopy, aSeqRename, aSeqDelete});
    seq->addSeparator();
    seq->addActions({aSeqPrev, aSeqNext});
    seq->addSeparator();
    seq->addActions({aDual, aOtherDeck, aToOtherDeck});
    seq->addSeparator();
    seq->addAction(aMasterTrack);
    seq->addAction(aAutomation);

    QMenu* play = menuBar()->addMenu(tr("&Playback"));
    play->addAction(aPlay);
    play->addAction(aPlayFrom);
    play->addAction(aPlayToEnd);
    play->addAction(aPlayAround);
    play->addAction(aLoop);
    play->addAction(aReturn);
    play->addSeparator();
    for (QAction* a : {aShuttleBack, aShuttleStop, aShuttleFwd})
        play->addAction(a);
    for (const int way : {1, -1}) {
        QMenu* speeds = play->addMenu(way > 0 ? tr("Play faster") : tr("Play backward"));
        for (const int s : kShuttleSpeeds)
            if (way < 0 || s > 1)
                speeds->addAction(tr("× %1").arg(s), this, [this, s, way]() { playAtSpeed(s * way); });
    }
    play->addSeparator();
    play->addAction(aHome);
    play->addAction(aEnd);
    play->addAction(aSelStart);
    play->addAction(aSelEnd);
    QMenu* move = play->addMenu(tr("Move"));
    for (QAction* a : {aLeft, aRight, aLeftFine, aRightFine, aPrevEdge, aNextEdge, aPrevCut, aNextCut})
        move->addAction(a);
    play->addSeparator();
    play->addAction(aPrevMarker);
    play->addAction(aNextMarker);

    QMenu* ch = menuBar()->addMenu(tr("&Channels"));
    ch->addAction(aStereo);
    ch->addAction(aMonoMix);
    ch->addAction(aMonoL);
    ch->addAction(aMonoR);
    ch->addAction(aToggleMono);
    ch->addSeparator();
    ch->addAction(aInvL);
    ch->addAction(aInvR);
    ch->addAction(aInvM);
    ch->addSeparator();
    ch->addAction(aTone);
    ch->addSeparator();
    ch->addAction(aExportSplit);
    ch->addSeparator();
    QMenu* bits = ch->addMenu(tr("Bit depth for export"));
    auto* bitsGroup = new QActionGroup(this);
    for (int f = 0; f < 4; ++f) {
        QAction* a = bits->addAction(sampleFormatName(SampleFormat(f)));
        a->setCheckable(true);
        bitsGroup->addAction(a);
        connect(a, &QAction::triggered, this, [this, f]() { m_project->setSampleFormat(SampleFormat(f)); });
        aBits << a;
    }

    // What changes the sound of the waveform itself
    QMenu* proc = menuBar()->addMenu(tr("P&rocessing"));
    proc->addAction(aFadeIn);
    proc->addAction(aFadeOut);
    proc->addAction(aXfade);
    proc->addAction(aNoFades);
    proc->addSeparator();
    proc->addAction(aGain);
    proc->addAction(aNormalize);
    proc->addAction(aNormalizeAvg);
    proc->addSeparator();
    proc->addAction(aTimeShift);
    proc->addAction(aRestore);
    proc->addSeparator();
    proc->addAction(aRemoveDc);
    proc->addAction(aDeclick);

    QMenu* fx = menuBar()->addMenu(tr("E&ffects"));
    for (QAction* a : aTabs)
        fx->addAction(a);
    fx->addSeparator();
    fx->addAction(aBypass);
    fx->addSeparator();
    fx->addAction(aLearnSel);
    fx->addAction(aLearnAuto);
    fx->addSeparator();
    QMenu* presets = fx->addMenu(tr("Use a preset"));
    connect(presets, &QMenu::aboutToShow, this, [this, presets]() { m_effects->presets()->fillMenu(presets); });
    connect(fx->addAction(tr("Save the effect settings as a preset…")), &QAction::triggered, this, [this]() { m_effects->presets()->saveDialog(); });

    QMenu* tools = menuBar()->addMenu(tr("&Tools"));
    for (QAction* a : aTools)
        tools->addAction(a);
    tools->addSeparator();
    fillToolPlaces(tools->addMenu(tr("Place of the tools")));
    tools->addSeparator();
    tools->addAction(aSettings);

    QMenu* window = menuBar()->addMenu(tr("&Window"));
    window->addAction(aMemo);

    QMenu* help = menuBar()->addMenu(tr("&Help"));
    help->addAction(aHelpStart);
    connect(help->addAction(tr("User manual (PDF)")), &QAction::triggered, this, [this]() {
        QString lang = qApp->property("tc_lang").toString();
        if (lang != QLatin1String("ja"))
            lang = QStringLiteral("en");
        const QString pdf = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("manual/Tapecut-Manual-%1.pdf").arg(lang));
        if (QFileInfo::exists(pdf))
            QDesktopServices::openUrl(QUrl::fromLocalFile(pdf));
        else
            QDesktopServices::openUrl(QUrl(lang == QLatin1String("ja") ? QStringLiteral("https://apps.fhs.co.jp/tapecut/")
                                                                       : QStringLiteral("https://apps.fhs.co.jp/tapecut/en/")));
    });
    QMenu* how = help->addMenu(tr("How to use"));
    for (const char* t : {"editing", "tools", "decks", "automation", "join", "markers", "media", "meters", "channels", "noise", "gate", "eq", "deesser", "comp", "limiter", "export"}) {
        const QString topic = QString::fromLatin1(t);
        connect(how->addAction(helpTitle(topic)), &QAction::triggered, this, [this, topic]() { showHelp(this, topic); });
    }
    help->addAction(aShortcuts);
    help->addSeparator();
    help->addAction(aAbout);
}

void MainWindow::buildToolbar(QWidget* host)
{
    auto* lay = new QHBoxLayout(host);
    lay->setContentsMargins(8, 5, 8, 5);
    lay->setSpacing(3);
    const auto btn = [host, lay](QAction* a, bool text = false) {
        auto* b = new QToolButton(host);
        b->setDefaultAction(a);
        b->setIconSize(QSize(18, 18));
        b->setToolButtonStyle(text ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
        b->setProperty("kind", QStringLiteral("flat"));
        b->setToolTip(a->text().remove(QLatin1Char('&')) + (a->shortcut().isEmpty() ? QString() : QStringLiteral("  (%1)").arg(a->shortcut().toString(QKeySequence::NativeText))));
        lay->addWidget(b);
        return b;
    };
    const auto sep = [host, lay]() {
        auto* s = new QWidget(host);
        s->setFixedSize(1, 22);
        s->setStyleSheet(QStringLiteral("background: palette(mid);"));
        lay->addSpacing(5);
        lay->addWidget(s);
        lay->addSpacing(5);
    };
    // A plain button (not a lit switch): it shows or hides the panel on the left.
    m_sideBtn = new QToolButton(host);
    m_sideBtn->setIcon(Icons::make(QStringLiteral("sidePanel")));
    m_sideBtn->setIconSize(QSize(18, 18));
    m_sideBtn->setProperty("kind", QStringLiteral("flat"));
    m_sideBtn->setToolTip(aSidePanel->text() + QStringLiteral("  (%1)").arg(aSidePanel->shortcut().toString(QKeySequence::NativeText)));
    connect(m_sideBtn, &QToolButton::clicked, this, [this]() { showSide(m_side->isFolded()); });
    lay->addWidget(m_sideBtn);
    sep();
    btn(aNew);
    btn(aOpen);
    btn(aSave);
    sep();
    btn(aImport, true);
    btn(aExport, true);
    sep();
    btn(aUndo);
    btn(aRedo);
    sep();
    btn(aCut);
    btn(aCopy);
    btn(aPaste);
    btn(aDelete);
    btn(aSplit);
    sep();
    btn(aFadeIn, true);
    btn(aFadeOut, true);
    sep();
    lay->addWidget(Theme::makeLabel(tr("At a cut"), "muted", host));
    m_joinMode = new QComboBox(host);
    m_joinMode->addItems({tr("Hard cut"), tr("Crossfade"), tr("Fade out / in")});
    m_joinMode->setCurrentIndex(int(AppSettings::joinMode()));
    m_joinMode->setToolTip(tr("What is done at the join when a range is deleted or pasted"));
    m_joinMs = new QDoubleSpinBox(host);
    m_joinMs->setRange(0, 5000);
    m_joinMs->setDecimals(0);
    m_joinMs->setSuffix(QStringLiteral(" ms"));
    m_joinMs->setValue(AppSettings::joinMs());
    m_joinMs->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_joinMs->setFixedWidth(70);
    lay->addWidget(m_joinMode);
    lay->addWidget(m_joinMs);
    connect(m_joinMode, &QComboBox::currentIndexChanged, this, [this](int i) {
        AppSettings::setJoinMode(JoinMode(i));
        m_joinMs->setEnabled(i != 0);
    });
    connect(m_joinMs, &QDoubleSpinBox::valueChanged, this, [](double v) { AppSettings::setJoinMs(v); });
    m_joinMs->setEnabled(m_joinMode->currentIndex() != 0);
    lay->addWidget(new HelpButton(QStringLiteral("join"), host));
    lay->addStretch();
    btn(aAddMarker, true);
    sep();
    btn(aSettings);
}

void MainWindow::buildTools()
{
    m_tools = new ToolPalette(aTools, m_toolStrip);
    m_toolGhost = new PlaceGhost(this);
    connect(m_tools, &ToolPalette::dragged, this, [this](const QPoint& topLeft, const QPoint& mouse) {
        QRect where;
        const auto place = toolPlaceAt(mouse, &where);
        if (place == ToolPalette::Place::Floating)
            where = QRect(topLeft, m_tools->size());
        if (m_tools->isWindow())
            m_tools->move(topLeft);
        // Floating they are seen themselves; the ghost shows where they would be docked
        m_toolGhost->setGeometry(where);
        m_toolGhost->setVisible(place != ToolPalette::Place::Floating || !m_tools->isWindow());
    });
    connect(m_tools, &ToolPalette::dropped, this, [this](const QPoint& topLeft, const QPoint& mouse) {
        m_toolGhost->hide();
        QRect where;
        placeTools(toolPlaceAt(mouse, &where), &topLeft);
    });
    connect(m_tools, &ToolPalette::dragCancelled, m_toolGhost, &QWidget::hide);
    connect(m_tools, &ToolPalette::menuRequested, this, [this](const QPoint& at) {
        QMenu menu(this);
        fillToolPlaces(&menu);
        menu.exec(at);
    });
    placeTools(ToolPalette::Place(AppSettings::toolPlace()));
}

void MainWindow::fillToolPlaces(QMenu* menu)
{
    menu->addActions(aToolPlaces);
    menu->addSeparator();
    menu->addAction(aToolTurn);
}

// Which place the mouse points at, and the rectangle the tools would take there
ToolPalette::Place MainWindow::toolPlaceAt(const QPoint& mouse, QRect* where) const
{
    using Place = ToolPalette::Place;
    const QRect wave(m_waveBox->mapToGlobal(QPoint(0, 0)), m_waveBox->size()), all(m_split->mapToGlobal(QPoint(0, 0)), m_split->size());
    const QSize flat = m_tools->sizeWhen(false), upright = m_tools->sizeWhen(true);
    const bool strip = m_toolStrip->isVisible();
    const int left = strip ? m_toolStrip->mapToGlobal(QPoint(0, 0)).x() : all.left();
    if (mouse.y() >= all.top() && mouse.y() <= all.bottom() && mouse.x() >= left - 12 && mouse.x() < left + upright.width() + 8) {
        *where = QRect(QPoint(left, all.top()), QSize(upright.width(), all.height()));
        return Place::Left;
    }
    if (mouse.x() >= wave.left() && mouse.x() <= wave.right()) {
        if (mouse.y() >= wave.top() - 12 && mouse.y() < wave.top() + flat.height()) {
            *where = QRect(wave.topLeft(), QSize(wave.width(), flat.height()));
            return Place::Top;
        }
        if (mouse.y() > wave.bottom() - flat.height() && mouse.y() <= wave.bottom() + 12) {
            *where = QRect(QPoint(wave.left(), wave.bottom() - flat.height() + 1), QSize(wave.width(), flat.height()));
            return Place::Bottom;
        }
    }
    return Place::Floating;
}

void MainWindow::placeTools(ToolPalette::Place place, const QPoint* at)
{
    using Place = ToolPalette::Place;
    const bool floating = place == Place::Floating;
    const bool stays = floating && m_tools->isWindow();
    // Dragged out, they keep the shape they had
    if (floating && !stays && at)
        AppSettings::setToolsUpright(m_tools->isUpright());
    if (!stays) {
        m_toolStrip->layout()->removeWidget(m_tools);
        m_waveLay->removeWidget(m_tools);
    }
    m_tools->setUpright(floating ? AppSettings::toolsUpright() : place == Place::Left);
    m_toolStrip->setVisible(place == Place::Left);
    if (place == Place::Left)
        static_cast<QVBoxLayout*>(m_toolStrip->layout())->insertWidget(0, m_tools);
    else if (place == Place::Top)
        m_waveLay->insertWidget(1, m_tools, 0, Qt::AlignLeft);
    else if (place == Place::Bottom)
        m_waveLay->addWidget(m_tools, 0, Qt::AlignLeft);
    if (floating) {
        if (!stays) {
            // Never takes the keyboard: the shortcuts go on working
            m_tools->setParent(this, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
            m_tools->setAttribute(Qt::WA_ShowWithoutActivating);
        }
        QPoint to = at ? *at : stays ? m_tools->pos() : AppSettings::toolsAt();
        // Not placed yet, or on a screen that is gone: over the waveform
        const QRect box(to, m_tools->size());
        QScreen* screen = QGuiApplication::screenAt(box.center());
        if (to.isNull() || !screen) {
            to = m_waveBox->mapToGlobal(QPoint(24, 40));
            screen = this->screen();
        }
        const QRect free = screen->availableGeometry();
        to.setX(std::clamp(to.x(), free.left(), std::max(free.left(), free.right() + 1 - m_tools->width())));
        to.setY(std::clamp(to.y(), free.top(), std::max(free.top(), free.bottom() + 1 - m_tools->height())));
        m_tools->move(to);
        if (isVisible())
            AppSettings::setToolsAt(to);
    }
    if (!floating || isVisible())
        m_tools->show();
    AppSettings::setToolPlace(int(place));
    aToolPlaces[int(place)]->setChecked(true);
    aToolTurn->setEnabled(floating);
}

void MainWindow::showEvent(QShowEvent* e)
{
    QMainWindow::showEvent(e);
    if (m_tools->isWindow() && !m_tools->isVisible()) // now it is known where the waveform is
        QTimer::singleShot(0, this, [this]() {
            if (isVisible() && m_tools->isWindow())
                placeTools(ToolPalette::Place::Floating);
        });
}

void MainWindow::chooseTool(int tool)
{
    aTools[tool]->setChecked(true);
    for (WaveformView* v : allViews())
        v->setTool(WaveformView::Tool(tool));
    m_message->setText(aTools[tool]->text() + tr(": ") + aTools[tool]->statusTip());
}

void MainWindow::showGap()
{
    int left = 0, right = 0;
    const bool gap = besideGap(m_project->clips(), m_wave->selStart(), m_wave->selEnd(), &left, &right);
    m_side->blocks()->setGap(left, right, gap ? m_wave->selEnd() - m_wave->selStart() : 0);
}

void MainWindow::buildTransport(QWidget* host)
{
    auto* lay = new QHBoxLayout(host);
    lay->setContentsMargins(8, 5, 8, 5);
    lay->setSpacing(3);
    const auto btn = [host, lay](QAction* a) {
        auto* b = new QToolButton(host);
        b->setDefaultAction(a);
        b->setIconSize(QSize(20, 20));
        b->setProperty("kind", QStringLiteral("transport"));
        b->setToolTip(a->text() + QStringLiteral("  (%1)").arg(a->shortcut().toString(QKeySequence::NativeText)));
        lay->addWidget(b);
        return b;
    };
    btn(aHome);
    btn(aShuttleBack);
    m_playBtn = btn(aPlay);
    btn(aShuttleFwd);
    btn(aEnd);
    m_loopBtn = btn(aLoop);
    lay->addSpacing(6);
    m_time = Theme::makeLabel(QStringLiteral("0:00.000"), "time", host);
    m_time->setMinimumWidth(180);
    m_time->setAlignment(Qt::AlignCenter);
    m_time->setToolTip(tr("Position: the cursor, or what is heard while playing"));
    lay->addWidget(m_time);
    auto* mode = btn(aReturn);
    mode->setProperty("kind", QStringLiteral("playMode"));
    mode->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    int widest = 0;
    for (const QString& text : {tr("Return"), tr("Stay")})
        widest = std::max(widest, mode->fontMetrics().horizontalAdvance(text));
    mode->setMinimumWidth(widest + 52);
    mode->setToolTip(tr("What a stop does (Shift+X).\nReturn: the cursor goes back to where it was; playback starts from there again.\nStay: the cursor stops where the sound stopped; playback goes on from there."));
    m_remain = Theme::makeLabel(QString(), "remain", host);
    m_remain->setMinimumWidth(170);
    m_remain->setAlignment(Qt::AlignCenter);
    m_remain->setToolTip(tr("Time left from the position to the end of the program"));
    lay->addWidget(m_remain);
    lay->addSpacing(6);
    m_selInfo = Theme::makeLabel(QString(), "value", host);
    lay->addWidget(m_selInfo, 1);
    m_format = Theme::makeLabel(QString(), "format", host);
    m_format->setToolTip(tr("Project format (sample rate · bit depth for export · channels)"));
    // Zoom: time (across) and level (up and down), side by side in one row of equal buttons
    const auto zoomBtn = [host, lay](QAction* a) {
        auto* b = new QToolButton(host);
        b->setDefaultAction(a);
        b->setIconSize(QSize(20, 20));
        b->setFixedSize(30, 30);
        b->setFocusPolicy(Qt::NoFocus);
        b->setToolTip(a->text() + QStringLiteral("  (%1)").arg(a->shortcut().toString(QKeySequence::NativeText)));
        lay->addWidget(b);
    };
    lay->addWidget(Theme::makeLabel(tr("Time"), "muted", host));
    for (QAction* a : {aZoomIn, aZoomOut, aZoomSel, aZoomFit})
        zoomBtn(a);
    lay->addSpacing(6);
    lay->addWidget(Theme::makeLabel(tr("Level"), "muted", host));
    for (QAction* a : {aTaller, aShorter, aVFit})
        zoomBtn(a);
    m_vzoomBtn = new QToolButton(host);
    m_vzoomBtn->setProperty("kind", QStringLiteral("vzoom"));
    m_vzoomBtn->setToolTip(tr("Vertical zoom. Click to go back to full scale (Ctrl+7)."));
    m_vzoomBtn->setFocusPolicy(Qt::NoFocus);
    m_vzoomBtn->setMinimumWidth(116);
    connect(m_vzoomBtn, &QToolButton::clicked, aVReset, &QAction::trigger);
    lay->addWidget(m_vzoomBtn);
    showVerticalZoom(1.0);
    lay->addSpacing(6);
    lay->addWidget(m_format);
    lay->addWidget(new HelpButton(QStringLiteral("editing"), host));
}

// ---------------------------------------------------------------- state

void MainWindow::updateTitle()
{
    const QString name = m_project->path().isEmpty() ? tr("Untitled") : QFileInfo(m_project->path()).fileName();
    setWindowTitle(QStringLiteral("%1%2 — Tapecut").arg(name, m_project->isModified() ? QStringLiteral(" *") : QString()));
}

void MainWindow::updateFormatLabel()
{
    m_format->setText(formatSummary(m_project->rate(), m_project->sampleFormat(), m_project->channels()));
    m_meters->setChannels(m_project->channels());
    for (int i = 0; i < aBits.size(); ++i)
        aBits[i]->setChecked(int(m_project->sampleFormat()) == i);
}

void MainWindow::updateActions()
{
    const bool any = m_project->length() > 0;
    const bool sel = m_wave->hasSelection();
    const bool nothing = m_wave->hasRange() && !sel; // a range where no sound is: not a reason to change everything
    aUndo->setEnabled(m_project->undoStack()->canUndo());
    aRedo->setEnabled(m_project->undoStack()->canRedo());
    aUndo->setText(m_project->undoStack()->canUndo() ? tr("Undo %1").arg(m_project->undoStack()->undoText()) : tr("Undo"));
    aRedo->setText(m_project->undoStack()->canRedo() ? tr("Redo %1").arg(m_project->undoStack()->redoText()) : tr("Redo"));
    for (QAction* a : {aCut, aCopy, aDelete, aSilence, aTrim, aZoomSel, aLearnSel, aNoFades, aDuplicate})
        a->setEnabled(sel);
    aPaste->setEnabled(!m_clipboard.empty());
    if (aAutomation->isChecked() && m_autoBar->point() >= 0)
        aDelete->setEnabled(true);
    aBlockFromSel->setEnabled(sel);
    for (QAction* a : {aGroup, aUngroup, aBounce, aBlockEarlier, aBlockLater, aRenameBlock, aExportBlocks})
        a->setEnabled(any);
    aJoinBlocks->setEnabled(m_chosen.size() > 1);
    const int count = int(m_project->sequences().size()), shown = m_project->currentSequence();
    const Sequence& seq = m_project->sequence();
    for (QAction* a : {aSeqNew, aSeqCopy, aSeqRename, aDual, aAutomation})
        a->setEnabled(m_formatConfirmed); // they belong to a project
    aSeqDelete->setEnabled(count > 1);
    aSeqPrev->setEnabled(shown > 0);
    aSeqNext->setEnabled(shown + 1 < count);
    aDual->setChecked(seq.dual);
    aMasterTrack->setEnabled(seq.dual);
    aOtherDeck->setEnabled(seq.dual);
    aToOtherDeck->setEnabled(seq.dual && !m_chosen.empty());
    aCloseGaps->setEnabled(std::any_of(m_project->clips().begin(), m_project->clips().end(), [](const Clip& c) { return c.block == kGapBlock; }));
    aMemo->setEnabled(m_formatConfirmed); // it belongs to a project
    for (QAction* a : {aSplit, aFadeIn, aFadeOut, aXfade, aGain, aNormalize, aNormalizeAvg, aExport, aPlay, aZoomFit, aSelAll, aLearnAuto, aRemoveDc, aDeclick, aTimeShift, aRestore, aExportSplit})
        a->setEnabled(any);
    for (QAction* a : {aFadeIn, aFadeOut, aXfade, aGain, aNormalize, aNormalizeAvg, aRemoveDc, aDeclick, aTimeShift, aRestore})
        a->setEnabled(any && !nothing);
    aUndeclick->setEnabled(any && m_project->repairs());
    aSave->setEnabled(m_formatConfirmed);
    aSaveAs->setEnabled(m_formatConfirmed);
    const ChainParams p = *m_project->playParams();
    aStereo->setChecked(p.outChannels == 2);
    aMonoMix->setChecked(p.outChannels == 1 && p.monoMode == MonoMode::Mix);
    aMonoL->setChecked(p.outChannels == 1 && p.monoMode == MonoMode::Left);
    aMonoR->setChecked(p.outChannels == 1 && p.monoMode == MonoMode::Right);
    aInvL->setChecked(p.invertL); // of the last chain
    aInvR->setChecked(p.invertR);
    aInvM->setChecked(p.invertMono);
    aInvM->setEnabled(p.outChannels == 1);
}

void MainWindow::updateTimes()
{
    const int rate = m_project->rate();
    const int64_t t = m_player->isPlaying() ? m_player->position() : m_wave->cursor();
    m_time->setText(timeText(t, rate));
    m_remain->setText(tr("Left %1").arg(timeText(std::max<int64_t>(0, m_project->length() - t), rate)));
    if (m_wave->hasRange())
        m_selInfo->setText(tr("Selection %3\n%1 – %2").arg(timeText(m_wave->selStart(), rate), timeText(m_wave->selEnd(), rate),
                                                                timeText(m_wave->selEnd() - m_wave->selStart(), rate)));
    else
        m_selInfo->setText(tr("Length %1").arg(timeText(m_project->length(), rate)));
}

void MainWindow::showWork()
{
    const auto show = [](const char* key, bool on, const QString& text, int perMille) {
        if (on)
            Busy::set(QLatin1String(key), text, perMille);
        else
            Busy::clear(QLatin1String(key));
    };
    const int master = m_masterSound->progress();
    show("master", master >= 0, tr("Working out the sound of the master…"), master);
    show("reading", m_player->isReading(), tr("Reading the audio…"), -1);
}

void MainWindow::tick()
{
    showWork();
    if (std::none_of(std::begin(m_waves), std::end(m_waves), [](const WaveformView* v) { return v->rulerHeld(); }))
        m_player->setHold(false);
    m_project->setFxTime(m_player->isPlaying() ? m_player->position() : m_wave->cursor(), m_player->isPlaying());
    m_effects->followTime();
    m_effects->showSpectrum(m_player->isPlaying() ? &m_player->spectrumTap() : m_stepPlayer->isPlaying() ? &m_stepPlayer->spectrumTap() : nullptr);
    if (m_player->isPlaying()) {
        const int64_t pos = m_player->position();
        showPlayhead(pos);
        if (m_player->analyzer())
            m_meters->feed(m_player->analyzer()->take());
        feedDecks(m_player);
        m_effects->setGainReduction(m_player->gateReductionDb(), m_player->compReductionDb(), m_player->limReductionDb(), !m_bypass,
                                    m_player->deEssReductionDb(), m_player->ditherSilenced());
        updateTimes();
        m_side->markers()->setPosition(pos);
        m_side->blocks()->setPosition(pos);
    } else {
        m_side->markers()->setPosition(m_wave->cursor());
        m_side->blocks()->setPosition(m_wave->cursor());
        if (m_stepPlayer->isPlaying() && m_stepPlayer->analyzer()) {
            m_meters->feed(m_stepPlayer->analyzer()->take());
            feedDecks(m_stepPlayer);
        } else {
            m_meters->idle();
            for (DeckHead* h : m_heads)
                h->idle();
        }
        m_effects->setGainReduction(0, 0, 0, false);
    }
}

void MainWindow::retheme()
{
    // Icons are drawn in the colours of the look.
    const std::vector<std::pair<QAction*, const char*>> icons = {
        {aNew, "newProject"}, {aOpen, "open"}, {aSave, "save"}, {aImport, "import"}, {aExport, "export"}, {aUndo, "undo"},
        {aRedo, "redo"}, {aCut, "cut"}, {aCopy, "copy"}, {aPaste, "paste"}, {aDelete, "delete"}, {aSplit, "split"},
        {aFadeIn, "fadeIn"}, {aFadeOut, "fadeOut"}, {aZoomIn, "zoomIn"}, {aZoomOut, "zoomOut"}, {aZoomFit, "zoomFit"},
        {aZoomSel, "zoomSel"}, {aTaller, "vzoomIn"}, {aShorter, "vzoomOut"}, {aVFit, "vzoomFit"}, {aHome, "start"}, {aEnd, "end"}, {aLoop, "loop"}, {aSettings, "settings"}, {aLearnSel, "learn"}, {aAddMarker, "marker"}, {aDeclick, "peak"}, {aTimeShift, "timeShift"}, {aRestore, "restore"}, {aExportSplit, "export"}, {aExportBlocks, "export"},
        {aMonoMix, "mono"}};
    for (const auto& [a, n] : icons)
        a->setIcon(Icons::make(QString::fromLatin1(n)));
    for (QAction* a : aTools)
        a->setIcon(Icons::make(a->data().toString()));
    aReturn->setIcon(Icons::make(aReturn->isChecked() ? QStringLiteral("playReturn") : QStringLiteral("playStay")));
    if (m_sideBtn)
        m_sideBtn->setIcon(Icons::make(QStringLiteral("sidePanel")));
    aPlay->setIcon(Icons::make(m_player->isPlaying() ? QStringLiteral("stop") : QStringLiteral("play")));
    for (int i = 0; i < aThemes.size(); ++i)
        aThemes[i]->setChecked(int(AppSettings::theme()) == i);
}

void MainWindow::feedDecks(Player* from)
{
    float peaks[3][2][2];
    from->takeDeckPeaks(peaks);
    for (int k = 0; k < 3; ++k)
        m_heads[k]->feed(peaks[k]);
}

void MainWindow::lookAt(WaveformView* v) { m_overview->setView(v); }

void MainWindow::showPlayhead(int64_t t)
{
    for (WaveformView* v : allViews())
        v->setPlayhead(t);
    m_overview->setPlayhead(t);
}

} // namespace tc
