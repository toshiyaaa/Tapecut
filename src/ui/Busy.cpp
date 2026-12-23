// SPDX-License-Identifier: GPL-3.0-only
#include "Busy.h"

#include "../app/Theme.h"

#include <QCoreApplication>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>

namespace tc {

Busy* Busy::instance()
{
    static auto* busy = new Busy;
    return busy;
}

void Busy::set(const QString& key, const QString& text, int perMille, bool now)
{
    Busy* b = instance();
    const auto it = std::find_if(b->m_items.begin(), b->m_items.end(), [&](const Item& i) { return i.key == key; });
    if (it == b->m_items.end())
        b->m_items.push_back({key, text, perMille});
    else if (it->text == text && it->perMille == perMille)
        return;
    else
        it->text = text, it->perMille = perMille;
    emit b->changed(now);
}

void Busy::clear(const QString& key)
{
    Busy* b = instance();
    if (std::erase_if(b->m_items, [&](const Item& i) { return i.key == key; }))
        emit b->changed(false);
}

BusyScope::BusyScope(const QString& key, const QString& text) : m_key(key) { Busy::set(key, text, -1, true); }
BusyScope::~BusyScope() { Busy::clear(m_key); }

// ---------------------------------------------------------------- on screen

BusyLabel::BusyLabel(QWidget* parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("busy"));
    QFont f = font();
    f.setPointSizeF(f.pointSizeF() * 1.1);
    f.setBold(true);
    setFont(f);
    m_timer.setInterval(50);
    connect(&m_timer, &QTimer::timeout, this, [this]() { step(); });
    connect(Busy::instance(), &Busy::changed, this, [this](bool now) { step(now); });
}

QSize BusyLabel::sizeHint() const { return {fontMetrics().height() * 23, fontMetrics().height() + 10}; }

// Short work does not flicker: shown after 0.2 s, and then for 0.7 s at least
void BusyLabel::step(bool now)
{
    const auto& items = Busy::instance()->items();
    if (!items.empty()) {
        if (!m_working)
            m_since.start();
        m_working = true;
        m_text = items.back().text;
        m_perMille = items.back().perMille;
        m_more = int(items.size()) - 1;
        if (!m_shown && (now || m_since.elapsed() >= 200)) {
            m_shown = true;
            m_shownFor.start();
        }
    } else {
        if (m_working && m_perMille >= 0)
            m_perMille = 1000;
        m_working = false;
        m_more = 0;
        if (m_shown && m_shownFor.elapsed() >= 700)
            m_shown = false;
    }
    if (m_working || m_shown) {
        if (!m_timer.isActive())
            m_timer.start();
    } else {
        m_timer.stop();
    }
    ++m_turn;
    if (now)
        repaint();
    else
        update();
}

void BusyLabel::paintEvent(QPaintEvent*)
{
    if (!m_shown)
        return;
    const Theme::Colors& c = Theme::colors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
    QPainterPath frame;
    frame.addRoundedRect(r, r.height() / 2, r.height() / 2);
    p.fillPath(frame, c.meterBg);
    if (m_perMille >= 0) {
        QColor done = c.accent;
        done.setAlpha(90);
        p.save();
        p.setClipPath(frame);
        p.fillRect(QRectF(r.left(), r.top(), r.width() * m_perMille / 1000.0, r.height()), done);
        p.restore();
    }
    p.setPen(QPen(c.accent, 1.5));
    p.drawPath(frame);
    const double d = r.height() - 12; // something turns: it is still working
    p.setPen(QPen(c.accent, 3, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(QRectF(r.left() + 9, r.top() + 6, d, d), -m_turn * 18 * 16, 270 * 16);
    const QString end = (m_perMille >= 0 ? QStringLiteral("%1 %").arg(m_perMille / 10) : QString()) + (m_more > 0 ? QStringLiteral("  +%1").arg(m_more) : QString());
    const int wide = end.isEmpty() ? 0 : fontMetrics().horizontalAdvance(end) + 14;
    QRectF t = r.adjusted(d + 18, 0, -12, 0);
    p.setPen(c.text);
    p.drawText(t, Qt::AlignRight | Qt::AlignVCenter, end);
    t.setRight(t.right() - wide);
    p.drawText(t, Qt::AlignLeft | Qt::AlignVCenter, fontMetrics().elidedText(m_text, Qt::ElideMiddle, int(t.width())));
}

} // namespace tc
