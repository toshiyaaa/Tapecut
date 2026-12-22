// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Dark and light looks (the dark one is the VidDeck Flat / Slimdown family).
// Widgets that paint themselves take their colours from Theme::colors().

#include <QColor>
#include <QLabel>
#include <QObject>
#include <QString>
#include <QVariant>

class QApplication;

namespace Theme {

enum class Mode { System = 0, Dark = 1, Light = 2 };

struct Colors {
    bool dark = true;
    QColor bg, panel, raised, button, inset, border, text, muted, faint, accent, accentDark, onAccent;
    // Waveform and meters
    QColor waveBg, wave, waveFill, waveSel, waveSelFill, clipEdge, fade, cursor, playhead, ruler, rulerText,
        grid, missing, meterBg, meterGreen, meterYellow, meterRed, meterRms;
};

void apply(QApplication& app, Mode mode);
Mode mode();
bool isDark();
const Colors& colors();

// Emits changed() when the look changes (custom-painted widgets repaint).
class Notifier : public QObject {
    Q_OBJECT
public:
    static Notifier* instance();
signals:
    void changed();
};

void setStyleProperty(QWidget* widget, const char* name, const QVariant& value);
QWidget* makePanel(QWidget* parent);
QLabel* makeLabel(const QString& text, const char* role, QWidget* parent);

} // namespace Theme
