// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// What Tapecut is working on, always told at the bottom of the window: every calculation, reading and
// preparing reports here, whether or not it has a progress window as well.

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <vector>

namespace tc {

class Busy : public QObject { // GUI thread only
    Q_OBJECT
public:
    static Busy* instance();
    // `perMille` < 0: how far it is, is not known. `now`: shown at once (the work holds up the program)
    static void set(const QString& key, const QString& text, int perMille = -1, bool now = false);
    static void clear(const QString& key);
    struct Item { QString key, text; int perMille; };
    const std::vector<Item>& items() const { return m_items; }

signals:
    void changed(bool now);

private:
    std::vector<Item> m_items;
};

// For the time of a block of code that holds up the program
class BusyScope {
public:
    BusyScope(const QString& key, const QString& text);
    ~BusyScope();

private:
    QString m_key;
};

class BusyLabel : public QWidget {
    Q_OBJECT
public:
    explicit BusyLabel(QWidget* parent);
    QString text() const { return m_shown ? m_text : QString(); } // what is on screen
    int percent() const { return m_perMille < 0 ? -1 : m_perMille / 10; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    void step(bool now = false);
    QString m_text;
    int m_perMille = -1, m_more = 0, m_turn = 0;
    bool m_shown = false, m_working = false;
    QElapsedTimer m_since, m_shownFor;
    QTimer m_timer;
};

} // namespace tc
