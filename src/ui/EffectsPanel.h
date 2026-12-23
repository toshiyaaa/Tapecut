// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Effect settings in tabs: channels (1CH / 2CH, polarity), noise reduction, gate, EQ,
// compressor, master gain and limiter. Each unit is drawn like a piece of studio hardware
// (front panel, knobs, lit switches, needle or LED meters). Every change is one undo step per control.

#include "../core/Project.h"
#include "Hardware.h"

#include <QWidget>

#include <functional>

class QComboBox;
class QLabel;
class QRadioButton;
class QTabWidget;
class QToolButton;

namespace tc {

class EqGraph;
class SpectrumTap;
class CompGraph;
class PresetBar;
class FxTargetBar;

class EffectsPanel : public QWidget {
    Q_OBJECT
public:
    explicit EffectsPanel(Project* project, QWidget* parent = nullptr);
    // ~30 times a second; `playing` false: the meters rest.
    void setGainReduction(float gateDb, float compDb, float limDb, bool playing, float deEssDb = 0, bool ditherSilent = false);
    void showSpectrum(const SpectrumTap* tap); // behind the EQ curve; null: nothing plays
    float spectrumTop(int channel) const;      // dBFS
    // Results shown on the panels (set by the main window, which does the analysis)
    void showTab(int index);
    int tabCount() const;
    void followTime(); // the knobs show what automation does now (Project::setFxTime)
    // While automation is shown a click on a knob or switch chooses it: `param` has the frame.
    // The first click on a switch only chooses it, the next ones switch.
    void setPicking(bool on, int param);
    void showParam(int param); // goes to its tab
    QWidget* paramWidget(int param) const;
    int fullHeight() const; // shows the tallest tab without scrolling
    // The switch that turns every effect off while listening, shown beside the presets
    void setBypassAction(QAction* a);

    FxTargetBar* target() const { return m_target; }
    PresetBar* presets() const { return m_presets; }

signals:
    void learnNoiseRequested(bool fromSelection); // the main window knows the selection
    void message(const QString& text);
    void touched(int param); // a knob or switch was used, or clicked while picking (autoParams())

protected:
    bool eventFilter(QObject* o, QEvent* e) override;

private:
    struct Pick { QWidget* w; int param; };
    std::vector<Pick> m_picks;
    bool m_picking = false;
    int m_picked = -1;
    QWidget* m_frames[2] = {}; // around the chosen one; two for linked knobs
    void pickable(QWidget* w, int param);
    int linked(int param) const; // that of L when L and R move together
    void placeFrames();
    QWidget* buildChannels();
    QWidget* buildNoise();
    QWidget* buildGate();
    QWidget* buildEq();
    QWidget* buildDeEsser();
    QWidget* buildComp();
    QWidget* buildOutput();
    void refresh(); // from the project (undo, load)
    QWidget* buildPresetBar();
    void usePreset(const QString& name, ChainParams p);
    void change(const QString& text, int key, const std::function<void(ChainParams&)>& edit);
    Knob* knob(QWidget* parent, const QString& label, double min, double max, double def, Knob::Scale scale, int decimals,
               const QString& unit, const QString& undoText, int key, double ChainParams::*member);
    PowerSwitch* power(QWidget* parent, const QString& text, const QString& undoText, bool ChainParams::*member);

    Project* m_project;
    QTabWidget* m_tabs;
    FxTargetBar* m_target = nullptr;
    PresetBar* m_presets = nullptr;
    QToolButton* m_bypass = nullptr;
    bool m_refreshing = false;
    std::vector<double> m_lastShown;
    bool automated(int param) const;
    std::vector<std::function<void()>> m_refreshers;

    // Channels
    QRadioButton* m_stereo;
    QRadioButton* m_mono;
    QComboBox* m_monoMode;
    QToolButton* m_invL;
    QToolButton* m_invR;
    QToolButton* m_invM;
    QLabel* m_channelNote;
    // Noise
    PowerSwitch* m_nrOn;
    QLabel* m_nrState;
    // Meters
    Lamp* m_gateOpen;
    Lamp* m_gateClosed;
    LedLadder* m_gateAtten;
    NeedleMeter* m_compGr;
    LedLadder* m_limGr;
    NeedleMeter* m_deGr = nullptr;
    Lamp* m_drLamp = nullptr;
    EqGraph* m_eqGraph;
    CompGraph* m_compGraph;
};

} // namespace tc
