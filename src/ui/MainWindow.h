// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "AutomationBar.h"
#include "Decks.h"
#include "Dialogs.h"
#include "ToolPalette.h"
#include "../audio/Player.h"
#include "../core/Exporter.h"
#include "../core/Project.h"
#include "../dsp/Declick.h"

#include <atomic>
#include <functional>
#include <QMainWindow>

#include <map>
#include <QTimer>

class QAction;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QScrollBar;
class QSplitter;
class QToolButton;

class QMenu;
class QVBoxLayout;

namespace tc {

class EffectsPanel;
class MasterSound;
class MeterPanel;
class OverviewBar;
class SidePanel;
class MemoWindow;
class WaveformView;

struct RestoreRange;
struct RestoreOptions;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow();
    ~MainWindow() override;

    // Used by the UI test as well.
    bool openProject(const QString& path);
    bool importFiles(const QStringList& paths, bool ask = true);
    // Where sound goes that is put in (paste, import, media, test signal): into a selected range, else at the cursor.
    // `append`: with the cursor at the very start or end it goes after everything.
    ImportCheckDialog::Place placeToInsert(bool append) const;
    // Returns what is told about it
    QString putIn(const QString& text, const ClipList& piece, BlockData blocks, ImportCheckDialog::Place place, int64_t at = -1);
    bool insertTone(const Tone& tone, ToneDialog::Place place);
    // Normalize the selection (or everything) to an average level; `limiter`: also turn the limiter on.
    bool normalizeAverageTo(bool lufs, double target, bool limiter);
    // Clicks in the selection (or everything), at a sensitivity 1..10 and up to a length: takes them
    // out of the waveform and returns how many places were repaired. The dialog does the same after a preview.
    int declickWith(const PeakChoice& choice = {});
    // Time shift of the selection (or everything): the part becomes `outLength` frames long at the same pitch.
    // The length it was recorded with brings the original back.
    bool timeShiftTo(int64_t outLength, bool voice = true);
    // The selection, or everything, as a restored file; with `replace` it takes the place of the range.
    bool analyseRestore(int64_t a, int64_t b, RestoreRange* out);
    bool restoreTo(const RestoreRange& range, const RestoreOptions& options, const QString& path, const WriteFormat& format, bool replace);
    bool exportTo(const std::vector<ExportTarget>& targets, bool selectionOnly, QString* report = nullptr, bool highQuality = false);
    void newProjectWith(int rate, SampleFormat f, int channels);
    Project* project() { return m_project; }
    WaveformView* waveform() { return m_wave; }
    EffectsPanel* effects() { return m_effects; }
    Player* player() { return m_player; }
    MeterPanel* meters() { return m_meters; }
    SidePanel* side() { return m_side; }
    // Blocks: chosen in the list or on the waveform. `select`: side by side, they are the selection too.
    void chooseBlocks(const std::vector<int>& ids, bool select = true);
    void fillCrossfadeMenu(QMenu* menu, int join);
    void changeCrossfade(int join, int64_t frames, int shape);
    bool bounceBlocks(const std::vector<int>& ids, bool withDeck); // after the question
    const std::vector<int>& chosenBlocks() const { return m_chosen; }
    void moveBlocksBefore(int before); // 0: to the end
    // One file for each unit: its targets, with full paths
    struct UnitFiles { BlockUnit unit; std::vector<ExportTarget> targets; };
    bool exportUnits(const std::vector<UnitFiles>& units, QString* report = nullptr, bool highQuality = false);
    void pauseMeterUpdates(bool on) { on ? m_timer.stop() : m_timer.start(); } // for the screen test

protected:
    void showEvent(QShowEvent*) override;
    void closeEvent(QCloseEvent*) override;
    void dragEnterEvent(QDragEnterEvent*) override;
    void dropEvent(QDropEvent*) override;

private:
    void buildActions();
    void buildMenus();
    void buildToolbar(QWidget* host);
    void buildTransport(QWidget* host);
    void updateTitle();
    void updateActions();
    void updateFormatLabel();
    void updateTimes();
    void tick();
    void retheme();
    void showPlayhead(int64_t t); // waveform and overview; -1 hides it

    bool maybeSave();
    void newProject();
    void open();
    bool save();
    bool saveAs();
    void importDialog();
    void exportDialog();
    void exportSplitDialog(); // L and R as two mono files
    QString suggestedExportName() const;
    void showSettings();
    void showShortcuts();
    void rebuildRecent();

