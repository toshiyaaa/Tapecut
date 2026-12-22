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
class CompGraph;

class EffectsPanel : public QWidget {
    Q_OBJECT
public:
    explicit EffectsPanel(Project* project, QWidget* parent = nullptr);
    // ~30 times a second; `playing` false: the meters rest.
    void setGainReduction(float gateDb, float compDb, float limDb, bool playing, float deEssDb = 0, bool ditherSilent = false);
    // Results shown on the panels (set by the main window, which does the analysis)
    void setDcState(const QString& text);
    void setPeakState(const QString& text);
    void showTab(int index);
    int tabCount() const;

    // Presets: the effect settings kept under a name, to use them again with other recordings.
    static QString presetFolder();
    static QStringList presetNames();
    bool loadPreset(const QString& name);
    void savePresetDialog();

signals:
    void learnNoiseRequested(bool fromSelection); // the main window knows the selection
    void dcMeasureRequested();
    void peakCompRequested();
    void message(const QString& text);

private:
    QWidget* buildChannels();
    QWidget* buildNoise();
    QWidget* buildGate();
    QWidget* buildEq();
    QWidget* buildDeEsser();
    QWidget* buildComp();
    QWidget* buildOutput();
    void refresh(); // from the project (undo, load)
    QWidget* buildPresetBar();
    void rebuildPresetList(const QString& select = QString());
    void presetMenu();
    void change(const QString& text, int key, const std::function<void(ChainParams&)>& edit);
    Knob* knob(QWidget* parent, const QString& label, double min, double max, double def, Knob::Scale scale, int decimals,
               const QString& unit, const QString& undoText, int key, double ChainParams::*member);
    PowerSwitch* power(QWidget* parent, const QString& text, const QString& undoText, bool ChainParams::*member);

    Project* m_project;
    QTabWidget* m_tabs;
    QComboBox* m_preset = nullptr;
    QToolButton* m_presetMore = nullptr;
    bool m_refreshing = false;
    std::vector<std::function<void()>> m_refreshers;

    // Channels
    QRadioButton* m_stereo;
    QRadioButton* m_mono;
    QComboBox* m_monoMode;
    QToolButton* m_invL;
    QToolButton* m_invR;
    QToolButton* m_invM;
    QLabel* m_channelNote;
    QLabel* m_dcState = nullptr;
    QLabel* m_peakState = nullptr;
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
