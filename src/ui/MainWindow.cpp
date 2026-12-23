// SPDX-License-Identifier: GPL-3.0-only
#include "MainWindow.h"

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
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QProgressDialog>
#include <QScrollBar>
#include <QSettings>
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
        connect(view, &WaveformView::viewChanged, this, qOverload<>(&QWidget::update));
        connect(view, &WaveformView::selectionChanged, this, qOverload<>(&QWidget::update));
        connect(Theme::Notifier::instance(), &Theme::Notifier::changed, this, qOverload<>(&QWidget::update));
    }
    void setPlayhead(int64_t t) { if (t != m_playhead) { m_playhead = t; update(); } }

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
            m_cols = computeColumns(*m_project->plan(), m_project->params(), 0, fpp(), width());
            m_valid = true;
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

// ---------------------------------------------------------------- construction

MainWindow::MainWindow()
{
    m_project = new Project(this);
    m_player = new Player(this);
    m_project->setCrossfadeShape(AppSettings::crossfadeShape());
    setAcceptDrops(true);
    buildActions();

    auto* central = new QWidget(this);
    auto* root = new QHBoxLayout(central);
    root->setContentsMargins(8, 6, 8, 6);
    root->setSpacing(8);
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

    m_split = new QSplitter(Qt::Vertical, left);
    auto* waveBox = Theme::makePanel(m_split);
    auto* wl = new QVBoxLayout(waveBox);
    wl->setContentsMargins(6, 6, 6, 6);
    wl->setSpacing(4);
    m_wave = new WaveformView(m_project, waveBox);
    m_overview = new OverviewBar(m_project, m_wave, waveBox);
    m_hscroll = new QScrollBar(Qt::Horizontal, waveBox);
    wl->addWidget(m_overview);
    wl->addWidget(m_wave, 1);
    wl->addWidget(m_hscroll);
    m_effects = new EffectsPanel(m_project, m_split);
    m_split->addWidget(waveBox);
    m_split->addWidget(m_effects);
    m_split->setStretchFactor(0, 3);
    m_split->setStretchFactor(1, 2);
    m_split->setChildrenCollapsible(false);
    leftLay->addWidget(m_split, 1);
    root->addWidget(left, 1);

    auto* meterBox = Theme::makePanel(central);
    auto* ml = new QVBoxLayout(meterBox);
    ml->setContentsMargins(4, 6, 4, 6);
    auto* meterTag = Theme::makeLabel(tr("OUTPUT"), "deckTag", meterBox);
    ml->addWidget(meterTag, 0, Qt::AlignHCenter);
    m_meters = new MeterPanel(meterBox);
    ml->addWidget(m_meters, 1);
    meterBox->setFixedWidth(360);
    root->addWidget(meterBox);
    m_side = new SidePanel(m_project, central);
    m_side->setFixedWidth(310);
    root->addWidget(m_side);
    setCentralWidget(central);

    m_message = new QLabel(this);
    statusBar()->addWidget(m_message, 1);

    buildMenus();

    // Wiring
    connect(m_project, &Project::changed, this, [this]() {
        m_player->setPlan(m_project->plan());
        m_player->setParams(playerParams());
        m_wave->setSelection(std::min(m_wave->selStart(), m_project->length()), std::min(m_wave->selEnd(), m_project->length()));
        updateActions();
        updateTimes();
        updateTitle();
    });
    connect(m_project, &Project::formatChanged, this, &MainWindow::updateFormatLabel);
    connect(m_project, &Project::modifiedChanged, this, &MainWindow::updateTitle);
    connect(m_project->undoStack(), &QUndoStack::indexChanged, this, &MainWindow::updateActions);
    connect(m_wave, &WaveformView::selectionChanged, this, [this]() { updateTimes(); updateActions(); });
    connect(m_wave, &WaveformView::cursorMoved, this, [this]() { updateTimes(); });
    connect(m_wave, &WaveformView::seekRequested, this, &MainWindow::seek);
    connect(m_wave, &WaveformView::contextMenuAt, this, &MainWindow::contextMenu);
    connect(m_wave, &WaveformView::message, this, [this](const QString& t) { m_message->setText(t); });
    connect(m_effects, &EffectsPanel::learnNoiseRequested, this, &MainWindow::learnNoise);
    connect(m_effects, &EffectsPanel::dcMeasureRequested, this, &MainWindow::measureDc);
    connect(m_effects, &EffectsPanel::message, this, [this](const QString& t) { m_message->setText(t); });
    connect(m_player, &Player::finished, this, &MainWindow::onPlayerFinished);
    connect(m_meters, &MeterPanel::resetLoudness, this, [this]() {
        if (m_player->analyzer()) m_player->analyzer()->resetIntegrated();
    });
    connect(m_wave, &WaveformView::verticalZoomChanged, this, &MainWindow::showVerticalZoom);
    connect(m_wave, &WaveformView::viewChanged, this, [this]() {
        m_updatingScroll = true;
        const double fpp = m_wave->framesPerPixel();
        const int total = int(std::min<double>(2e9, m_project->length() / fpp));
        const int page = m_wave->width();
        m_hscroll->setRange(0, std::max(0, total - page * 3 / 4));
        m_hscroll->setPageStep(page);
        m_hscroll->setSingleStep(std::max(1, page / 20));
        m_hscroll->setValue(int(m_wave->viewStart() / fpp));
        m_updatingScroll = false;
    });
    connect(m_hscroll, &QScrollBar::valueChanged, this, [this](int v) {
        if (!m_updatingScroll)
            m_wave->setView(v * m_wave->framesPerPixel(), m_wave->framesPerPixel());
    });
    connect(Theme::Notifier::instance(), &Theme::Notifier::changed, this, &MainWindow::retheme);

    // Markers and media
    connect(m_wave, &WaveformView::markerRenameRequested, this, [this](int i) {
        showSide(true);
        m_side->showMarkers();
        m_side->markers()->renameMarker(i);
    });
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
    connect(m_side->media(), &MediaPanel::importRequested, this, [this](const QStringList& paths) { importFiles(paths); });
    connect(m_side->media(), &MediaPanel::previewStarted, this, &MainWindow::stopPlay);
    showSide(QSettings().value(QStringLiteral("side/visible"), true).toBool());

    m_timer.setInterval(33);
    connect(&m_timer, &QTimer::timeout, this, &MainWindow::tick);
    m_timer.start();

    QSettings s;
    restoreGeometry(s.value("window/geometry").toByteArray());
    if (!m_split->restoreState(s.value("window/split").toByteArray()))
        m_split->setSizes({400, 460});
    if (!s.contains("window/geometry"))
        resize(1400, 880);
    m_wave->setFollow(AppSettings::followPlayhead());
    m_project->setFormat(48000, SampleFormat::Int24, 2);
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
    aOpen = act(tr("Open project…"), QStringLiteral("open"), QKeySequence::Open, &MainWindow::open);
    aSave = act(tr("Save project"), QStringLiteral("save"), QKeySequence::Save, [this]() { save(); });
    aSaveAs = act(tr("Save project as…"), QString(), QKeySequence(QStringLiteral("Ctrl+Shift+S")), [this]() { saveAs(); });
    aImport = act(tr("Import audio…"), QStringLiteral("import"), QKeySequence(QStringLiteral("Ctrl+I")), &MainWindow::importDialog);
    aExport = act(tr("Export…"), QStringLiteral("export"), QKeySequence(QStringLiteral("Ctrl+E")), &MainWindow::exportDialog);
    aQuit = act(tr("Exit"), QString(), QKeySequence(QStringLiteral("Ctrl+Q")), &QWidget::close);

    aUndo = act(tr("Undo"), QStringLiteral("undo"), QKeySequence::Undo, [this]() { m_project->undoStack()->undo(); });
    aRedo = act(tr("Redo"), QStringLiteral("redo"), QKeySequence(QStringLiteral("Ctrl+Y")), [this]() { m_project->undoStack()->redo(); });
    aRedo->setShortcuts({QKeySequence(QStringLiteral("Ctrl+Y")), QKeySequence(QStringLiteral("Ctrl+Shift+Z"))});
    aCut = act(tr("Cut"), QStringLiteral("cut"), QKeySequence::Cut, &MainWindow::cutSel);
    aCopy = act(tr("Copy"), QStringLiteral("copy"), QKeySequence::Copy, &MainWindow::copySel);
    aPaste = act(tr("Paste"), QStringLiteral("paste"), QKeySequence::Paste, &MainWindow::paste);
    aDelete = act(tr("Delete"), QStringLiteral("delete"), QKeySequence(Qt::Key_Delete), &MainWindow::deleteSel);
    aSilence = act(tr("Make silent"), QString(), QKeySequence(QStringLiteral("Ctrl+L")), &MainWindow::silenceSel);
    aTrim = act(tr("Keep only the selection"), QString(), QKeySequence(QStringLiteral("Ctrl+T")), &MainWindow::trimToSel);
    aSplit = act(tr("Split at the cursor"), QStringLiteral("split"), QKeySequence(Qt::Key_S), &MainWindow::splitAtCursor);
    aSelAll = act(tr("Select all"), QString(), QKeySequence::SelectAll, [this]() { m_wave->setSelection(0, m_project->length()); });
    aSelNone = act(tr("Select none"), QString(), QKeySequence(Qt::Key_Escape), [this]() { m_wave->setSelection(m_wave->cursor(), m_wave->cursor()); });
    aFadeIn = act(tr("Fade in"), QStringLiteral("fadeIn"), QKeySequence(QStringLiteral("Ctrl+Shift+I")), &MainWindow::fadeIn);
    aFadeOut = act(tr("Fade out"), QStringLiteral("fadeOut"), QKeySequence(QStringLiteral("Ctrl+Shift+O")), &MainWindow::fadeOut);
    aNoFades = act(tr("Remove fades in the selection"), QString(), QKeySequence(), &MainWindow::removeFades);
    aXfade = act(tr("Crossfade at the cut nearest the cursor"), QString(), QKeySequence(Qt::Key_X), &MainWindow::crossfadeAtCursor);
    aGain = act(tr("Clip gain…"), QString(), QKeySequence(QStringLiteral("Ctrl+G")), &MainWindow::clipGain);
    aNormalize = act(tr("Normalize (peak) to −1 dBFS"), QString(), QKeySequence(QStringLiteral("Ctrl+Shift+N")), &MainWindow::normalize);
    aNormalizeAvg = act(tr("Normalize (average)…"), QString(), QKeySequence(QStringLiteral("Ctrl+Alt+N")), &MainWindow::normalizeAverage);
    aDeclick = act(tr("Remove clicks…"), QStringLiteral("peak"), QKeySequence(QStringLiteral("Ctrl+Alt+K")), &MainWindow::declick);
    aUndeclick = act(tr("Bring back the original waveform (undo click removal)"), QString(), QKeySequence(), &MainWindow::removeClickRepairs);
    aExportSplit = act(tr("Export L and R as two mono files…"), QStringLiteral("export"), QKeySequence(QStringLiteral("Ctrl+Shift+E")), &MainWindow::exportSplitDialog);

    aZoomIn = act(tr("Zoom in"), QStringLiteral("zoomIn"), QKeySequence(QStringLiteral("Ctrl+=")), [this]() {
        m_wave->zoomBy(2.0, double(m_player->isPlaying() ? m_player->position() : m_wave->cursor()));
    });
    aZoomIn->setShortcuts({QKeySequence(QStringLiteral("Ctrl+=")), QKeySequence(QStringLiteral("Ctrl++"))});
    aZoomOut = act(tr("Zoom out"), QStringLiteral("zoomOut"), QKeySequence(QStringLiteral("Ctrl+-")), [this]() {
        m_wave->zoomBy(0.5, double(m_player->isPlaying() ? m_player->position() : m_wave->cursor()));
    });
    aZoomFit = act(tr("Whole program"), QStringLiteral("zoomFit"), QKeySequence(QStringLiteral("Ctrl+0")), [this]() { m_wave->zoomFit(); });
    aZoomSel = act(tr("Zoom to the selection"), QStringLiteral("zoomSel"), QKeySequence(QStringLiteral("Ctrl+9")), [this]() { m_wave->zoomToSelection(); });

    aPlay = act(tr("Play / stop"), QStringLiteral("play"), QKeySequence(Qt::Key_Space), &MainWindow::togglePlay);
    aLoop = act(tr("Loop the selection"), QStringLiteral("loop"), QKeySequence(Qt::Key_L), [this](bool on) {
        if (m_player->isPlaying())
            m_player->setLoop(on && m_wave->hasSelection() ? m_wave->selStart() : -1, on && m_wave->hasSelection() ? m_wave->selEnd() : -1);
    });
    aLoop->setCheckable(true);
    aHome = act(tr("Go to the start"), QStringLiteral("start"), QKeySequence(Qt::Key_Home), [this]() { seek(0); m_wave->scrollToFrame(0); });
    aEnd = act(tr("Go to the end"), QStringLiteral("end"), QKeySequence(Qt::Key_End), [this]() {
        seek(m_project->length());
        m_wave->scrollToFrame(m_project->length());
    });

    aStereo = act(tr("2CH (stereo)"), QString(), QKeySequence(), [this]() { setChannels(2, m_project->params().monoMode); });
    aMonoMix = act(tr("1CH: mix L + R"), QStringLiteral("mono"), QKeySequence(), [this]() { setChannels(1, MonoMode::Mix); });
    aMonoL = act(tr("1CH: left only"), QString(), QKeySequence(), [this]() { setChannels(1, MonoMode::Left); });
    aMonoR = act(tr("1CH: right only"), QString(), QKeySequence(), [this]() { setChannels(1, MonoMode::Right); });
    aInvL = act(tr("Invert polarity of L"), QString(), QKeySequence(), [this]() { toggleInvert(0); });
    aInvR = act(tr("Invert polarity of R"), QString(), QKeySequence(), [this]() { toggleInvert(1); });
    aInvM = act(tr("Invert polarity of 1CH"), QString(), QKeySequence(), [this]() { toggleInvert(2); });
    for (QAction* a : {aStereo, aMonoMix, aMonoL, aMonoR, aInvL, aInvR, aInvM})
        a->setCheckable(true);

    aLearnSel = act(tr("Learn noise from the selection"), QStringLiteral("learn"), QKeySequence(), [this]() { learnNoise(true); });
    aLearnAuto = act(tr("Find the noise automatically"), QString(), QKeySequence(), [this]() { learnNoise(false); });
    aMeasureDc = act(tr("Measure the DC offset"), QString(), QKeySequence(), &MainWindow::measureDc);
    aSettings = act(tr("Settings…"), QStringLiteral("settings"), QKeySequence(QStringLiteral("Ctrl+,")), &MainWindow::showSettings);
    aAbout = act(tr("About Tapecut"), QString(), QKeySequence(), [this]() { showAbout(this); });
    aShortcuts = act(tr("Keyboard shortcuts"), QString(), QKeySequence(Qt::Key_F1), &MainWindow::showShortcuts);
    aHelpStart = act(tr("Getting started"), QString(), QKeySequence(QStringLiteral("Shift+F1")), [this]() { showHelp(this, QStringLiteral("start")); });

    // More ways to move, select and play (most work without a mouse)
    aDelete->setShortcuts({QKeySequence(Qt::Key_Delete), QKeySequence(Qt::Key_Backspace)});
    aFadeIn->setShortcuts({QKeySequence(QStringLiteral("Ctrl+Shift+I")), QKeySequence(Qt::Key_F)});
    aFadeOut->setShortcuts({QKeySequence(QStringLiteral("Ctrl+Shift+O")), QKeySequence(Qt::Key_G)});
    aZoomIn->setShortcuts({QKeySequence(QStringLiteral("Ctrl+=")), QKeySequence(QStringLiteral("Ctrl++")), QKeySequence(Qt::Key_Up)});
    aZoomOut->setShortcuts({QKeySequence(QStringLiteral("Ctrl+-")), QKeySequence(Qt::Key_Down)});
    aPlayFrom = act(tr("Play from the start of the selection again"), QString(), QKeySequence(Qt::Key_Return), [this]() {
        startPlay(m_wave->hasSelection() ? m_wave->selStart() : m_wave->cursor());
    });
    aPlayFrom->setShortcuts({QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter)});
    aPlayToEnd = act(tr("Play from the cursor to the end"), QString(), QKeySequence(QStringLiteral("Shift+Space")), &MainWindow::playToEnd);
    aPlayAround = act(tr("Play around the cursor (2 s before and after)"), QString(), QKeySequence(Qt::Key_P), &MainWindow::playAroundCursor);
    aSelStart = act(tr("Go to the start of the selection"), QString(), QKeySequence(Qt::Key_BracketLeft), [this]() { moveTo(m_wave->selStart(), false); });
    aSelEnd = act(tr("Go to the end of the selection"), QString(), QKeySequence(Qt::Key_BracketRight), [this]() { moveTo(m_wave->selEnd(), false); });
    aSelToStart = act(tr("Select to the start"), QString(), QKeySequence(QStringLiteral("Shift+Home")), [this]() { moveTo(0, true); });
    aSelToEnd = act(tr("Select to the end"), QString(), QKeySequence(QStringLiteral("Shift+End")), [this]() { moveTo(m_project->length(), true); });
    const auto sec = [this](double s) { return int64_t(s * m_project->rate()); };
    aLeft = act(tr("Back 1 second"), QString(), QKeySequence(Qt::Key_Left), [this, sec]() { moveTo(here() - sec(1), false); });
    aRight = act(tr("Forward 1 second"), QString(), QKeySequence(Qt::Key_Right), [this, sec]() { moveTo(here() + sec(1), false); });
    aLeftFine = act(tr("Back 10 ms"), QString(), QKeySequence(QStringLiteral("Alt+Left")), [this, sec]() { moveTo(here() - sec(0.01), false); });
    aRightFine = act(tr("Forward 10 ms"), QString(), QKeySequence(QStringLiteral("Alt+Right")), [this, sec]() { moveTo(here() + sec(0.01), false); });
    aPrevCut = act(tr("Previous cut"), QString(), QKeySequence(QStringLiteral("Ctrl+Left")), [this]() { moveTo(cutBefore(here()), false); });
    aNextCut = act(tr("Next cut"), QString(), QKeySequence(QStringLiteral("Ctrl+Right")), [this]() { moveTo(cutAfter(here()), false); });
    aExtLeft = act(tr("Extend the selection back 1 second"), QString(), QKeySequence(QStringLiteral("Shift+Left")), [this, sec]() { moveTo(m_wave->cursor() - sec(1), true); });
    aExtRight = act(tr("Extend the selection forward 1 second"), QString(), QKeySequence(QStringLiteral("Shift+Right")), [this, sec]() { moveTo(m_wave->cursor() + sec(1), true); });
    aExtPrevCut = act(tr("Extend the selection to the previous cut"), QString(), QKeySequence(QStringLiteral("Ctrl+Shift+Left")), [this]() { moveTo(cutBefore(m_wave->cursor()), true); });
    aExtNextCut = act(tr("Extend the selection to the next cut"), QString(), QKeySequence(QStringLiteral("Ctrl+Shift+Right")), [this]() { moveTo(cutAfter(m_wave->cursor()), true); });
    aInPoint = act(tr("Selection starts here (in point)"), QString(), QKeySequence(Qt::Key_I), &MainWindow::setInPoint);
    aOutPoint = act(tr("Selection ends here (out point)"), QString(), QKeySequence(Qt::Key_O), &MainWindow::setOutPoint);
    aPageLeft = act(tr("Scroll back one screen"), QString(), QKeySequence(Qt::Key_PageUp), [this]() {
        m_wave->setView(m_wave->viewStart() - m_wave->visibleFrames() * 0.9, m_wave->framesPerPixel());
    });
    aPageRight = act(tr("Scroll forward one screen"), QString(), QKeySequence(Qt::Key_PageDown), [this]() {
        m_wave->setView(m_wave->viewStart() + m_wave->visibleFrames() * 0.9, m_wave->framesPerPixel());
    });
    aTaller = act(tr("Zoom in vertically"), QStringLiteral("vzoomIn"), QKeySequence(QStringLiteral("Ctrl+Up")), [this]() { m_wave->zoomVerticalStep(2); });
    aTaller->setShortcuts({QKeySequence(QStringLiteral("Ctrl+Up")), QKeySequence(QStringLiteral("Shift+Up"))});
    aShorter = act(tr("Zoom out vertically"), QStringLiteral("vzoomOut"), QKeySequence(QStringLiteral("Ctrl+Down")), [this]() { m_wave->zoomVerticalStep(-2); });
    aShorter->setShortcuts({QKeySequence(QStringLiteral("Ctrl+Down")), QKeySequence(QStringLiteral("Shift+Down"))});
    aVFit = act(tr("Fit vertically to the loudest part on screen"), QStringLiteral("vzoomFit"), QKeySequence(QStringLiteral("Ctrl+8")), [this]() { m_wave->fitVertical(); });
    aVReset = act(tr("Vertical zoom back to full scale"), QString(), QKeySequence(QStringLiteral("Ctrl+7")), [this]() { m_wave->setVerticalZoom(1.0); });
    aDuplicate = act(tr("Duplicate the selection"), QString(), QKeySequence(QStringLiteral("Ctrl+D")), &MainWindow::duplicateSel);
    aBypass = act(tr("Bypass all effects (compare)"), QString(), QKeySequence(QStringLiteral("Ctrl+B")), [this](bool on) { setBypass(on); });
    aBypass->setCheckable(true);
    aToggleMono = act(tr("Switch 1CH / 2CH"), QString(), QKeySequence(Qt::Key_M), [this]() {
        setChannels(m_project->channels() == 1 ? 2 : 1, m_project->params().monoMode);
    });
    aMeterReset = act(tr("Reset the peak values and loudness"), QString(), QKeySequence(Qt::Key_R), [this]() { m_meters->resetHolds(); });
    const QStringList tabNames = {tr("Channels"), tr("Noise reduction"), tr("Gate"), tr("EQ"), tr("De-esser"), tr("Compressor"), tr("Limiter / output")};
    for (int i = 0; i < tabNames.size(); ++i)
        aTabs << act(tabNames[i], QString(), QKeySequence(QStringLiteral("Alt+%1").arg(i + 1)), [this, i]() { m_effects->showTab(i); });

    aAddMarker = act(tr("Add a marker"), QStringLiteral("marker"), QKeySequence(Qt::Key_K), [this]() { addMarker(); });
    aPrevMarker = act(tr("Previous marker"), QString(), QKeySequence(Qt::Key_Comma), [this]() { goToMarker(-1); });
    aNextMarker = act(tr("Next marker"), QString(), QKeySequence(Qt::Key_Period), [this]() { goToMarker(1); });
    aSidePanel = act(tr("Show markers and media"), QString(), QKeySequence(QStringLiteral("Ctrl+Shift+B")), [this](bool on) { showSide(on); });
    aSidePanel->setCheckable(true);
    aShowMarkers = act(tr("Marker list"), QString(), QKeySequence(QStringLiteral("Ctrl+Shift+K")), [this]() {
        showSide(true);
        m_side->showMarkers();
    });
    aShowMedia = act(tr("Media explorer"), QString(), QKeySequence(QStringLiteral("Ctrl+Shift+M")), [this]() {
        showSide(true);
        m_side->showMedia();
    });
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
    edit->addAction(aInPoint);
    edit->addAction(aOutPoint);
    edit->addAction(aSelToStart);
    edit->addAction(aSelToEnd);
    QMenu* ext = edit->addMenu(tr("Extend the selection"));
    for (QAction* a : {aExtLeft, aExtRight, aExtPrevCut, aExtNextCut})
        ext->addAction(a);
    edit->addSeparator();
    edit->addAction(aAddMarker);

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

    QMenu* play = menuBar()->addMenu(tr("&Playback"));
    play->addAction(aPlay);
    play->addAction(aPlayFrom);
    play->addAction(aPlayToEnd);
    play->addAction(aPlayAround);
    play->addAction(aLoop);
    play->addSeparator();
    play->addAction(aHome);
    play->addAction(aEnd);
    play->addAction(aSelStart);
    play->addAction(aSelEnd);
    QMenu* move = play->addMenu(tr("Move"));
    for (QAction* a : {aLeft, aRight, aLeftFine, aRightFine, aPrevCut, aNextCut})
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
    proc->addAction(aDeclick);

    QMenu* fx = menuBar()->addMenu(tr("E&ffects"));
    for (QAction* a : aTabs)
        fx->addAction(a);
    fx->addSeparator();
    fx->addAction(aBypass);
    fx->addSeparator();
    fx->addAction(aMeasureDc);
    fx->addAction(aLearnSel);
    fx->addAction(aLearnAuto);
    fx->addSeparator();
    QMenu* presets = fx->addMenu(tr("Use a preset"));
    connect(presets, &QMenu::aboutToShow, this, [this, presets]() {
        presets->clear();
        const QStringList names = EffectsPanel::presetNames();
        if (names.isEmpty())
            presets->addAction(tr("(no presets yet)"))->setEnabled(false);
        for (const QString& n : names)
            connect(presets->addAction(n), &QAction::triggered, this, [this, n]() { m_effects->loadPreset(n); });
    });
    connect(fx->addAction(tr("Save the effect settings as a preset…")), &QAction::triggered, this, [this]() { m_effects->savePresetDialog(); });

    QMenu* tools = menuBar()->addMenu(tr("&Tools"));
    tools->addAction(aSettings);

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
    for (const char* t : {"editing", "join", "markers", "media", "meters", "channels", "noise", "gate", "eq", "deesser", "comp", "limiter", "export"}) {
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
    // A plain button (not a lit switch): it shows or hides the panel on the right.
    m_sideBtn = new QToolButton(host);
    m_sideBtn->setIcon(Icons::make(QStringLiteral("sidePanel")));
    m_sideBtn->setIconSize(QSize(18, 18));
    m_sideBtn->setProperty("kind", QStringLiteral("flat"));
    m_sideBtn->setToolTip(aSidePanel->text() + QStringLiteral("  (%1)").arg(aSidePanel->shortcut().toString(QKeySequence::NativeText)));
    connect(m_sideBtn, &QToolButton::clicked, this, [this]() { showSide(!m_side->isVisible()); });
    lay->addWidget(m_sideBtn);
    btn(aSettings);
}

