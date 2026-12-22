// SPDX-License-Identifier: GPL-3.0-only
#include "Theme.h"

#include <QApplication>
#include <QFile>
#include <QFont>
#include <QPalette>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleHints>

#include <map>

namespace Theme {

namespace {

Mode g_mode = Mode::System;
Colors g_colors;

Colors darkColors()
{
    Colors c;
    c.dark = true;
    c.bg = QColor(0x12, 0x14, 0x17);
    c.panel = QColor(0x1C, 0x1F, 0x24);
    c.raised = QColor(0x25, 0x29, 0x30);
    c.button = QColor(0x2C, 0x30, 0x38);
    c.inset = QColor(0x16, 0x19, 0x1D);
    c.border = QColor(0x3E, 0x43, 0x4C);
    c.text = QColor(0xE3, 0xE2, 0xE8);
    c.muted = QColor(0xC4, 0xC6, 0xD0);
    c.faint = QColor(0x73, 0x75, 0x7E);
    c.accent = QColor(0x2B, 0xD1, 0xBE);
    c.accentDark = QColor(0x14, 0x85, 0x7A);
    c.onAccent = QColor(0x0E, 0x1A, 0x1C);
    c.waveBg = QColor(0x0E, 0x10, 0x13);
    c.wave = QColor(0x2B, 0xD1, 0xBE);
    c.waveFill = QColor(0x1E, 0x8F, 0x83);
    c.waveSel = QColor(0x0E, 0x10, 0x13);
    c.waveSelFill = QColor(0x2B, 0xD1, 0xBE, 70);
    c.clipEdge = QColor(0xFD, 0xD6, 0x63);
    c.fade = QColor(0xFD, 0xD6, 0x63);
    c.cursor = QColor(0xFF, 0xFF, 0xFF);
    c.playhead = QColor(0xFF, 0x5F, 0x57);
    c.ruler = QColor(0x1C, 0x1F, 0x24);
    c.rulerText = QColor(0xA9, 0xAD, 0xB8);
    c.grid = QColor(0x2A, 0x2E, 0x35);
    c.missing = QColor(0xC5, 0x22, 0x1F);
    c.meterBg = QColor(0x0E, 0x10, 0x13);
    c.meterGreen = QColor(0x34, 0xC7, 0x59);
    c.meterYellow = QColor(0xFD, 0xD6, 0x63);
    c.meterRed = QColor(0xFF, 0x45, 0x3A);
    c.meterRms = QColor(0x2B, 0xD1, 0xBE);
    return c;
}

Colors lightColors()
{
    Colors c;
    c.dark = false;
    c.bg = QColor(0xEC, 0xEE, 0xF1);
    c.panel = QColor(0xFF, 0xFF, 0xFF);
    c.raised = QColor(0xF3, 0xF4, 0xF6);
    c.button = QColor(0xE1, 0xE4, 0xE9);
    c.inset = QColor(0xF7, 0xF8, 0xFA);
    c.border = QColor(0xC9, 0xCE, 0xD6);
    c.text = QColor(0x1C, 0x1F, 0x24);
    c.muted = QColor(0x4A, 0x50, 0x5A);
    c.faint = QColor(0x9A, 0x9F, 0xA8);
    c.accent = QColor(0x0E, 0x8C, 0x80);
    c.accentDark = QColor(0x0E, 0x7A, 0x70);
    c.onAccent = QColor(0xFF, 0xFF, 0xFF);
    c.waveBg = QColor(0xFF, 0xFF, 0xFF);
    c.wave = QColor(0x0E, 0x7A, 0x70);
    c.waveFill = QColor(0x3D, 0xB3, 0xA6);
    c.waveSel = QColor(0xFF, 0xFF, 0xFF);
    c.waveSelFill = QColor(0x0E, 0x8C, 0x80, 55);
    c.clipEdge = QColor(0xC7, 0x7C, 0x02);
    c.fade = QColor(0xC7, 0x7C, 0x02);
    c.cursor = QColor(0x1C, 0x1F, 0x24);
    c.playhead = QColor(0xD9, 0x30, 0x25);
    c.ruler = QColor(0xF3, 0xF4, 0xF6);
    c.rulerText = QColor(0x4A, 0x50, 0x5A);
    c.grid = QColor(0xE3, 0xE6, 0xEA);
    c.missing = QColor(0xD9, 0x30, 0x25);
    c.meterBg = QColor(0x24, 0x27, 0x2D);
    c.meterGreen = QColor(0x34, 0xC7, 0x59);
    c.meterYellow = QColor(0xFD, 0xD6, 0x63);
    c.meterRed = QColor(0xFF, 0x45, 0x3A);
    c.meterRms = QColor(0x2B, 0xD1, 0xBE);
    return c;
}

QString hex(const QColor& c) { return c.name(QColor::HexRgb).toUpper(); }

} // namespace

Notifier* Notifier::instance()
{
    static Notifier n;
    return &n;
}

Mode mode() { return g_mode; }
bool isDark() { return g_colors.dark; }
const Colors& colors() { return g_colors; }

void apply(QApplication& app, Mode m)
{
    g_mode = m;
    bool dark = true;
    if (m == Mode::System)
        dark = QGuiApplication::styleHints()->colorScheme() != Qt::ColorScheme::Light;
    else
        dark = m == Mode::Dark;
    g_colors = dark ? darkColors() : lightColors();
    const Colors& c = g_colors;

    // Title bar and Windows' own dialogs follow the chosen look.
    QGuiApplication::styleHints()->setColorScheme(dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
    QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion")));

    QPalette pal;
    pal.setColor(QPalette::Window, c.bg);
    pal.setColor(QPalette::WindowText, c.text);
    pal.setColor(QPalette::Base, c.inset);
    pal.setColor(QPalette::AlternateBase, c.raised);
    pal.setColor(QPalette::Text, c.text);
    pal.setColor(QPalette::Button, c.button);
    pal.setColor(QPalette::ButtonText, c.text);
    pal.setColor(QPalette::BrightText, dark ? Qt::white : Qt::black);
    pal.setColor(QPalette::Light, c.button);
    pal.setColor(QPalette::Midlight, c.button);
    pal.setColor(QPalette::Mid, c.border);
    pal.setColor(QPalette::Dark, c.border);
    pal.setColor(QPalette::Shadow, c.bg);
    pal.setColor(QPalette::Highlight, c.accentDark);
    pal.setColor(QPalette::HighlightedText, Qt::white);
    pal.setColor(QPalette::Link, c.accent);
    pal.setColor(QPalette::ToolTipBase, c.button);
    pal.setColor(QPalette::ToolTipText, c.text);
    pal.setColor(QPalette::PlaceholderText, c.faint);
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        pal.setColor(QPalette::Disabled, role, c.faint);
    QApplication::setPalette(pal);

    QFont font;
    font.setFamilies({QStringLiteral("Segoe UI"), QStringLiteral("Yu Gothic UI")});
    font.setPointSizeF(9.5);
    QApplication::setFont(font);
    QApplication::setFont(font, "QMenuBar");
    QApplication::setFont(font, "QMenu");
    QApplication::setFont(font, "QMessageBox");

    QFile qss(QStringLiteral(":/theme/tapecut.qss"));
    if (!qss.open(QIODevice::ReadOnly)) {
        qWarning("theme style sheet is missing");
        return;
    }
    QString sheet = QString::fromUtf8(qss.readAll());
    const std::map<QString, QString> tokens = {
        {QStringLiteral("bg"), hex(c.bg)},
        {QStringLiteral("panel"), hex(c.panel)},
        {QStringLiteral("raised"), hex(c.raised)},
        {QStringLiteral("button"), hex(c.button)},
        {QStringLiteral("buttonHover"), hex(dark ? c.button.lighter(118) : c.button.darker(106))},
        {QStringLiteral("buttonPressed"), hex(dark ? c.button.darker(125) : c.button.darker(112))},
        {QStringLiteral("buttonDisabled"), hex(dark ? QColor(0x20, 0x23, 0x28) : QColor(0xEC, 0xEE, 0xF1))},
        {QStringLiteral("inset"), hex(c.inset)},
        {QStringLiteral("border"), hex(c.border)},
        {QStringLiteral("inputBorder"), dark ? QStringLiteral("transparent") : hex(c.border)},
        {QStringLiteral("checkBorder"), hex(dark ? QColor(0x5F, 0x63, 0x6D) : c.border.darker(115))},
        {QStringLiteral("text"), hex(c.text)},
        {QStringLiteral("muted"), hex(c.muted)},
        {QStringLiteral("faint"), hex(c.faint)},
        {QStringLiteral("accent"), hex(c.accent)},
        {QStringLiteral("accentDark"), hex(c.accentDark)},
        {QStringLiteral("accentHover"), hex(c.accentDark.lighter(115))},
        {QStringLiteral("onAccent"), hex(c.onAccent)},
        {QStringLiteral("warn"), dark ? QStringLiteral("#FDD663") : QStringLiteral("#A15C00")},
        {QStringLiteral("sliderHandle"), hex(dark ? c.text : QColor(0xFF, 0xFF, 0xFF))},
        {QStringLiteral("scrollHandle"), hex(dark ? QColor(0x5F, 0x63, 0x6D) : QColor(0xB8, 0xBD, 0xC5))},
        {QStringLiteral("mode"), dark ? QStringLiteral("dark") : QStringLiteral("light")},
    };
    for (const auto& [k, v] : tokens)
        sheet.replace(QLatin1Char('@') + k + QLatin1Char('@'), v);
    app.setStyleSheet(sheet);
    emit Notifier::instance()->changed();
}

void setStyleProperty(QWidget* widget, const char* name, const QVariant& value)
{
    if (widget->property(name) == value)
        return;
    widget->setProperty(name, value);
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

QWidget* makePanel(QWidget* parent)
{
    auto* panel = new QWidget(parent);
    panel->setAttribute(Qt::WA_StyledBackground);
    panel->setProperty("role", QStringLiteral("panel"));
    return panel;
}

QLabel* makeLabel(const QString& text, const char* role, QWidget* parent)
{
    auto* label = new QLabel(text, parent);
    label->setProperty("role", QString::fromLatin1(role));
    return label;
}

} // namespace Theme
