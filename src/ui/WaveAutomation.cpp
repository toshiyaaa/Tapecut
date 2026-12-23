// SPDX-License-Identifier: GPL-3.0-only
// The automation line over the waveform: drawing it, and its points under the mouse.
#include "WaveformView.h"

#include "../app/Theme.h"
#include "AutomationBar.h"
#include "UiHelpers.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <limits>

namespace tc {

void WaveformView::setAutomation(bool on, int param)
{
    m_autoOn = on;
    m_autoParam = param;
    m_autoPoint = -1;
    m_autoChosen.clear();
    update();
}

void WaveformView::setAutoPoint(int index)
{
    m_autoPoint = index;
    m_autoChosen.clear();
    if (index >= 0)
        m_autoChosen = {index};
    const AutoLane* l = autoLane();
    m_autoCount = l ? l->points.size() : 0;
    update();
}

void WaveformView::choosePoints(std::vector<int> points, int first)
{
    std::sort(points.begin(), points.end());
    points.erase(std::unique(points.begin(), points.end()), points.end());
    setAutoPoint(points.empty() ? -1 : std::find(points.begin(), points.end(), first) != points.end() ? first : points.front());
    m_autoChosen = std::move(points);
    emit autoPointChosen(m_autoPoint);
}

bool WaveformView::boxWanted(const QPoint& pos) const
{
    int64_t from = 0, to = 0;
    int point = -1, line = -1;
    End end;
    Handle h;
    const AutoLane* l = autoLane();
    return m_tool == Tool::Move && !m_noBox && autoSpan(&from, &to) && l && !l->points.empty() && autoRect().contains(pos) && !autoHit(pos, &point, &line) &&
           !handleAt(pos, &h) && !(!isMaster() && edgeAt(pos, &end));
}

void WaveformView::boxDrag(const QPoint& pos)
{
    const AutoLane* l = autoLane();
    if (!l || (pos - m_pressPos).manhattanLength() < 4)
        return;
    const double a = std::min(m_pressFrame, m_start + pos.x() * m_fpp), b = std::max(m_pressFrame, m_start + pos.x() * m_fpp);
    const int top = std::min(m_pressPos.y(), pos.y()), bottom = std::max(m_pressPos.y(), pos.y());
    std::vector<int> in = m_boxBase;
    for (int i = 0; i < int(l->points.size()); ++i)
        if (const AutoPoint& p = l->points[size_t(i)]; double(p.at) >= a && double(p.at) <= b && autoY(p.value) >= top - 3 && autoY(p.value) <= bottom + 3)
            in.push_back(i);
    choosePoints(in, m_autoPoint);
}

const AutoLane* WaveformView::autoLane() const 
{
    return isMaster() && !masterChosen() ? nullptr : m_project->lane(m_project->fxPlace(), m_autoParam, m_deck); // no deck of its own
}

// Where the line is: everywhere, or over the block whose effects are shown
bool WaveformView::autoSpan(int64_t* from, int64_t* to) const
{
    *from = 0;
    *to = m_project->length();
    if (!m_autoOn || *to == 0)
        return false;
    const auto& place = m_project->fxPlace();
    if (isMaster() != masterChosen())
        return false; // the master has a track of its own
    if (place.target != Project::FxTarget::Block)
        return true;
    if (m_project->sequence().active != m_deck)
        return false;
    const auto spans = blockSpans(deckClips());
    const BlockSpan* s = spanOf(spans, place.block);
    if (!s)
        return false;
    *from = s->from;
    *to = s->to;
    return true;
}

QRect WaveformView::autoRect() const { return lanesRect().adjusted(0, 27, 0, -7); }

double WaveformView::autoStill() const
{
    const bool deck = m_project->fxPlace().target == Project::FxTarget::Deck || (m_project->fxPlace().target == Project::FxTarget::Master && !m_project->sequence().dual);
    return autoParams()[size_t(m_autoParam)].get(deck ? deckState().params : m_project->fxParams());
}

double WaveformView::autoY(double value) const
{
    const QRect r = autoRect();
    return r.bottom() - autoParams()[size_t(m_autoParam)].toUnit(value) * r.height();
}

// A point (or -1) and the line after which point (-1: before the first)
bool WaveformView::autoHit(const QPoint& pos, int* point, int* segment) const
{
    *point = *segment = -1;
    int64_t from = 0, to = 0;
    if (m_tool >= Tool::Razor || !autoSpan(&from, &to) || !autoRect().adjusted(0, -8, 0, 8).contains(pos))
        return false;
    const AutoLane* l = autoLane();
    if (l) {
        double best = 9;
        for (int i = 0; i < int(l->points.size()); ++i) {
            const double d = std::hypot((double(l->points[size_t(i)].at) - m_start) / m_fpp - pos.x(), autoY(l->points[size_t(i)].value) - pos.y());
            if (d < best || (d == best && i == m_autoPoint)) {
                best = d;
                *point = i;
            }
        }
    }
    const int64_t t = frameAt(pos.x());
    if (*point >= 0) {
        *segment = *point;
        return true;
    }
    if (t < from || t > to)
        return false;
    *segment = l ? laneSegment(*l, t) : -1;
    const auto y = [&](int x) { return autoY(l ? laneValue(*l, m_start + x * m_fpp) : autoStill()); };
    double lo = 1e9, hi = -1e9;
    for (int x = pos.x() - 3; x <= pos.x() + 3; ++x)
        lo = std::min(lo, y(x)), hi = std::max(hi, y(x));
    return pos.y() >= lo - 5 && pos.y() <= hi + 5;
}

bool WaveformView::autoPress(QMouseEvent* e)
{
    int point = -1, segment = -1;
    if (!m_autoOn)
        return false;
    if (!autoHit(e->pos(), &point, &segment)) {
        const bool box = boxWanted(e->pos()), more = box && (e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier));
        if (m_autoPoint >= 0 && !more)
            choosePoints({}, -1);
        if (!box)
            return false;
        m_boxBase = m_autoChosen;
        m_pressFrame = m_start + e->pos().x() * m_fpp;
        m_drag = Drag::AutoBox;
        return true;
    }
    if (std::vector<int> chosen = m_autoChosen; point >= 0 && (e->modifiers() & Qt::ControlModifier)) { // one more, or one less
        if (!std::erase(chosen, point))
            chosen.push_back(point);
        choosePoints(chosen, point);
        return true;
    }
    const std::vector<int> group = m_autoChosen;
    emit activated();
    const AutoLane* l = autoLane();
    m_autoLane = l ? *l : AutoLane{m_autoParam, 0, true, {}};
    ++m_mergeKey;
    const int count = int(m_autoLane.points.size());
    m_autoMoves.clear();
    m_drag = Drag::AutoPoint;
    if (point < 0 && (e->modifiers() & Qt::AltModifier)) { // bend the line
        m_drag = segment >= 0 && segment + 1 < count && !autoParams()[size_t(m_autoParam)].isSwitch ? Drag::AutoBend : Drag::None;
        point = segment;
    } else if (point < 0 && count > 0 && (e->modifiers() & Qt::ControlModifier)) { // this part of the line
        point = std::max(segment, 0);
        m_autoMoves = {point};
        if (segment >= 0 && segment + 1 < count)
            m_autoMoves.push_back(segment + 1);
    } else if (point < 0) {
        point = addLanePoint(m_autoLane, std::clamp<int64_t>(snap(frameAt(e->pos().x()), e->pos().x()), 0, m_project->length()), autoStill());
        m_project->applyLane(m_project->fxPlace(), tr("Add an automation point"), m_autoLane, m_mergeKey);
    } else if (group.size() > 1 && std::find(group.begin(), group.end(), point) != group.end()) {
        m_autoMoves = group;
    } else if (m_tool != Tool::Move && m_chosen.empty() && hasSelection() && m_autoLane.points[size_t(point)].at >= m_selA && m_autoLane.points[size_t(point)].at <= m_selB) {
        for (int i = 0; i < count; ++i) // all in the time range
            if (m_autoLane.points[size_t(i)].at >= m_selA && m_autoLane.points[size_t(i)].at <= m_selB)
                m_autoMoves.push_back(i);
    }
    if (m_autoMoves.empty())
        m_autoMoves = {point};
    choosePoints(m_autoMoves, point);
    return true;
}

