// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Sequences (tabs above the waveform), the heads of the two decks, and the choice whose effects the panel shows.

#include "../core/Project.h"

#include <QAction>
#include <QWidget>

class QLabel;
class QTabBar;
class QToolButton;

namespace tc {

class SequenceBar : public QWidget {
    Q_OBJECT
public:
    SequenceBar(Project* project, QAction* add, QAction* dual, QAction* master, QAction* automation, QWidget* parent);

signals:
    void chosen(int index);
    void renameRequested(int index);
    void menuRequested(int index, const QPoint& at);

private:
    void rebuild();
    Project* m_project;
    QToolButton* m_master;
    QTabBar* m_tabs;
    bool m_busy = false;
};

// A or B, mute, solo
class DeckMeter;

class DeckHead : public QWidget {
    Q_OBJECT
public:
    DeckHead(Project* project, int deck, QWidget* parent);

    // Peaks before [0] and after [1] the effects, linear; the button says which are shown
    void feed(const float (&peaks)[2][2]);
    void idle();
    bool post() const { return m_post; }
    double shownDb(int channel) const;
    void setBypass(bool on); // the effects are off for now
    QToolButton* fxLamp() const { return m_fx; }

signals:
    void chosen();

private:
    void refresh();
    void toggle(bool DeckState::*what, const QString& text);
    Project* m_project;
    int m_deck;
    QToolButton *m_name, *m_mute, *m_solo, *m_tap, *m_fx;
    bool m_bypass = false;
    DeckMeter* m_meter;

public:
    void setReference(double db); // the level that reads 0 VU
    bool m_post = true;
    void showTap();
};

class FxTargetBar : public QWidget {
    Q_OBJECT
public:
    FxTargetBar(Project* project, QWidget* parent);
    void setBypass(bool on);

signals:
    void deckChosen(int deck); // the deck, with its effects
    void message(const QString& text);

private:
    void refresh();
    Project* m_project;
    QToolButton *m_deck[2], *m_block, *m_master, *m_clear;
    bool m_bypass = false;
};

} // namespace tc
