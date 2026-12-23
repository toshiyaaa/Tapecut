// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "../audio/Player.h"
#include "../core/Exporter.h"
#include "../core/Project.h"
#include "../dsp/Declick.h"

#include <atomic>
#include <functional>
#include <QMainWindow>
#include <QTimer>

class QAction;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QMenu;
class QScrollBar;
class QSplitter;
class QToolButton;

namespace tc {

class EffectsPanel;
class MeterPanel;
class OverviewBar;
class SidePanel;
class WaveformView;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow();
    ~MainWindow() override;

    // Used by the UI test as well.
    bool openProject(const QString& path);
    bool importFiles(const QStringList& paths, bool ask = true);
    // Normalize the selection (or everything) to an average level; `limiter`: also turn the limiter on.
    bool normalizeAverageTo(bool lufs, double target, bool limiter);
    // Clicks in the selection (or everything), at a sensitivity 1..10 and up to a length: takes them
    // out of the waveform and returns how many places were repaired. The dialog does the same after a preview.
    int declickWith(const PeakChoice& choice = {});
    bool exportTo(const std::vector<ExportTarget>& targets, bool selectionOnly, QString* report = nullptr);
    void newProjectWith(int rate, SampleFormat f, int channels);
    Project* project() { return m_project; }
    WaveformView* waveform() { return m_wave; }
    EffectsPanel* effects() { return m_effects; }
    Player* player() { return m_player; }
    MeterPanel* meters() { return m_meters; }
    SidePanel* side() { return m_side; }
    void pauseMeterUpdates(bool on) { on ? m_timer.stop() : m_timer.start(); } // for the screen test

protected:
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
    void onPlayerFinished(const QString& message);
    void contextMenu(const QPoint& pos, int64_t t);
    void playAroundCursor();
    void playToEnd();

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
    WaveformView* m_wave;
    OverviewBar* m_overview;
    QScrollBar* m_hscroll;
    EffectsPanel* m_effects;
    MeterPanel* m_meters;
    QSplitter* m_split;
    QLabel* m_time;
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
    bool m_updatingScroll = false;

    QAction *aNew, *aOpen, *aSave, *aSaveAs, *aImport, *aExport, *aQuit;
    QAction *aUndo, *aRedo, *aCut, *aCopy, *aPaste, *aDelete, *aSilence, *aTrim, *aSplit, *aSelAll, *aSelNone;
    QAction *aFadeIn, *aFadeOut, *aNoFades, *aXfade, *aGain, *aNormalize, *aNormalizeAvg;
    QAction *aDeclick, *aUndeclick, *aExportSplit, *aRemoveDc;
    QAction *aZoomIn, *aZoomOut, *aZoomFit, *aZoomSel;
    QAction *aPlay, *aLoop, *aHome, *aEnd;
    QAction *aStereo, *aMonoMix, *aMonoL, *aMonoR, *aInvL, *aInvR, *aInvM;
    QAction *aLearnSel, *aLearnAuto, *aSettings, *aAbout, *aShortcuts;
    QAction *aPlayFrom, *aPlayToEnd, *aPlayAround, *aSelStart, *aSelEnd, *aSelToStart, *aSelToEnd;
    QAction *aLeft, *aRight, *aLeftFine, *aRightFine, *aPrevCut, *aNextCut;
    QAction *aExtLeft, *aExtRight, *aExtPrevCut, *aExtNextCut, *aInPoint, *aOutPoint, *aPageLeft, *aPageRight;
    QAction *aTaller, *aShorter, *aDuplicate, *aBypass, *aToggleMono, *aMeterReset, *aHelpStart, *aVFit, *aVReset;
    QToolButton* m_vzoomBtn = nullptr;
    void showVerticalZoom(double z);
    QList<QAction*> aTabs;
    QLabel* m_bypassTag = nullptr;
    bool m_bypass = false;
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