void WaveformView::autoDrag(const QPoint& pos, Qt::KeyboardModifiers modifiers)
{
    if ((pos - m_pressPos).manhattanLength() < 3)
        return;
    const AutoParam& info = autoParams()[size_t(m_autoParam)];
    AutoLane l = m_autoLane;
    if (m_drag == Drag::AutoBend) {
        AutoPoint& p = l.points[size_t(m_autoPoint)];
        const bool up = l.points[size_t(m_autoPoint) + 1].value > p.value;
        const double by = (m_pressPos.y() - pos.y()) / 25.0 * (up ? -1 : 1);
        if (p.curve == AutoCurve::SCurve) {
            p.bend = std::clamp(p.bend - std::abs(m_pressPos.y() - pos.y()) / 25.0 * (m_pressPos.y() > pos.y() ? -1 : 1), 0.0, 12.0);
        } else {
            p.bend = std::clamp((p.curve == AutoCurve::Bend ? p.bend : 0) + by, -12.0, 12.0);
            p.curve = AutoCurve::Bend;
        }
        m_project->applyLane(m_project->fxPlace(), tr("Bend the automation line"), l, m_mergeKey);
        return;
    }
    int dx = pos.x() - m_pressPos.x(), dy = m_pressPos.y() - pos.y();
    if (modifiers & Qt::ShiftModifier) // straight across or straight up
        (std::abs(dx) > std::abs(dy) ? dy : dx) = 0;
    int64_t from = 0, to = 0;
    autoSpan(&from, &to);
    const int first = m_autoMoves.front();
    int64_t dt = int64_t(std::llround(dx * m_fpp));
    if (dx != 0 && m_autoMoves.size() == 1) {
        const int64_t t = l.points[size_t(first)].at + dt;
        dt += snap(std::max<int64_t>(0, t), xOf(double(t))) - std::max<int64_t>(0, t);
    }
    // None of them passes a point that stays
    int64_t least = std::numeric_limits<int64_t>::min(), most = std::numeric_limits<int64_t>::max();
    for (size_t k = 0; k < m_autoMoves.size(); ++k) {
        const int i = m_autoMoves[k], count = int(l.points.size());
        const int64_t at = l.points[size_t(i)].at;
        const bool before = k > 0 && m_autoMoves[k - 1] == i - 1, after = k + 1 < m_autoMoves.size() && m_autoMoves[k + 1] == i + 1;
        if (!before)
            least = std::max(least, (i > 0 ? std::max(from, l.points[size_t(i) - 1].at) : from) - at);
        if (!after)
            most = std::min(most, (i + 1 < count ? std::min(to, l.points[size_t(i) + 1].at) : to) - at);
    }
    dt = least > most ? 0 : std::clamp(dt, least, most);
    for (int i : m_autoMoves) {
        AutoPoint& p = l.points[size_t(i)];
        p.at += dt;
        if (dy != 0)
            p.value = info.fromUnit(info.toUnit(p.value) + double(dy) / autoRect().height());
    }
    const AutoPoint& shown = l.points[size_t(std::clamp(m_autoPoint, 0, int(l.points.size()) - 1))];
    m_tag = QStringLiteral("%1   %2").arg(autoValueText(m_autoParam, shown.value), timeText(shown.at, m_project->rate()));
    m_project->applyLane(m_project->fxPlace(), m_autoMoves.size() > 1 ? tr("Move the automation line") : tr("Move the automation point"), l, m_mergeKey);
}