    // Editing
    JoinSettings joinSettings() const;
    void editClips(const QString& text, const std::function<void(ClipList&)>& f);
    void editBlocks(const QString& text, const std::function<void(ClipList&, BlockData&)>& f);
    bool wholeBlocks(int64_t a, int64_t b) const;
    void cutSel();
    void copySel();
    void paste();
    void deleteSel();
    void silenceSel();
    void trimToSel();
    void splitAtCursor();
    void fadeIn();
    void fadeOut();
    void removeFades();
    void crossfadeAtCursor();
    void clipGain();
    void normalize();
    // Runs `work` on another thread with a progress dialog (shown after 0.4 s). False: cancelled.
    bool runBusy(const QString& title, const std::function<void(std::atomic<int>& progress, std::atomic<bool>& cancel)>& work);
    // Normalize to an average level: the dialog, then normalizeAverageTo (tests call that directly).
    void normalizeAverage();
    void declick();
    void timeShift();
    void restoreRecording();
    std::vector<Click> scanClicks();
    int applyClicks(const std::vector<Click>& clicks);
    void removeClickRepairs(); // the selection (or everything) as it was recorded
    // DC offset of the selection (or the whole program), shown on the Channels tab.
    void removeDc();  // measures it and takes it off the recordings heard in the selection (or all)
    void learnNoise(bool fromSelection);
    void setChannels(int channels, MonoMode mode);
    void toggleInvert(int which);

    // Playback
    void togglePlay();
    void startPlay(int64_t from);
    void stopPlay();
    void seek(int64_t t);
    struct PlayRange { int64_t loopA = -1, loopB = -1, stopAt = -1; };
    PlayRange playRange(int64_t from) const; // the loop or the stop point when playing from there
    void placeFollow();                      // the deck that is edited scrolls along, the others go with it
    void showWork();                         // what goes on in the background
    void onPlayerFinished(const QString& message);
    void contextMenu(const QPoint& pos, int64_t t);
    void playAroundCursor();
    void playToEnd();
    static constexpr int kShuttleSpeeds[] = {1, 2, 4, 8, 10, 12, 16, 18, 20};
    void shuttle(int direction); // J / L: backward or forward, each press the next speed
    void playAtSpeed(int speed); // from the cursor, or from what is heard now; negative: backward
    void showSpeed(int speed);
    void stopHere();             // K: stops and leaves the cursor where the sound was
    void selectClipHere();
    int64_t edgeFrom(int direction) const; // the nearest marker, cut or selection edge that way

    // Moving and selecting with the keyboard
    int64_t here() const; // the playhead while playing, else the cursor
    void moveTo(int64_t t, bool extend);
    int64_t cutBefore(int64_t t) const;
    int64_t cutAfter(int64_t t) const;
    void setInPoint();
    void setOutPoint();
    void duplicateSel();
    void setBypass(bool on);
    ChainParamsPtr playerParams() const; // without the effects while bypassed

    Project* m_project;
    Player* m_player;
    Player* m_stepPlayer; // the short pieces heard with the arrow keys
    QTimer m_stepRest;    // lets go of the sound device after them
    void stepTo(int64_t t, bool extend); // moves the cursor, to be heard there
    void feedDecks(Player* from);
    WaveformView* m_wave;      // of the deck that is edited
    WaveformView* m_waves[2];
    WaveformView* m_masterWave; // the track of the master, below the decks
    std::array<WaveformView*, 3> allViews() const { return {m_waves[0], m_waves[1], m_masterWave}; }
    MasterSound* m_masterSound;
    QWidget* m_rows[3];
    DeckHead* m_heads[3];
    bool m_masterShown = false; // as the button says
    bool m_masterLine = false;  // the master is automated now
    bool m_masterForLine = false; // shown because the master is automated; goes again after that
    void placeMaster();         // shows or hides its track
    void showMaster(bool on);   // the button
    void activateTrack(int deck);
    bool masterTarget() const { return m_project->sequence().dual && m_project->fxPlace().target == Project::FxTarget::Master; }
    bool masterChosen(); // edits are made on a deck: says so
    void showAutomation();      // the line in the views, the frame on the effect panel
    WaveformView* lineView() const; // where a point can be chosen
    SequenceBar* m_sequenceBar;
    QAction *aSeqNew, *aSeqCopy, *aSeqRename, *aSeqDelete, *aSeqPrev, *aSeqNext, *aDual, *aMasterTrack, *aAutomation, *aOtherDeck, *aToOtherDeck;
    struct SeqView { double start = 0, fpp = 0; int64_t cursor = 0; };
    std::map<int, SeqView> m_seqViews; // by sequence id
    int m_shownSeq = -1;
    bool m_shownDual = false;
    bool m_syncing = false; // the decks show the same range
    void followProject();   // decks, sequence and player as the project says
    void lookAt(WaveformView* v); // the overview shows its range
    void feedPlayer();      // the program and its effects as they are now
    void watchFx();         // the meters on the effect panels show the chosen place
    void activateDeck(int deck);
    void toOtherDeck(int64_t delta);
    void showSequence(int index);
    void newSequence();
    void renameSequence(int index);
    QString freeSequenceName(const QString& base) const;
    void setDual(bool on);
    OverviewBar* m_overview;
    QScrollBar* m_hscroll;
    EffectsPanel* m_effects;
    MeterPanel* m_meters;
    QSplitter* m_split;
    QSplitter* m_meterSplit;
    QLabel* m_time;
    QLabel* m_remain;
    QLabel* m_selInfo;
    QLabel* m_format;
    QLabel* m_message;
    QToolButton* m_playBtn;
    QToolButton* m_loopBtn;
    QComboBox* m_joinMode;
    QDoubleSpinBox* m_joinMs;
    QTimer m_timer;
    QMenu* m_recentMenu = nullptr;
    bool m_formatConfirmed = false; // a project format was chosen (new project, opened, or first import)
    int64_t m_playStart = 0;
    ClipList m_clipboard;
    BlockData m_clipboardBlocks;  // names and effects of its blocks
    int m_clipboardFrom = -1;     // sequence and deck it came from
    int deckKey() const { return m_project->sequence().id * 2 + m_project->sequence().active; }
    bool m_clipboardWhole = false; // whole blocks: a copy of them is a block of its own
    bool m_updatingScroll = false;