void MainWindow::buildTransport(QWidget* host)
{
    auto* lay = new QHBoxLayout(host);
    lay->setContentsMargins(8, 5, 8, 5);
    lay->setSpacing(4);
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
    m_playBtn = btn(aPlay);
    btn(aEnd);
    m_loopBtn = btn(aLoop);
    lay->addSpacing(10);
    m_time = Theme::makeLabel(QStringLiteral("0:00.000"), "time", host);
    m_time->setMinimumWidth(170);
    m_time->setAlignment(Qt::AlignCenter);
    lay->addWidget(m_time);
    lay->addSpacing(10);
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
    lay->addSpacing(10);
    lay->addWidget(Theme::makeLabel(tr("Level"), "muted", host));
    for (QAction* a : {aTaller, aShorter, aVFit})
        zoomBtn(a);
    m_vzoomBtn = new QToolButton(host);
    m_vzoomBtn->setProperty("kind", QStringLiteral("vzoom"));
    m_vzoomBtn->setToolTip(tr("Vertical zoom. Click to go back to full scale (Ctrl+7)."));
    m_vzoomBtn->setFocusPolicy(Qt::NoFocus);
    m_vzoomBtn->setMinimumWidth(130);
    connect(m_vzoomBtn, &QToolButton::clicked, aVReset, &QAction::trigger);
    lay->addWidget(m_vzoomBtn);
    showVerticalZoom(1.0);
    lay->addSpacing(10);
    m_bypassTag = Theme::makeLabel(tr("EFFECTS BYPASSED"), "bypass", host);
    m_bypassTag->setToolTip(tr("Playback without the effects, to compare (Ctrl+B). Export always uses the effects."));
    m_bypassTag->hide();
    lay->addWidget(m_bypassTag);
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
    aUndo->setEnabled(m_project->undoStack()->canUndo());
    aRedo->setEnabled(m_project->undoStack()->canRedo());
    aUndo->setText(m_project->undoStack()->canUndo() ? tr("Undo %1").arg(m_project->undoStack()->undoText()) : tr("Undo"));
    aRedo->setText(m_project->undoStack()->canRedo() ? tr("Redo %1").arg(m_project->undoStack()->redoText()) : tr("Redo"));
    for (QAction* a : {aCut, aCopy, aDelete, aSilence, aTrim, aZoomSel, aLearnSel, aNoFades, aDuplicate})
        a->setEnabled(sel);
    aPaste->setEnabled(!m_clipboard.empty());
    for (QAction* a : {aSplit, aFadeIn, aFadeOut, aXfade, aGain, aNormalize, aNormalizeAvg, aExport, aPlay, aZoomFit, aSelAll, aLearnAuto, aMeasureDc, aDeclick, aExportSplit})
        a->setEnabled(any);
    aUndeclick->setEnabled(any && m_project->repairs());
    aSave->setEnabled(m_formatConfirmed);
    aSaveAs->setEnabled(m_formatConfirmed);
    const ChainParams& p = m_project->params();
    aStereo->setChecked(p.outChannels == 2);
    aMonoMix->setChecked(p.outChannels == 1 && p.monoMode == MonoMode::Mix);
    aMonoL->setChecked(p.outChannels == 1 && p.monoMode == MonoMode::Left);
    aMonoR->setChecked(p.outChannels == 1 && p.monoMode == MonoMode::Right);
    aInvL->setChecked(p.invertL);
    aInvR->setChecked(p.invertR);
    aInvM->setChecked(p.invertMono);
    aInvM->setEnabled(p.outChannels == 1);
}