void WaveformView::drawAutomation(QPainter& p)
{
    int64_t from = 0, to = 0;
    if (!autoSpan(&from, &to))
        return;
    const Theme::Colors& c = Theme::colors();
    const AutoLane* l = autoLane();
    const bool works = l && l->on;
    const QColor color = works ? autoColor() : c.muted;
    p.save();
    p.setClipRect(lanesRect());
    p.setRenderHint(QPainter::Antialiasing);
    const int x0 = std::max(0, xOf(double(from))), x1 = std::min(width(), xOf(double(to)));
    QPainterPath path;
    for (int x = x0; x <= x1; ++x) {
        const double y = autoY(l ? laneValue(*l, m_start + x * m_fpp) : autoStill());
        if (x == x0)
            path.moveTo(x, y);
        else
            path.lineTo(x, y);
    }
    QColor under = c.waveBg;
    // Which setting this is
    QFont f = font();
    f.setPointSizeF(9);
    f.setBold(true);
    p.setFont(f);
    const ChainParams still = m_project->fxParams();
    QString name = autoParamName(m_autoParam, still);
    if (l && !l->on)
        name += QStringLiteral(" (OFF)");
    QRect tag(0, 0, p.fontMetrics().horizontalAdvance(name) + 12, p.fontMetrics().height() + 2);
    tag.moveTopLeft(QPoint(std::max(28, x0 + 28), lanesRect().bottom() - tag.height() - 1));
    under.setAlpha(210);
    p.fillRect(tag, under);
    p.setPen(color);
    p.drawText(tag, Qt::AlignCenter, name);
    under.setAlpha(170);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(under, 5));
    p.drawPath(path);
    p.setPen(QPen(color, 2, works ? Qt::SolidLine : Qt::DashLine));
    p.drawPath(path);
    if (l)
        for (int i = 0; i < int(l->points.size()); ++i) {
            const AutoPoint& a = l->points[size_t(i)];
            const double x = (double(a.at) - m_start) / m_fpp;
            if (x < -8 || x > width() + 8)
                continue;
            const bool chosen = std::find(m_autoChosen.begin(), m_autoChosen.end(), i) != m_autoChosen.end();
            p.setPen(QPen(chosen ? c.text : c.waveBg, chosen ? 2 : 1.5));
            p.setBrush(color);
            p.drawEllipse(QPointF(x, autoY(a.value)), chosen ? 6.5 : 5, chosen ? 6.5 : 5);
        }
    if (m_drag == Drag::AutoBox && (m_mousePos - m_pressPos).manhattanLength() >= 4) {
        QColor fill = color;
        fill.setAlpha(45);
        p.setBrush(fill);
        p.setPen(QPen(color, 1.5, Qt::DashLine));
        p.drawRect(QRectF(QPointF((m_pressFrame - m_start) / m_fpp, m_pressPos.y()), QPointF(m_mousePos)).normalized());
    }
    p.restore();
}

} // namespace tc
