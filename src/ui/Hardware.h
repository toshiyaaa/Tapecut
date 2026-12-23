// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Controls and meters drawn like analog studio hardware: rotary knobs, lit push switches,
// needle meters (VU and gain reduction), LED ladders and lamps, front panels with screws,
// and the "?" buttons that open the help for a part of the window.

#include <QAbstractButton>
#include <QElapsedTimer>
#include <QTimer>
#include <QToolButton>
#include <QWidget>

#include <functional>
#include <vector>

class QHBoxLayout;
class QLabel;
class QVBoxLayout;

namespace tc {

// Rotary knob. Drag up / down (Shift: fine), wheel, arrow keys; double-click: default value;
// right-click: type a value. With detents it moves in steps (a stepped switch).
class Knob : public QWidget {
    Q_OBJECT
public:
    enum class Scale { Linear, Log, Meter }; // Meter: that of the level meter, silence at the bottom
    Knob(const QString& label, double min, double max, double def, Scale scale, QWidget* parent);
    void setDetents(const std::vector<double>& values); // stepped knob
    void setFormat(std::function<QString(double)> f) { m_format = std::move(f); update(); }
    void setDecimals(int d, const QString& unit); // simple "12.3 dB" format
    void setBipolar(bool on) { m_bipolar = on; update(); } // the lit arc starts at 0 (gain)
    void setDiameter(int d);
    void setAutomated(bool on) { if (on != m_automated) { m_automated = on; update(); } } // moved by automation: another colour
    void setFader(bool on);              // drawn as a fader, as high as there is room
    void setCompact(bool on) { m_compact = on; updateGeometry(); update(); } // no min / max labels, less height
    void setValue(double v); // no signal
    double value() const { return m_value; }
    QString text(double v) const;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

signals:
    void changed(double v);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    bool event(QEvent*) override;
    void contextMenuEvent(QContextMenuEvent*) override;

private:
    double toNorm(double v) const;   // 0..1
    double fromNorm(double n) const;
    void setNorm(double n, bool emitSignal);
    void step(int steps, bool fine);
    QRectF knobRect() const;

    QString m_label;
    double m_min, m_max, m_def, m_value;
    Scale m_scale;
    std::vector<double> m_detents;
    std::function<QString(double)> m_format;
    int m_decimals = 1;
    QString m_unit;
    bool m_bipolar = false;
    int m_d = 46;
    bool m_compact = false;
    bool m_automated = false;
    int topMargin() const;
    bool m_fader = false;
    QRectF track() const; // of the fader
    void paintFader();
    // drag
    bool m_dragging = false;
    double m_dragNorm = 0;
    int m_dragY = 0;
};

// Lit push switch (like the IN / BYPASS buttons of a processor). Checkable.
class PowerSwitch : public QAbstractButton {
    Q_OBJECT
public:
    PowerSwitch(const QString& text, QWidget* parent);
    QSize sizeHint() const override;
    void setLampColor(const QColor& c) { m_lamp = c; update(); }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QColor m_lamp;
};

// Needle meter with a backlit face.
//  Vu: 0 VU at the reference level, -20..+3 VU, red above 0, PEAK lamp.
//  GainReduction: the needle rests at 0 on the right and moves left as gain is reduced
//                 (0 .. 20 dB), with VU-like movement.
class NeedleMeter : public QWidget {
public:
    enum class Kind { Vu, GainReduction };
    NeedleMeter(Kind kind, const QString& caption, QWidget* parent);
    void setVu(double vuDb);          // Vu: level in VU (0 = reference)
    void setReduction(double db);     // GainReduction: dB (>= 0)
    void setPeak(bool lit);           // Vu: PEAK lamp
    void rest();                      // no signal: the needle falls back
    void setCaption(const QString& c) { m_caption = c; update(); }
    QSize sizeHint() const override { return {220, 128}; }
    int heightForWidth(int w) const override { return int(w * 0.58); }
    bool hasHeightForWidth() const override { return true; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    void animate();
    double posOf(double value) const; // 0..1 along the arc
    Kind m_kind;
    QString m_caption;
    double m_target = 0, m_pos = 0, m_vel = 0; // needle position 0..1 (GainReduction is moved here)
    bool m_peak = false;
    qint64 m_peakTime = 0;
    QTimer m_timer;
    QElapsedTimer m_clock;
    qint64 m_last = 0;
};

// Row or column of LEDs that light from the first step on (gain reduction, attenuation).
class LedLadder : public QWidget {
public:
    LedLadder(const QString& caption, const std::vector<double>& steps, Qt::Orientation o, QWidget* parent);
    void setValue(double db); // instant rise, falls 30 dB a second
    void setColors(const QColor& low, const QColor& high, int firstHigh) { m_low = low; m_high = high; m_firstHigh = firstHigh; update(); }
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QString m_caption;
    std::vector<double> m_steps;
    Qt::Orientation m_orient;
    double m_value = 0;
    QElapsedTimer m_clock;
    qint64 m_last = 0;
    QColor m_low, m_high;
    int m_firstHigh = 1000;
};

// A single lamp with a caption below.
class Lamp : public QWidget {
public:
    Lamp(const QString& caption, const QColor& color, QWidget* parent);
    void setLit(bool on) { if (on != m_on) { m_on = on; update(); } }
    QSize sizeHint() const override { return {54, 34}; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QString m_caption;
    QColor m_color;
    bool m_on = false;
};

// Front panel of one unit: title, switches and "?" at the top, controls below; drawn with screws.
class Faceplate : public QWidget {
public:
    Faceplate(const QString& title, QWidget* parent);
    QHBoxLayout* header() { return m_header; }
    QHBoxLayout* body() { return m_body; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QHBoxLayout* m_header;
    QHBoxLayout* m_body;
};

// Thin vertical line between groups of controls on a faceplate.
QWidget* plateDivider(QWidget* parent);

// "?" button that shows the help for `topic` (res/help/<language>/<topic>.html).
class HelpButton : public QToolButton {
public:
    HelpButton(const QString& topic, QWidget* parent);
};

void showHelp(QWidget* parent, const QString& topic);
QString helpTitle(const QString& topic);

} // namespace tc
