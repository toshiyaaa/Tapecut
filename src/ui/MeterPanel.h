// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Output meters. The kind is chosen at the top of the panel:
//  Digital - sample peak in dBFS on LED bars, peak hold, the highest value and an OVER lamp;
//  VU      - analog VU needle meters (300 ms movement), 0 VU at a chosen dBFS, PEAK lamp.
// Below: phase correlation and goniometer (2CH), and loudness (LUFS).

#include "../dsp/Analysis.h"

#include <QWidget>

class QComboBox;


namespace tc {

class DigitalBars;
class NeedleMeter;
class PhaseView;
class LoudnessView;

class MeterPanel : public QWidget {
    Q_OBJECT
public:
    explicit MeterPanel(QWidget* parent = nullptr);
    void setChannels(int ch);
    void feed(const MeterSnapshot& s); // ~30 times a second while playing
    void idle();                       // not playing: the meters fall back
    // Under kCompactBelow the needles go and VU bars stand at both sides of the digital meter.
    static constexpr int kNarrowest = 172, kCompactBelow = 290;
    bool isCompact() const { return m_compact; }
    void resetHolds();                 // peak numbers, OVER lamps and the integrated loudness

signals:
    void resetLoudness();
    void referenceChanged(double db); // the level that reads 0 VU, for all meters

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    void updateLayout();
    void fitVuRow();
    void nameLevels(); // the texts of the 0 VU choice (shorter when narrow)
    int m_channels = 2;
    bool m_compact = false;
    double m_vuRef = -18;
    QComboBox* m_refBox;
    QWidget* m_vuRow;
    DigitalBars* m_bars;
    NeedleMeter* m_vu[2];
    PhaseView* m_phase;
    LoudnessView* m_loud;
};

} // namespace tc