void MainWindow::updateTimes()
{
    const int rate = m_project->rate();
    const int64_t t = m_player->isPlaying() ? m_player->position() : m_wave->cursor();
    m_time->setText(timeText(t, rate));
    if (m_wave->hasSelection())
        m_selInfo->setText(tr("Selection %1 – %2  (%3)").arg(timeText(m_wave->selStart(), rate), timeText(m_wave->selEnd(), rate),
                                                                timeText(m_wave->selEnd() - m_wave->selStart(), rate)));
    else
        m_selInfo->setText(tr("Length %1").arg(timeText(m_project->length(), rate)));
}

void MainWindow::tick()
{
    if (m_player->isPlaying()) {
        const int64_t pos = m_player->position();
        showPlayhead(pos);
        if (m_player->analyzer())
            m_meters->feed(m_player->analyzer()->take());
        m_effects->setGainReduction(m_player->gateReductionDb(), m_player->compReductionDb(), m_player->limReductionDb(), !m_bypass,
                                    m_player->deEssReductionDb(), m_player->ditherSilenced());
        updateTimes();
        m_side->markers()->setPosition(pos);
    } else {
        m_side->markers()->setPosition(m_wave->cursor());
        m_meters->idle();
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
        {aZoomSel, "zoomSel"}, {aTaller, "vzoomIn"}, {aShorter, "vzoomOut"}, {aVFit, "vzoomFit"}, {aHome, "start"}, {aEnd, "end"}, {aLoop, "loop"}, {aSettings, "settings"}, {aLearnSel, "learn"}, {aAddMarker, "marker"}, {aDeclick, "peak"}, {aExportSplit, "export"},
        {aMonoMix, "mono"}};
    for (const auto& [a, n] : icons)
        a->setIcon(Icons::make(QString::fromLatin1(n)));
    if (m_sideBtn)
        m_sideBtn->setIcon(Icons::make(QStringLiteral("sidePanel")));
    aPlay->setIcon(Icons::make(m_player->isPlaying() ? QStringLiteral("stop") : QStringLiteral("play")));
    for (int i = 0; i < aThemes.size(); ++i)
        aThemes[i]->setChecked(int(AppSettings::theme()) == i);
}

void MainWindow::showPlayhead(int64_t t)
{
    m_wave->setPlayhead(t);
    m_overview->setPlayhead(t);
}

} // namespace tc