    QAction *aNew, *aOpen, *aSave, *aSaveAs, *aImport, *aExport, *aQuit;
    QAction *aUndo, *aRedo, *aCut, *aCopy, *aPaste, *aDelete, *aSilence, *aTrim, *aSplit, *aSelAll, *aSelNone;
    QAction *aFadeIn, *aFadeOut, *aNoFades, *aXfade, *aGain, *aNormalize, *aNormalizeAvg;
    QAction *aRestore, *aTimeShift, *aDeclick, *aUndeclick, *aExportSplit, *aRemoveDc;
    QAction *aZoomIn, *aZoomOut, *aZoomFit, *aZoomSel;
    QAction *aPlay, *aLoop, *aHome, *aEnd;
    void makeTestSignal();
    void setAutomation(bool on);
    AutomationBar* m_autoBar;
    QAction *aTone;
    QAction *aStereo, *aMonoMix, *aMonoL, *aMonoR, *aInvL, *aInvR, *aInvM;
    QAction *aLearnSel, *aLearnAuto, *aSettings, *aAbout, *aShortcuts;
    QAction *aPlayFrom, *aPlayToEnd, *aPlayAround, *aSelStart, *aSelEnd, *aSelToStart, *aSelToEnd;
    QAction *aLeft, *aRight, *aLeftFine, *aRightFine, *aPrevCut, *aNextCut;
    QAction *aExtLeft, *aExtRight, *aExtPrevCut, *aExtNextCut, *aInPoint, *aOutPoint, *aPageLeft, *aPageRight;
    QAction *aPrevEdge, *aNextEdge, *aSelClip, *aShuttleFwd, *aShuttleBack, *aShuttleStop;
    QAction *aTaller, *aShorter, *aDuplicate, *aBypass, *aToggleMono, *aMeterReset, *aHelpStart, *aVFit, *aVReset;
    QAction *aCloseGaps, *aMemo, *aReturn;
    QList<QAction*> aTools;
    ToolPalette* m_tools = nullptr;
    PlaceGhost* m_toolGhost = nullptr;
    QWidget *m_toolStrip = nullptr, *m_waveBox = nullptr;
    QVBoxLayout* m_waveLay = nullptr;
    QList<QAction*> aToolPlaces; // as ToolPalette::Place
    QAction* aToolTurn;
    void buildTools();
    void placeTools(ToolPalette::Place place, const QPoint* at = nullptr);
    ToolPalette::Place toolPlaceAt(const QPoint& mouse, QRect* where) const;
    void fillToolPlaces(QMenu* menu);
    void chooseTool(int tool);
    void showGap();
    bool m_scrubbing = false;
    int64_t m_playEnd = -1; // where playback ends by itself (-1: the cursor stays in any case)
    void startScrub(int64_t t);
    void splitAt(int64_t t);
    void eraseChosen(int id, bool close);
    bool fadeBesideGap(bool in); // a gap is selected: fades the block at its side
    MemoWindow* m_memo = nullptr;
    QAction *aBlockFromSel, *aJoinBlocks, *aGroup, *aUngroup, *aBounce, *aBlockEarlier, *aBlockLater, *aRenameBlock, *aExportBlocks, *aShowBlocks;
    std::vector<int> m_chosen;
    bool m_choosing = false;
    std::vector<int> targetBlocks() const; // the chosen ones, else the one at the cursor
    void blockFromSelection();
    void joinChosen();
    void groupChosen();
    void ungroupChosen();
    void bounceChosen();
    void moveChosen(int direction);
    void shiftBlocks(int64_t delta);
    void closeAllGaps();
    void showMemo();
    void colorChosen(int color);
    void renameBlock(int id); // 0: the one at the cursor
    void exportBlocksDialog();
    QMenu* fillBlockMenu(QMenu* menu);
    QToolButton* m_vzoomBtn = nullptr;
    void showVerticalZoom(double z);
    QList<QAction*> aTabs;
    int m_speed = 0; // of the playback now (0: stopped, negative: backward)
    bool m_bypass = false;
    int64_t m_lastLength = 0;
    QList<QAction*> aBits;
    QList<QAction*> aThemes;

    // Markers and the side panel (markers, media explorer)
    SidePanel* m_side = nullptr;
    QToolButton* m_sideBtn = nullptr;
    QAction *aAddMarker, *aPrevMarker, *aNextMarker, *aSidePanel, *aShowMarkers, *aShowMedia;
    void addMarker(int64_t at = -1); // -1: the cursor, or the position heard while playing
    void goToMarker(int direction);
    void showSide(bool on);
};

} // namespace tc
