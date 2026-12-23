// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The row above the waveform while automation is shown: which setting, on or off, and the chosen point.

#include "../core/Project.h"

#include <QDoubleSpinBox>
#include <QWidget>

class QComboBox;
class QLabel;
class QMenu;
class QToolButton;

namespace tc {

QString autoParamName(int param, const ChainParams& p); // "EQ 3: Frequency"; linked ones: "L/R level"
QString autoValueText(int param, double v);
QColor autoColor();

// ON / OFF, L50 / C / R50, 1.20 kHz ...
class AutoValueBox : public QDoubleSpinBox {
public:
    using QDoubleSpinBox::QDoubleSpinBox;
    void setParam(int param);
    QString textFromValue(double v) const override { return autoValueText(m_param, v); }
    double valueFromText(const QString& text) const override;
    QValidator::State validate(QString&, int&) const override { return QValidator::Acceptable; }
    void stepBy(int steps) override;

private:
    int m_param = 0;
};

class AutomationBar : public QWidget {
    Q_OBJECT
public:
    AutomationBar(Project* project, QWidget* parent);
    int param() const { return m_param; }
    void choose(int param); // one that is linked to L: that of L
    void start();           // shown now: a setting that has a lane, else the gain
    int point() const { return m_point; }
    void setPoint(int index); // chosen in the waveform (-1: none)
    void deletePoints(const std::vector<int>& points); // by their places in the line
    void fillMenu(QMenu* menu); // for the chosen point and the line after it

signals:
    void paramChosen(int param);
    void listChosen(int param); // from the list of the lines: the effects should show it
    void pointChosen(int index);
    void deleteRequested();
    void message(const QString& text);

private:
    void refresh();
    const AutoLane* lane() const { return m_project->lane(m_project->fxPlace(), m_param); }
    void edit(const QString& text, const std::function<void(AutoLane&)>& f, int key = -1);
    void setCurve(int kind);
    Project* m_project;
    int m_param = 0, m_point = -1;
    bool m_busy = false;
    void fillList(QMenu* menu); // the settings that have a line
    QLabel *m_where, *m_name;
    QComboBox* m_curve;
    QToolButton *m_list, *m_on, *m_delete, *m_clear;
    AutoValueBox* m_value;
};

} // namespace tc
