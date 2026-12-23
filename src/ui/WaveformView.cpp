// SPDX-License-Identifier: GPL-3.0-only
#include "WaveformView.h"

#include "../core/TimeShift.h"

#include "../app/AppSettings.h"
#include "../app/Icons.h"
#include "../app/Theme.h"
#include "BlockPanel.h"

#include <QContextMenuEvent>
#include <QFileInfo>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QWheelEvent>

#include <utility>

#include <algorithm>
#include <cmath>

namespace tc {

namespace {
constexpr int kRulerH = 24;
constexpr int kHeaderH = 20;
constexpr int kHandle = 9;
constexpr int kSnapPx = 7;
} // namespace

WaveformView::WaveformView(Project* project, int deck, QWidget* parent, MasterSound* master)
    : QWidget(parent), m_project(project), m_deck(deck), m_rulerH(deck == 0 ? kRulerH : 0), m_master(master)
{
    if (master)
        connect(master, &MasterSound::updated, this, [this]() {
            m_colsValid = false;
            update();
        });
    connect(project, &Project::fxPlaceChanged, this, [this]() { setAutoPoint(-1); });
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumHeight(110);
    setAttribute(Qt::WA_OpaquePaintEvent);
    connect(project, &Project::changed, this, [this]() {
        m_colsValid = false;
        clampView();
        if (!m_autoChosen.empty() && m_drag != Drag::AutoPoint && m_drag != Drag::AutoBend)
            if (const AutoLane* l = autoLane(); !l || l->points.size() != m_autoCount)
                choosePoints({}, -1); // not the same points any more (undo)
        update();
    });
    connect(Theme::Notifier::instance(), &Theme::Notifier::changed, this, qOverload<>(&QWidget::update));
    m_scrollTimer.setInterval(40);
    connect(&m_scrollTimer, &QTimer::timeout, this, &WaveformView::autoScroll);
}

QRect WaveformView::lanesRect() const
{
    return QRect(0, m_rulerH, width(), height() - m_rulerH);
}

int64_t WaveformView::frameAt(int x) const
{
    return std::max<int64_t>(0, int64_t(std::llround(m_start + x * m_fpp)));
}

int WaveformView::xOf(double frame) const
{
    return int(std::floor((frame - m_start) / m_fpp));
}

void WaveformView::setView(double start, double fpp)
{
    m_fpp = std::clamp(fpp, 1.0 / 32.0, 1e7);
    m_start = start;
    clampView();
    m_colsValid = false;
    if (!m_paging && m_playhead >= 0)
        m_away = m_playhead < m_start || m_playhead > m_start + m_fpp * laneWidth();
    update();
    emit viewChanged();
}

void WaveformView::clampView()
{
    const double len = double(m_project->length());
    const double visible = m_fpp * std::max(1, laneWidth());
    const double maxStart = std::max(0.0, len - visible * (m_moving ? 0.05 : 0.5)); // there is room after the end
    m_start = std::clamp(m_start, 0.0, maxStart);
}

void WaveformView::zoomBy(double factor, double anchor)
{
    const double ax = (anchor - m_start) / m_fpp;
    const double fpp = std::clamp(m_fpp / factor, 1.0 / 32.0, std::max(256.0, double(m_project->length()) / std::max(1, width()) * 3));
    setView(anchor - ax * fpp, fpp);
}

void WaveformView::zoomFit()
{
    const double len = double(std::max<int64_t>(m_project->length(), m_project->rate()));
    setView(0, len / std::max(1, laneWidth() - 2));
}

void WaveformView::zoomToSelection()
{
    if (!hasSelection())
        return;
    const double len = double(m_selB - m_selA);
    const double fpp = len / std::max(1, laneWidth()) * 1.1;
    setView(m_selA - len * 0.05, fpp);
}

void WaveformView::scrollToFrame(int64_t t)
{
    const double visible = m_fpp * laneWidth();
    if (t < m_start || t > m_start + visible * 0.95)
        setView(double(t) - visible * 0.05, m_fpp);
}

void WaveformView::setVerticalZoom(double z)
{
    z = std::clamp(z, 1.0, 256.0);
    if (std::abs(z - 1.0) < 0.01)
        z = 1.0;
    if (z == m_vzoom)
        return;
    m_vzoom = z;
    update();
    emit verticalZoomChanged(m_vzoom);
}

void WaveformView::zoomVerticalStep(int steps)
{
    // In 3 dB steps, landing on whole steps so the scale reads in round numbers.
    const double db = 20.0 * std::log10(m_vzoom);
    const double next = (std::round(db / 3.0) + steps) * 3.0;
    setVerticalZoom(std::pow(10.0, next / 20.0));
}

void WaveformView::fitVertical()
{
    if (m_project->length() == 0)
        return;
    ensureColumns();
    float peak = 0;
    for (int l = 0; l < m_cols.lanes; ++l)
        for (size_t x = 0; x < m_cols.mn[l].size(); ++x)
            peak = std::max({peak, std::abs(m_cols.mn[l][x]), std::abs(m_cols.mx[l][x])});
    if (peak <= 1e-6f)
        return;
    setVerticalZoom(0.95 / peak);
    emit message(tr("Vertical zoom fitted to the loudest part on screen (%1 dBFS).").arg(QString::number(20.0 * std::log10(peak), 'f', 1).replace(QLatin1Char('-'), QChar(0x2212))));
}

void WaveformView::drawLevelScale(QPainter& p, int y0, int laneH, double half, bool labels)
{
    // dBFS marks along the left edge; more appear as the zoom goes up.
    const Theme::Colors& c = Theme::colors();
    const double mid = y0 + laneH / 2.0;
    QFont f = font();
    f.setPointSizeF(7.5);
    p.setFont(f);
    const QFontMetrics fm(f);
    double lastY = -1e9;
    for (int db : {0, -3, -6, -9, -12, -18, -24, -30, -36, -42, -48, -54, -60, -72, -84}) {
        const double a = std::pow(10.0, db / 20.0) * half;
        if (a > laneH / 2.0 - 1)
            continue;               // off the lane
        if (a < 10)
            break;                  // too close to the centre line
        if (std::abs(mid - a - lastY) < 15)
            continue;               // keep the labels apart
        lastY = mid - a;
        if (!labels) {
            p.setPen(QPen(c.grid, 1, db == 0 ? Qt::SolidLine : Qt::DotLine));
            p.drawLine(QPointF(0, mid - a), QPointF(width(), mid - a));
            p.drawLine(QPointF(0, mid + a), QPointF(width(), mid + a));
            continue;
        }
        const QString t = db == 0 ? QStringLiteral("0") : QString::number(db).replace(QLatin1Char('-'), QChar(0x2212));
        p.setPen(db == 0 ? c.meterRed : c.faint);
        for (double y : {mid - a, mid + a}) {
            if (y < y0 + 16)
                continue;           // under the channel name
            const QRectF box(2, y - fm.height() / 2.0, fm.horizontalAdvance(t) + 6, fm.height());
            QColor bg = c.waveBg;
            bg.setAlpha(200);
            p.fillRect(box, bg);
            p.drawText(box, Qt::AlignCenter, t);
        }
    }
}

int64_t WaveformView::reach() const { return m_project->length() == 0 ? 0 : std::max<int64_t>(m_project->length(), 24LL * 3600 * m_project->rate()); }
bool WaveformView::hasSelection() const { return m_selB > m_selA && m_selA < m_project->length(); }

void WaveformView::setSelection(int64_t a, int64_t b)
{
    a = std::clamp<int64_t>(a, 0, reach());
    b = std::clamp<int64_t>(b, 0, reach());
    if (b < a)
        std::swap(a, b);
    if (a < m_project->length()) // either of the program or after it
        b = std::min(b, m_project->length());
    if (a == m_selA && b == m_selB)
        return;
    m_selA = a;
    m_selB = b;
    m_cursorNewer = false;
    update();
    emit selectionChanged();
}

void WaveformView::setCursorFrame(int64_t t)
{
    t = std::clamp<int64_t>(t, 0, reach());
    m_cursorNewer = true;
    if (t == m_cursor)
        return;
    m_cursor = t;
    update();
    emit cursorMoved(t);
}

void WaveformView::setPlayhead(int64_t t)
{
    if (t == m_playhead)
        return;
    m_playhead = t;
    const double visible = m_fpp * laneWidth();
    if (t < 0 || (t >= m_start && t <= m_start + visible))
        m_away = false;
    if (t >= 0 && m_follow && !m_away && m_drag == Drag::None && (t > m_start + visible * 0.98 || t < m_start)) {
        m_paging = true;
        setView(double(t) - visible * 0.02, m_fpp); // page along
        m_paging = false;
    }
    update();
}

int64_t WaveformView::snap(int64_t t, int x) const
{
    if (QGuiApplication::keyboardModifiers() & Qt::AltModifier)
        return t;
    int64_t best = t;
    int bestDist = kSnapPx + 1;
    const auto consider = [&](int64_t c) {
        const int d = std::abs(xOf(double(c)) - x);
        if (d < bestDist) {
            bestDist = d;
            best = c;
        }
    };
    int64_t pos = 0;
    for (const Clip& c : deckClips()) {
        consider(pos);
        pos += c.length;
    }
    consider(pos);
    consider(m_cursor);
    if (m_playhead >= 0)
        consider(m_playhead);
    return best;
}

bool WaveformView::handleAt(const QPoint& p, Handle* h) const
{
    const QRect lanes = lanesRect();
    if (p.y() < lanes.top() || p.y() > lanes.top() + kHeaderH + 6)
        return false;
    const ClipList& clips = deckClips();
    int64_t start = 0;
    int bestDist = kHandle;
    bool found = false;
    for (int i = 0; i < int(clips.size()); ++i) {
        const Clip& c = clips[size_t(i)];
        const int64_t end = start + c.length;
        if (c.block != kGapBlock && xOf(double(end)) >= -kHandle && xOf(double(start)) <= width() + kHandle && xOf(double(end)) - xOf(double(start)) >= 3 * kHandle) {
            if (c.fadeInOffset == 0) {
                const int x = xOf(double(start + std::min(c.fadeIn, c.length)));
                if (std::abs(p.x() - x) < bestDist) {
                    bestDist = std::abs(p.x() - x);
                    *h = Handle{i, true, x};
                    found = true;
                }
            }
            if (c.fadeOutOffset == 0) {
                const int x = xOf(double(end - std::min(c.fadeOut, c.length)));
                if (std::abs(p.x() - x) < bestDist) {
                    bestDist = std::abs(p.x() - x);
                    *h = Handle{i, false, x};
                    found = true;
                }
            }
        }
        start = end;
    }
    return found;
}

void WaveformView::ensureColumns()
{
    if (m_colsValid && m_colsStart == m_start && m_colsFpp == m_fpp && m_colsWidth == width())
        return;
    if (isMaster()) {
        m_master->look(int64_t(m_start) - 1, int64_t(m_start + width() * m_fpp) + 2, m_fpp < 128);
        m_cols = masterColumns(*m_master, *m_project->playPlan(), trackParams(), m_start, m_fpp, width());
    } else {
        m_cols = computeColumns(*m_project->deckPlan(m_deck), deckState().params, m_start, m_fpp, width());
    }
    m_colsStart = m_start;
    m_colsFpp = m_fpp;
    m_colsWidth = width();
    m_colsValid = true;
}

void WaveformView::resizeEvent(QResizeEvent*)
{
    m_colsValid = false;
    clampView();
    emit viewChanged();
}

// ---------------------------------------------------------------- painting

void WaveformView::drawRuler(QPainter& p)
{
    const Theme::Colors& c = Theme::colors();
    p.fillRect(0, 0, width(), m_rulerH, c.ruler);
    const int rate = m_project->rate();
    static const double steps[] = {0.0005, 0.001, 0.002, 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600};
    double step = 3600;
    for (double s : steps)
        if (s * rate / m_fpp >= 90) {
            step = s;
            break;
        }
    QFont f = font();
    f.setPointSizeF(8.0);
    p.setFont(f);
    const double t0 = m_start / rate, t1 = (m_start + width() * m_fpp) / rate;
    for (double t = std::floor(t0 / step) * step; t <= t1 + step; t += step) {
        const int x = xOf(t * rate);
        if (x < -100 || x > width() + 100)
            continue;
        p.setPen(c.rulerText);
        p.drawLine(x, m_rulerH - 8, x, m_rulerH);
        for (int k = 1; k < 5; ++k) {
            const int xs = xOf((t + step * k / 5.0) * rate);
            p.drawLine(xs, m_rulerH - 3, xs, m_rulerH);
        }
        QString label;
        const int64_t ms = int64_t(std::llround(t * 1000.0));
        if (step < 1.0)
            label = timeText(int64_t(std::llround(t * rate)), rate, true);
        else
            label = timeText(ms * rate / 1000, rate, false);
        p.drawText(x + 3, 2, 120, m_rulerH - 8, Qt::AlignLeft | Qt::AlignVCenter, label);
    }
    p.setPen(c.grid);
    p.drawLine(0, m_rulerH - 1, width(), m_rulerH - 1);
}

void WaveformView::drawClips(QPainter& p, const QRect& lanes)
{
    const Theme::Colors& c = Theme::colors();
    if (isMaster()) { // no clips: only what it is
        QFont f = font();
        f.setPointSizeF(8.5);
        f.setBold(true);
        p.setFont(f);
        p.setPen(c.muted);
        p.drawText(QRect(8, lanes.top(), width() - 16, kHeaderH - 1), Qt::AlignLeft | Qt::AlignVCenter,
                   p.fontMetrics().elidedText(tr("Master: the sound of deck A and B, after their effects"), Qt::ElideRight, width() - 16));
        return;
    }
    const RenderPlanPtr plan = m_project->deckPlan(m_deck);
    const auto& items = plan->items();
    const ClipList& clips = deckClips();
    const int top = lanes.top() + kHeaderH, bottom = lanes.bottom();
    QFont f = font();
    f.setPointSizeF(8.0);
    p.setFont(f);
    for (int i = 0; i < int(items.size()) && i < int(clips.size()); ++i) {
        const auto& it = items[size_t(i)];
        const Clip& clip = clips[size_t(i)];
        const int x0 = xOf(double(it.start)), x1 = xOf(double(it.start + clip.length));
        if (x1 < -20 || x0 > width() + 20)
            continue;
        // Header: clip edge marks, gain, file name when wide
        p.setPen(QPen(c.clipEdge, 1));
        if (i > 0)
            p.drawLine(x0, lanes.top(), x0, bottom);
        QString label;
        if (it.missing) {
            label = tr("Missing file");
        } else if (it.src && x1 - x0 > 160) {
            if (it.src->shift) // the names are those of the blocks
                label = QStringLiteral("%1 %").arg(it.src->shift->speedPercent(), 0, 'f', 1);
        } else if (!it.src && x1 - x0 > 80 && clip.block != kGapBlock) {
            label = tr("Silence");
        }
        if (std::abs(clip.gainDb) > 0.005)
            label += (label.isEmpty() ? QString() : QStringLiteral("  ")) + QStringLiteral("%1%2 dB").arg(clip.gainDb > 0 ? QStringLiteral("+") : QString()).arg(clip.gainDb, 0, 'f', 1);
        if (!label.isEmpty() && x1 - x0 > 40) {
            p.setPen(c.muted);
            const int x = std::max(x0, 0) + 8;
            p.drawText(QRect(x, top + 1, std::min(x1, width()) - x - 8, 15), Qt::AlignLeft | Qt::AlignVCenter,
                       p.fontMetrics().elidedText(label, Qt::ElideRight, std::max(0, x1 - x0 - 16)));
        }
        // Crossfade region
        if (it.pre > 0) {
            const int xa = xOf(double(it.start - it.pre)), xb = xOf(double(it.start + it.pre));
            QColor fill = c.fade;
            fill.setAlpha(m_hoverFade == i ? 90 : 40);
            p.fillRect(QRect(QPoint(xa, top), QPoint(xb, bottom)), fill);
            p.setPen(QPen(c.fade, m_hoverFade == i ? 2 : 1.2));
            QPainterPath up, down; // as the curve goes
            const int h = bottom - top, from = std::max(xa, -2), to = std::min(xb, width() + 2);
            for (int x = from; x <= to; ++x) {
                const double u = xb > xa ? double(x - xa) / (xb - xa) : 0;
                const QPointF in(x, bottom - fadeCurve(it.preShape, u) * h), out(x, bottom - fadeCurve(it.preShape, 1 - u) * h);
                x == from ? up.moveTo(in) : up.lineTo(in);
                x == from ? down.moveTo(out) : down.lineTo(out);
            }
            p.drawPath(up);
            p.drawPath(down);
        }
        // Fade curves
        const auto drawFade = [&](bool in) {
            const int64_t inside = in ? std::min(clip.fadeIn - clip.fadeInOffset, clip.length) : std::min(clip.fadeOut - clip.fadeOutOffset, clip.length);
            if ((in ? clip.fadeIn : clip.fadeOut) <= 0 || inside <= 0)
                return;
            const int64_t a = in ? it.start : it.start + clip.length - inside;
            const int64_t b = a + inside;
            const int xa = std::max(-2, xOf(double(a))), xb = std::min(width() + 2, xOf(double(b)));
            if (xb <= xa)
                return;
            QPainterPath path;
            QPainterPath shade;
            const int h = bottom - top;
            for (int x = xa; x <= xb; ++x) {
                const int64_t t = std::clamp<int64_t>(frameAt(x), a, b - 1);
                double g;
                if (in)
                    g = fadeCurve(clip.fadeInShape, double(t - it.start + clip.fadeInOffset) / double(clip.fadeIn));
                else
                    g = fadeCurve(clip.fadeOutShape, double(it.start + clip.length - t + clip.fadeOutOffset - 1) / double(clip.fadeOut));
                const double y = bottom - g * h;
                if (x == xa) {
                    path.moveTo(x, y);
                    shade.moveTo(x, top);
                    shade.lineTo(x, y);
                } else {
                    path.lineTo(x, y);
                    shade.lineTo(x, y);
                }
            }
            shade.lineTo(xb, top);
            shade.closeSubpath();
            QColor dim = c.waveBg;
            dim.setAlpha(110);
            p.fillPath(shade, dim);
            p.setPen(QPen(c.fade, 1.6));
            p.drawPath(path);
        };
        drawFade(true);
        drawFade(false);
        // Handles (only where the fade starts / ends in this clip)
        if (x1 - x0 >= 3 * kHandle && clip.block != kGapBlock) {
            const auto drawHandle = [&](int x, bool active) {
                const QRect r(x - kHandle / 2, lanes.top() + (kHeaderH - kHandle) / 2, kHandle, kHandle);
                p.setPen(QPen(c.fade, 1.2));
                p.setBrush(active ? QBrush(c.fade) : QBrush(c.waveBg));
                p.drawRect(r);
                p.setBrush(Qt::NoBrush);
            };
            if (clip.fadeInOffset == 0)
                drawHandle(xOf(double(it.start + std::min(clip.fadeIn, clip.length))), clip.fadeIn > 0);
            if (clip.fadeOutOffset == 0)
                drawHandle(xOf(double(it.start + clip.length - std::min(clip.fadeOut, clip.length))), clip.fadeOut > 0);
        }
    }
}

void WaveformView::paintEvent(QPaintEvent*)
{
    const Theme::Colors& c = Theme::colors();
    QPainter p(this);
    p.fillRect(rect(), c.waveBg);
    drawRuler(p);
    const QRect lanes = lanesRect();
    const int64_t len = m_project->length();
    if (len == 0) {
        p.setPen(c.muted);
        QFont f = font();
        f.setPointSizeF(11);
        p.setFont(f);
        if (!isMaster())
            p.drawText(lanes, Qt::AlignCenter, tr("Drop WAV, AIFF or MP3 files here, or use File > Import (Ctrl+I)."));
        return;
    }
    ensureColumns();
    const int nl = m_cols.lanes;
    const int waveTop = lanes.top() + kHeaderH;
    const int laneH = (lanes.bottom() - waveTop) / nl;

    drawBlocks(p, lanes, false);
    // Selection
    if (hasRange()) {
        const int xa = std::max(-1, xOf(double(m_selA))), xb = std::min(width() + 1, xOf(double(m_selB)));
        p.fillRect(QRect(QPoint(xa, lanes.top()), QPoint(xb, lanes.bottom())), c.waveSelFill);
    }
    // Area after the end
    const int xe = xOf(double(len));
    if (xe < width()) {
        QColor after = c.grid;
        after.setAlpha(c.dark ? 120 : 160);
        p.fillRect(QRect(QPoint(std::max(0, xe), lanes.top()), QPoint(width(), lanes.bottom())), after);
    }

    for (int l = 0; l < nl; ++l) {
        const int y0 = waveTop + l * laneH;
        const double mid = y0 + laneH / 2.0;
        const double half = (laneH / 2.0 - 2) * m_vzoom;
        p.setPen(c.grid);
        p.drawLine(0, int(mid), width(), int(mid));
        drawLevelScale(p, y0, laneH, half, false);
        if (l > 0) {
            p.setPen(c.border);
            p.drawLine(0, y0, width(), y0);
        }
        // Channel name
        p.setPen(c.faint);
        QFont f = font();
        f.setPointSizeF(8);
        f.setBold(true);
        p.setFont(f);
        p.drawText(QRect(6, y0 + 2, 40, 14), Qt::AlignLeft, nl == 1 ? QStringLiteral("1CH") : (l == 0 ? QStringLiteral("L") : QStringLiteral("R")));

        p.save();
        p.setClipRect(QRect(0, y0, width(), laneH));
        const int64_t a = std::max<int64_t>(0, int64_t(m_start) - 1), b = std::max(a, std::min<int64_t>(len, int64_t(m_start + width() * m_fpp) + 2));
        const float* mixed = isMaster() && m_fpp < 1.0 ? m_master->samples(a, b) : nullptr;
        if (m_fpp < 1.0 && (!isMaster() || mixed)) {
            // Sample level: a line through the samples
            std::vector<float> L(size_t(std::max<int64_t>(1, b - a))), R(L.size());
            if (mixed)
                for (int64_t i = 0; i < b - a; ++i)
                    L[size_t(i)] = mixed[i * 2], R[size_t(i)] = mixed[i * 2 + 1];
            else
                m_project->deckPlan(m_deck)->render(a, int(b - a), L.data(), R.data());
            const ChainParams& prm = trackParams();
            const ChainParams::Matrix stage = prm.channelMatrix();
            QPainterPath path;
            for (int64_t t = a; t < b; ++t) {
                float v;
                float lv = L[size_t(t - a)], rv = R[size_t(t - a)];
                stage.apply(lv, rv);
                if (nl == 1) {
                    v = prm.monoMode == MonoMode::Mix ? 0.5f * (lv + rv) : prm.monoMode == MonoMode::Left ? lv : rv;
                    if (prm.invertMono) v = -v;
                } else {
                    v = l == 0 ? lv : rv;
                }
                const double x = (double(t) - m_start) / m_fpp;
                const double y = mid - std::clamp(double(v) * half, -laneH / 2.0, laneH / 2.0);
                if (t == a) path.moveTo(x, y); else path.lineTo(x, y);
                if (m_fpp < 0.25)
                    p.fillRect(QRectF(x - 1.5, y - 1.5, 3, 3), c.wave);
            }
            p.setPen(QPen(c.wave, 1.2));
            p.drawPath(path);
        } else {
            p.setPen(c.wave);
            for (int x = 0; x < width(); ++x) {
                if (m_cols.silent[size_t(x)])
                    continue;
                const double mn = std::clamp(double(m_cols.mn[l][size_t(x)]) * half, -laneH / 2.0, laneH / 2.0);
                const double mx = std::clamp(double(m_cols.mx[l][size_t(x)]) * half, -laneH / 2.0, laneH / 2.0);
                p.drawLine(QPointF(x + 0.5, mid - mx), QPointF(x + 0.5, mid - mn + 0.01));
            }
        }
        drawLevelScale(p, y0, laneH, half, true);
        p.restore();
    }
    // Missing files: red hatch
    {
        int run = -1;
        QBrush hatch(c.missing, Qt::BDiagPattern);
        for (int x = 0; x <= width(); ++x) {
            const bool m = x < width() && m_cols.missing[size_t(x)];
            if (m && run < 0)
                run = x;
            if (!m && run >= 0) {
                p.fillRect(QRect(QPoint(run, waveTop), QPoint(x, lanes.bottom())), hatch);
                run = -1;
            }
        }
    }

    drawBlocks(p, lanes, true);
    drawClips(p, lanes);
    drawEnds(p, lanes);
    drawMovedBlocks(p, lanes);
    drawClickMarks(p, lanes);
    drawMarkers(p, lanes);
    drawAutomation(p);
    if (m_drag == Drag::Zoom) {
        const QRect r(QPoint(std::min(m_pressPos.x(), m_mousePos.x()), lanes.top()), QPoint(std::max(m_pressPos.x(), m_mousePos.x()), lanes.bottom() - 1));
        QColor fill = c.accent;
        fill.setAlpha(50);
        p.fillRect(r, fill);
        p.setPen(QPen(c.accent, 1));
        p.drawRect(r);
    }
    if (m_hoverX >= 0) { // here the scissors cut
        p.setPen(QPen(c.playhead, 1));
        p.drawLine(m_hoverX, lanes.top(), m_hoverX, lanes.bottom());
    }

    // Selection edges
    if (hasSelection()) {
        p.setPen(QPen(c.accent, 1));
        p.drawLine(xOf(double(m_selA)), lanes.top(), xOf(double(m_selA)), lanes.bottom());
        p.drawLine(xOf(double(m_selB)), lanes.top(), xOf(double(m_selB)), lanes.bottom());
    }
    // Cursor
    {
        const int x = xOf(double(m_cursor));
        p.setPen(QPen(c.cursor, 1, Qt::DashLine));
        p.drawLine(x, 0, x, height());
    }
    // Playhead
    if (m_playhead >= 0) {
        const int x = xOf(double(m_playhead));
        p.setPen(QPen(c.playhead, 1.5));
        p.drawLine(x, 0, x, height());
        p.setBrush(c.playhead);
        p.setPen(Qt::NoPen);
        p.drawPolygon(QPolygon({QPoint(x - 6, 0), QPoint(x + 6, 0), QPoint(x, 8)}));
    }
    if (const Sequence& q = m_project->sequence(); q.dual) {
        const bool solo = q.decks[0].solo || q.decks[1].solo;
        const bool quiet = !isMaster() && (deckState().mute || (solo && !deckState().solo));
        const bool chosen = masterChosen() ? isMaster() : q.active == m_deck;
        QColor veil = c.waveBg;
        veil.setAlpha(quiet ? 150 : chosen ? 0 : 70);
        p.fillRect(lanes, veil);
        if (chosen || m_dropHere) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(c.accent, m_dropHere ? 4 : 2));
            p.drawRect(QRect(1, 1, width() - 2, height() - 2));
        }
    }
    if (!m_speedTag.isEmpty()) {
        QFont f = font();
        f.setPointSizeF(15);
        f.setBold(true);
        p.setFont(f);
        QRect tag(0, 0, p.fontMetrics().horizontalAdvance(m_speedTag) + 28, p.fontMetrics().height() + 10);
        tag.moveTopLeft(QPoint(lanes.center().x() - tag.width() / 2, lanes.top() + kHeaderH + 6));
        p.fillRect(tag, c.accent);
        p.setPen(c.onAccent);
        p.drawText(tag, Qt::AlignCenter, m_speedTag);
    }
    if (!m_tag.isEmpty() && m_drag != Drag::None) {
        QFont f = font();
        f.setPointSizeF(11);
        f.setBold(true);
        p.setFont(f);
        QRect tag(0, 0, p.fontMetrics().horizontalAdvance(m_tag) + 16, p.fontMetrics().height() + 8);
        tag.moveTopLeft(QPoint(std::clamp(m_mousePos.x() + 14, 4, std::max(4, width() - tag.width() - 4)), lanes.top() + kHeaderH + 6));
        p.fillRect(tag, c.waveBg);
        p.setPen(QPen(c.accent, 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(tag);
        p.setPen(c.text);
        p.drawText(tag, Qt::AlignCenter, m_tag);
    }
}

void WaveformView::setChosenBlocks(const std::vector<int>& ids)
{
    m_chosen = ids;
    update();
}

int WaveformView::blockNameAt(const QPoint& p) const
{
    const int top = lanesRect().top();
    if (p.y() < top || p.y() >= top + kHeaderH || m_project->length() == 0)
        return 0;
    const int64_t t = frameAt(p.x());
    return t < m_project->length() ? blockAt(deckClips(), t) : 0;
}

void WaveformView::setTool(Tool tool)
{
    m_tool = tool;
    m_hoverX = -1;
    toolCursor();
    update();
}

void WaveformView::setSpeedTag(const QString& text)
{
    if (m_speedTag == text)
        return;
    m_speedTag = text;
    update();
}

void WaveformView::toolCursor()
{
    if (m_tool >= Tool::Razor) {
        m_hoverEnd = {};
        m_hoverFade = -1;
    }
    const auto drawn = [](const char* icon, int x, int y) { return QCursor(Icons::make(QString::fromLatin1(icon)).pixmap(28, 28), x, y); };
    switch (m_tool) {
    case Tool::Razor: setCursor(drawn("toolRazor", 23, 14)); break;
    case Tool::Erase: setCursor(drawn("toolErase", 8, 22)); break;
    case Tool::Zoom: setCursor(drawn("toolZoom", 12, 12)); break;
    case Tool::Scrub: setCursor(drawn("toolScrub", 14, 14)); break;
    case Tool::Level: setCursor(Qt::SizeVerCursor); break;
    case Tool::Hand: setCursor(Qt::OpenHandCursor); break;
    default: unsetCursor();
    }
}

bool WaveformView::edgeAt(const QPoint& p, End* end) const
{
    if (isMaster() || p.y() < lanesRect().top() + kHeaderH)
        return false;
    // The Range tool also selects from near an end, so it takes less room there
    const int zone = m_tool == Tool::Range ? 5 : 8;
    const ClipList& clips = deckClips();
    int best = zone + 1;
    const auto consider = [&](const End& e, int inside, int other, bool outside) { // `other`: where the sound at this side ends
        const int d = (p.x() - e.x) * inside, room = std::abs(other - e.x);
        if (d < (outside ? -zone + 1 : 0) || d > std::min(zone, std::max(1, room / 4)) || std::abs(d) >= best)
            return;
        best = std::abs(d);
        *end = e;
    };
    const auto spans = blockSpans(clips);
    for (size_t k = 0; k < spans.size(); ++k) {
        const BlockSpan& s = spans[k];
        const int x0 = xOf(double(s.from)), x1 = xOf(double(s.to));
        if (x1 < -zone || x0 > width() + zone)
            continue;
        consider({s.id, true, -1, x0}, 1, x1, k == 0 || spans[k - 1].last != s.first);
        consider({s.id, false, -1, x1}, -1, x0, k + 1 == spans.size() || spans[k + 1].first != s.last);
        int64_t t = s.from;
        for (int i = s.first; i < s.last; ++i) {
            const int x = xOf(double(t));
            if (i > s.first && std::abs(p.x() - x) <= zone && isCut(clips, i)) {
                consider({s.id, false, i, x}, -1, xOf(double(t - clips[size_t(i - 1)].length)), false);
                consider({s.id, true, i, x}, 1, xOf(double(t + clips[size_t(i)].length)), false);
            }
            t += clips[size_t(i)].length;
        }
    }
    return best <= zone;
}

int64_t WaveformView::beyondEnd(const End& end) const
{
    const ClipList& clips = deckClips();
    int i = end.join >= 0 ? (end.start ? end.join : end.join - 1) : -1;
    if (end.join < 0) {
        const auto spans = blockSpans(clips);
        if (const BlockSpan* s = spanOf(spans, end.id))
            i = end.start ? s->first : s->last - 1;
    }
    if (i < 0 || i >= int(clips.size()) || clips[size_t(i)].source < 0)
        return 0;
    const Clip& c = clips[size_t(i)];
    const SourcePtr src = m_project->source(c.source);
    return end.start ? c.srcStart : src ? std::max<int64_t>(0, src->frames - c.srcStart - c.length) : 0;
}

QRect WaveformView::cutMark(const BlockSpan& s, const QRect& lanes) const
{
    const Block* b = deckBlocks().find(s.id);
    if (!b || !b->cut || beyondEnd({s.id, false}) <= 0)
        return {};
    const int x0 = xOf(double(s.from)), x1 = xOf(double(s.to));
    if (x1 - x0 < 44) // small ones: over the whole name
        return x1 - x0 < 6 ? QRect() : QRect(x0 + 1, lanes.top(), std::min(18, x1 - x0 - 1), kHeaderH - 2);
    return QRect(x1 - 32, lanes.top(), 20, kHeaderH - 2); // beside the fade handle
}

int WaveformView::cutMarkAt(const QPoint& p) const
{
    const QRect lanes = lanesRect();
    if (isMaster() || p.y() < lanes.top() || p.y() >= lanes.top() + kHeaderH)
        return 0;
    for (const BlockSpan& s : blockSpans(deckClips()))
        if (const QRect r = cutMark(s, lanes); r.isValid() && r.contains(p))
            return s.id;
    return 0;
}

int WaveformView::crossfadeAt(const QPoint& p, bool joins) const
{
    if (isMaster() || p.y() < lanesRect().top() + kHeaderH)
        return -1;
    const ClipList& clips = deckClips();
    const auto& items = m_project->deckPlan(m_deck)->items();
    int found = -1, best = 1 << 20;
    int64_t t = 0;
    for (int i = 0; i < int(clips.size()) && i < int(items.size()); t += clips[size_t(i)].length, ++i) {
        if (i == 0)
            continue;
        const int64_t half = items[size_t(i)].pre;
        const int x = xOf(double(t)), xa = xOf(double(t - half)), xb = xOf(double(t + half)), d = std::abs(p.x() - x);
        const bool blocks = clips[size_t(i)].block != clips[size_t(i - 1)].block && clips[size_t(i)].block != kGapBlock && clips[size_t(i - 1)].block != kGapBlock;
        if (((half > 0 && xb - xa >= 10 && p.x() >= xa && p.x() <= xb) || (joins && blocks && d <= 4)) && d < best) {
            best = d;
            found = i;
        }
    }
    return found;
}

void WaveformView::drawEnds(QPainter& p, const QRect& lanes)
{
    if (isMaster())
        return;
    const Theme::Colors& c = Theme::colors();
    const int top = lanes.top() + kHeaderH + 2, h = lanes.bottom() - top - 2;
    const bool dragged = m_drag == Drag::Trim && m_trimmed;
    if (dragged) { // how far the recording goes on
        const ClipList& clips = deckClips();
        const auto spans = blockSpans(clips);
        const BlockSpan* s = spanOf(spans, m_dragEnd.id);
        const int64_t more = beyondEnd(m_dragEnd);
        if (s && more > 0 && m_dragEnd.join < 0) {
            const double at = double(m_dragEnd.start ? s->from : s->to);
            const int a = std::max(-4, xOf(m_dragEnd.start ? at - double(more) : at)), b = std::min(width() + 4, xOf(m_dragEnd.start ? at : at + double(more)));
            QColor fill = c.accent;
            fill.setAlpha(34);
            p.fillRect(QRect(a, top, b - a, h), fill);
            p.setPen(QPen(c.accent, 1, Qt::DashLine));
            p.setBrush(Qt::NoBrush);
            p.drawRect(QRect(a, top, b - a, h));
        }
    }
    const auto bracket = [&](int x, bool start, QColor col, int w) {
        const int feet = w + 5, l = start ? x : x - w;
        p.fillRect(QRect(l, top, w, h), col);
        p.fillRect(QRect(start ? x : x - feet, top, feet, w), col);
        p.fillRect(QRect(start ? x : x - feet, top + h - w, feet, w), col);
    };
    const End& lit = dragged ? m_dragEnd : m_hoverEnd;
    for (const BlockSpan& s : blockSpans(deckClips())) {
        const int x0 = xOf(double(s.from)), x1 = xOf(double(s.to));
        const Block* b = deckBlocks().find(s.id);
        if (!b || x1 < -8 || x0 > width() + 8 || x1 - x0 < 24)
            continue;
        const BlockGroup* g = deckBlocks().group(b->group);
        QColor col = BlockPanel::color(g ? g->color : b->color);
        for (bool start : {true, false}) {
            const bool on = lit.id == s.id && lit.join < 0 && lit.start == start;
            bracket(start ? x0 : x1, start, on ? c.accent : col, on ? 5 : 3);
        }
    }
    if (lit.id && lit.join > 0 && lit.join < int(deckClips().size()))
        bracket(xOf(double(clipStart(deckClips(), lit.join))), lit.start, c.accent, 5);
}

void WaveformView::dragTrim(const QPoint& pos, Qt::KeyboardModifiers modifiers)
{
    if (!m_trimmed && std::abs(pos.x() - m_pressPos.x()) < 3)
        return; // a click so far
    m_trimmed = true;
    if (pos.x() < 0 || pos.x() > width())
        m_scrollTimer.start();
    else
        m_scrollTimer.stop();
    const int64_t mouse = int64_t(std::llround(m_start + pos.x() * m_fpp));
    const auto spans = blockSpans(m_dragClips);
    const BlockSpan* s = spanOf(spans, m_dragEnd.id);
    if (!s)
        return;
    const bool start = m_dragEnd.start;
    const int join = m_dragEnd.join;
    const int64_t edge = join >= 0 ? clipStart(m_dragClips, join) : start ? s->from : s->to;
    const int64_t heal = join >= 0 ? healsAt(m_dragClips, join, start) : 0;
    int64_t to = edge + mouse - int64_t(std::llround(m_dragFrom));
    if (!(modifiers & Qt::AltModifier)) { // at another block, the cursor, a marker, or where a cut closes
        double best = kSnapPx + 1;
        int64_t at = to;
        const auto consider = [&](int64_t t) {
            if (const double d = std::abs(double(t - to)) / m_fpp; d < best) {
                best = d;
                at = t;
            }
        };
        if (heal != 0)
            consider(edge + heal);
        consider(m_cursor);
        for (const Marker& mk : m_project->markers())
            consider(mk.at);
        for (const BlockSpan& o : spans)
            if (o.id != s->id) {
                consider(o.from);
                consider(o.to);
            }
        consider(edge);
        to = at;
    }
    ClipList clips = m_dragClips;
    bool healed = false;
    // At the very beginning there is no room to the left: what follows makes it
    const bool ripple = m_tool == Tool::Ripple || (modifiers & Qt::ControlModifier) || (start && edge == 0 && to < edge);
    if (join >= 0)
        trimCut(clips, join, start, to - edge, m_project->sources(), &healed);
    else
        trimBlock(clips, m_dragEnd.id, start, to - edge, ripple, m_project->sources());
    mergeAdjacent(clips);
    m_project->applyBlocks(tr("Trim the block"), clips, m_dragData, m_mergeKey);
    const auto now = blockSpans(deckClips());
    if (const BlockSpan* n = spanOf(now, m_dragEnd.id)) {
        m_tag = tr("%1　Length %2").arg(timeText(join >= 0 ? to : start ? n->from : n->to, m_project->rate()), timeText(n->to - n->from, m_project->rate()));
        if (healed)
            m_tag = tr("Joined again: no cut here any more");
        else if ((start ? to < edge : to > edge) && beyondEnd(m_dragEnd) == 0)
            m_tag += QStringLiteral("　") + tr("End of the recording");
    }
    update();
}

bool WaveformView::toolPress(QMouseEvent* e, int64_t t)
{
    const int64_t len = m_project->length();
    if (len == 0)
        return false;
    if (isMaster() && (m_tool == Tool::Razor || m_tool == Tool::Erase || m_tool == Tool::Level)) {
        emit message(tr("The master is the mix of both decks. Edit the sound on deck A or B."));
        return true;
    }
    const bool onSound = frameAt(e->pos().x()) < len;
    const int id = onSound ? blockAt(deckClips(), t) : 0;
    switch (m_tool) {
    case Tool::Razor:
        if (id)
            emit splitRequested(snap(t, e->pos().x()));
        return true;
    case Tool::Erase: {
        int64_t from = 0, to = 0;
        if (id) {
            emit eraseRequested(id, e->modifiers() & Qt::ShiftModifier);
        } else if (onSound && gapAt(deckClips(), t, &from, &to)) {
            setSelection(from, to);
            emit eraseRequested(0, true);
        }
        return true;
    }
    case Tool::Level:
        if (id) {
            m_drag = Drag::Level;
            m_dragBlock = id;
            m_dragClips = deckClips();
            m_dragData = deckBlocks();
            ++m_mergeKey;
        }
        return true;
    case Tool::Scrub:
        m_drag = Drag::Scrub;
        setCursorFrame(std::min(t, len));
        emit scrubStarted(std::min(t, len));
        return true;
    case Tool::Hand:
        m_drag = Drag::Hand;
        m_dragFrom = m_start;
        setCursor(Qt::ClosedHandCursor);
        return true;
    case Tool::Zoom:
        m_drag = Drag::Zoom;
        return true;
    case Tool::Forward:
        if (id) {
            std::vector<int> ids;
            for (const BlockSpan& s : blockSpans(deckClips()))
                if (s.id == id || !ids.empty())
                    ids.push_back(s.id);
            emit blocksChosen(ids);
        }
        [[fallthrough]];
    case Tool::Move:
    case Tool::Range:
    case Tool::Ripple: {
        End end;
        if (m_tool != Tool::Forward && !(m_tool == Tool::Range && (e->modifiers() & Qt::ShiftModifier)) && edgeAt(e->pos(), &end)) {
            m_drag = Drag::Trim;
            m_dragEnd = end;
            m_trimmed = false;
            m_dragFrom = m_start + e->pos().x() * m_fpp;
            m_dragClips = deckClips();
            m_dragData = deckBlocks();
            ++m_mergeKey;
            return true;
        }
        return false;
    }
    }
    return false;
}

int WaveformView::blockToMoveAt(const QPoint& p) const
{
    if (const int id = blockNameAt(p))
        return id;
    const int64_t t = frameAt(p.x());
    const bool body = m_tool == Tool::Move || m_tool == Tool::Forward || m_tool == Tool::Ripple;
    return body && p.y() >= lanesRect().top() && t < m_project->length() ? blockAt(deckClips(), t) : 0;
}

void WaveformView::dragBlocks(const QPoint& pos, Qt::KeyboardModifiers modifiers)
{
    const int x = pos.x();
    if (!m_moving && std::abs(x - m_pressPos.x()) < 6 && std::abs(pos.y() - m_pressPos.y()) < 12)
        return;
    const auto moves = [this](const BlockSpan& s) { return std::find(m_chosen.begin(), m_chosen.end(), s.id) != m_chosen.end(); };
    if (!m_moving) {
        m_moving = true;
        m_moveSpans = fullSpans(deckClips(), m_chosen);
    }
    setCursor(Qt::ClosedHandCursor);
    if (x < 14 || x > width() - 14)
        m_scrollTimer.start();
    else
        m_scrollTimer.stop();
    m_dropBefore = -1;
    m_moveDelta = 0;
    const bool other = m_project->sequence().dual && (m_deck == 0 ? pos.y() > height() : pos.y() < 0);
    if (other != m_toOther) {
        m_toOther = other;
        emit overOtherDeck(other);
    }
    if (modifiers & Qt::ControlModifier && !other) { // between two blocks: the nearest join
        int before = 0, best = std::abs(xOf(double(m_project->length())) - x);
        for (const BlockSpan& s : blockSpans(deckClips()))
            if (const int dist = std::abs(xOf(double(s.from)) - x); dist < best) {
                best = dist;
                before = s.id;
            }
        m_dropBefore = before;
        emit message(tr("Release to put the block at the coloured line; the others make room"));
        update();
        return;
    }
    int64_t delta = int64_t(std::llround(m_start + x * m_fpp - m_pressFrame));
    if (!(modifiers & Qt::AltModifier)) { // an end of a moved block at an end of another one, the start, the cursor or a marker
        int64_t by = 0;
        double best = kSnapPx + 1;
        const auto consider = [&](int64_t edge, int64_t at) {
            if (const double d = std::abs(double(edge + delta - at)) / m_fpp; d < best) {
                best = d;
                by = at - edge - delta;
            }
        };
        for (const BlockSpan& m : m_moveSpans) {
            if (!moves(m))
                continue;
            for (int64_t edge : {m.from, m.to}) {
                consider(edge, 0);
                consider(edge, m_cursor);
                for (const Marker& mk : m_project->markers())
                    consider(edge, mk.at);
                for (const BlockSpan& s : m_moveSpans)
                    if (!moves(s)) {
                        consider(edge, s.from);
                        consider(edge, s.to);
                    }
            }
        }
        delta += by;
    }
    int64_t first = -1, overlap = 0;
    for (const BlockSpan& m : m_moveSpans)
        if (moves(m) && first < 0) {
            first = m.from;
            delta = std::max(delta, -first);
        }
    for (const BlockSpan& m : m_moveSpans)
        for (const BlockSpan& s : m_moveSpans)
            if (moves(m) && !moves(s))
                overlap = std::max(overlap, std::min(m.to + delta, s.to) - std::max(m.from + delta, s.from));
    m_moveDelta = delta;
    const int rate = m_project->rate();
    emit message((overlap > 0 ? tr("To %1 · overlaps by %2: a crossfade is made").arg(timeText(first + delta, rate), timeText(overlap, rate))
                              : tr("To %1").arg(timeText(first + delta, rate))) + QStringLiteral("　　") + tr("Ctrl: put between blocks · Alt: do not snap"));
    update();
}

void WaveformView::drawMovedBlocks(QPainter& p, const QRect& lanes)
{
    if (!m_moving || m_dropBefore >= 0 || m_drag != Drag::Block)
        return;
    const Theme::Colors& c = Theme::colors();
    const auto moves = [this](const BlockSpan& s) { return std::find(m_chosen.begin(), m_chosen.end(), s.id) != m_chosen.end(); };
    const int top = lanes.top() + kHeaderH, laneH = (lanes.bottom() - top) / std::max(1, m_cols.lanes);
    const double half = (laneH / 2.0 - 2) * m_vzoom;
    const int by = xOf(double(m_moveDelta)) - xOf(0);
    for (const BlockSpan& s : m_moveSpans) { // where they were
        if (!moves(s))
            continue;
        QColor veil = c.waveBg;
        veil.setAlpha(170);
        p.fillRect(QRect(QPoint(xOf(double(s.from)), lanes.top()), QPoint(xOf(double(s.to)) - 1, lanes.bottom())), veil);
    }
    int64_t overlap = 0;
    QRect firstBox;
    for (const BlockSpan& s : m_moveSpans) {
        if (!moves(s))
            continue;
        const Block* b = deckBlocks().find(s.id);
        const BlockGroup* g = b ? deckBlocks().group(b->group) : nullptr;
        QColor col = BlockPanel::color(g ? g->color : b ? b->color : 0);
        const int x0 = xOf(double(s.from + m_moveDelta)), x1 = xOf(double(s.to + m_moveDelta));
        const QRect box(QPoint(x0, lanes.top()), QPoint(std::max(x0 + 1, x1 - 1), lanes.bottom() - 1));
        if (firstBox.isNull())
            firstBox = box;
        QColor fill = col;
        fill.setAlpha(70);
        p.fillRect(box, fill);
        p.setPen(col.lighter(c.dark ? 150 : 80));
        for (int x = std::max(0, x0); x < std::min(width(), x1); ++x) // its waveform, as far as it was on screen
            if (const int from = x - by; from >= 0 && from < int(m_cols.mn[0].size()))
                for (int l = 0; l < m_cols.lanes; ++l) {
                    const double mid = top + l * laneH + laneH / 2.0;
                    const double hi = std::clamp(double(m_cols.mx[l][size_t(from)]) * half, -laneH / 2.0, laneH / 2.0);
                    const double lo = std::clamp(double(m_cols.mn[l][size_t(from)]) * half, -laneH / 2.0, laneH / 2.0);
                    p.drawLine(QPointF(x + 0.5, mid - hi), QPointF(x + 0.5, mid - lo + 0.01));
                }
        p.setPen(QPen(col, 2));
        p.drawRect(box);
        for (const BlockSpan& o : m_moveSpans) {
            const int64_t a = std::max(s.from + m_moveDelta, o.from), e = std::min(s.to + m_moveDelta, o.to);
            if (moves(o) || e <= a)
                continue;
            overlap = std::max(overlap, e - a);
            const int xa = xOf(double(a)), xb = xOf(double(e));
            QColor cross = c.fade;
            cross.setAlpha(80);
            p.fillRect(QRect(QPoint(xa, top), QPoint(xb, lanes.bottom())), cross);
            p.setPen(QPen(c.fade, 1.6));
            p.drawLine(xa, top, xb, lanes.bottom());
            p.drawLine(xa, lanes.bottom(), xb, top);
        }
    }
    // The time, at its beginning
    const int64_t at = std::max<int64_t>(0, [&]() {
        for (const BlockSpan& s : m_moveSpans)
            if (moves(s))
                return s.from + m_moveDelta;
        return int64_t(0);
    }());
    QFont f = font();
    f.setPointSizeF(11);
    f.setBold(true);
    p.setFont(f);
    QString text = timeText(at, m_project->rate());
    if (overlap > 0)
        text += QStringLiteral("　") + tr("Crossfade %1").arg(timeText(overlap, m_project->rate()));
    QRect tag(0, 0, p.fontMetrics().horizontalAdvance(text) + 16, p.fontMetrics().height() + 8);
    tag.moveTopLeft(QPoint(std::clamp(firstBox.left() + 6, 4, std::max(4, width() - tag.width() - 4)), top + 6));
    p.fillRect(tag, c.waveBg);
    p.setPen(QPen(c.accent, 1));
    p.drawRect(tag);
    p.setPen(c.text);
    p.drawText(tag, Qt::AlignCenter, text);
}

void WaveformView::drawBlocks(QPainter& p, const QRect& lanes, bool names)
{
    const Theme::Colors& c = Theme::colors();
    const auto spans = blockSpans(deckClips());
    const BlockData& d = deckBlocks();
    QFont f = font();
    f.setPointSizeF(8.5);
    f.setBold(true);
    p.setFont(f);
    int dropX = -1;
    for (const BlockSpan& s : spans) {
        const Block* b = d.find(s.id);
        const int x0 = xOf(double(s.from)), x1 = xOf(double(s.to));
        if (m_drag == Drag::Block && m_dropBefore == s.id)
            dropX = x0;
        if (!b || x1 < -4 || x0 > width() + 4)
            continue;
        const BlockGroup* g = d.group(b->group);
        QColor col = BlockPanel::color(g ? g->color : b->color); // the blocks of a group share its colour
        const bool chosen = std::find(m_chosen.begin(), m_chosen.end(), s.id) != m_chosen.end();
        const int l = std::max(x0, -4), w = std::max(1, std::min(x1, width() + 4) - l);
        if (!names) { // under the waveform
            if (spans.size() > 1) {
                col.setAlpha(chosen ? 44 : 22);
                p.fillRect(QRect(l, lanes.top() + kHeaderH, w, lanes.height() - kHeaderH), col);
            }
            continue;
        }
        QColor bar = col;
        bar.setAlpha(chosen ? 255 : c.dark ? 120 : 150);
        p.fillRect(QRect(l + (x0 >= 0 ? 1 : 0), lanes.top(), std::max(1, w - 1), kHeaderH - 1), bar);
        if (chosen) {
            p.setPen(QPen(c.text, 1));
            p.drawRect(QRect(l + 1, lanes.top(), std::max(1, w - 3), kHeaderH - 2));
        }
        if (s.first > 0) {
            p.setPen(QPen(col, 2));
            p.drawLine(x0, lanes.top(), x0, lanes.bottom());
        }
        const int tx = std::max(x0, 0) + 16; // beside the fade handle
        const QRect plus = cutMark(s, lanes);
        if (plus.isValid()) {
            p.fillRect(plus, c.accent);
            p.setPen(QPen(c.onAccent, 2));
            const QPoint m = plus.center();
            p.drawLine(m.x() - 4, m.y(), m.x() + 4, m.y());
            p.drawLine(m.x(), m.y() - 4, m.x(), m.y() + 4);
        }
        if (const int room = (plus.isValid() ? std::min(plus.left() + 10, width()) : std::min(x1, width())) - tx - 14; room > 14) {
            QString text = g ? QStringLiteral("%1 › %2").arg(g->name, b->name) : b->name;
            if (b->fx)
                text.prepend(QStringLiteral("[FX] "));
            p.setPen(chosen || !c.dark ? QColor(0x10, 0x14, 0x1A) : QColor(0xF4, 0xF6, 0xF8));
            p.drawText(QRect(tx, lanes.top(), room, kHeaderH - 1), Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(text, Qt::ElideRight, room));
        }
    }
    if (names) { // empty space
        int64_t t = 0;
        for (const Clip& gap : deckClips()) {
            const int x0 = xOf(double(t)), x1 = xOf(double(t + gap.length));
            t += gap.length;
            if (gap.block != kGapBlock || x1 < 0 || x0 > width())
                continue;
            const QRect r(QPoint(std::max(x0, -4), lanes.top()), QPoint(std::min(x1, width() + 4) - 1, lanes.top() + kHeaderH - 2));
            p.fillRect(r, QBrush(c.muted, Qt::BDiagPattern));
            const QString text = tr("Gap %1").arg(timeText(gap.length, m_project->rate()));
            const int w = p.fontMetrics().horizontalAdvance(text) + 12, room = std::min(x1, width()) - std::max(x0, 0);
            if (w < room) {
                const QRect box(std::max(x0, 0) + (room - w) / 2, r.top(), w, r.height());
                p.fillRect(box, c.waveBg);
                p.setPen(c.muted);
                p.drawText(box, Qt::AlignCenter, text);
            }
        }
    }
    if (names && m_drag == Drag::Block && m_dropBefore >= 0) {
        if (m_dropBefore == 0)
            dropX = xOf(double(m_project->length()));
        p.fillRect(QRect(dropX - 2, lanes.top(), 5, lanes.height()), c.accent);
    }
}

QColor WaveformView::markerColor() { return QColor(0xE8, 0xA3, 0x3D); }

int WaveformView::markerAt(int x) const
{
    const MarkerList& ms = m_project->markers();
    int best = -1, bestD = 7;
    for (int i = 0; i < int(ms.size()); ++i) {
        const int d = std::abs(xOf(double(ms[size_t(i)].at)) - x);
        if (d < bestD || (d == bestD && best >= 0)) {
            best = i;
            bestD = d;
        }
    }
    return best;
}

void WaveformView::setClickMarks(std::vector<int64_t> at)
{
    m_clickMarks = std::move(at);
    m_clickMarkClips = deckClips();
    update();
}

void WaveformView::drawClickMarks(QPainter& p, const QRect& lanes)
{
    if (m_clickMarks.empty())
        return;
    if (!(deckClips() == m_clickMarkClips)) { // edited: the places no longer hold
        m_clickMarks.clear();
        return;
    }
    const QColor c(0xFF, 0x4A, 0x3A);
    QColor line = c;
    line.setAlpha(110);
    int lastX = -100;
    for (int64_t t : m_clickMarks) {
        const int x = xOf(double(t));
        if (x < -6 || x > width() + 6 || x == lastX)
            continue;
        lastX = x;
        p.setPen(QPen(line, 1));
        p.drawLine(x, lanes.top(), x, lanes.bottom());
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawPolygon(QPolygon({QPoint(x - 4, m_rulerH - 7), QPoint(x + 4, m_rulerH - 7), QPoint(x, m_rulerH - 1)}));
    }
    p.setBrush(Qt::NoBrush);
}

void WaveformView::drawMarkers(QPainter& p, const QRect& lanes)
{
    const MarkerList& ms = m_project->markers();
    if (ms.empty())
        return;
    const QColor mc = markerColor();
    QFont f = font();
    f.setPointSizeF(8);
    f.setBold(true);
    p.setFont(f);
    const QFontMetrics fm(f);
    for (int i = 0; i < int(ms.size()); ++i) {
        const int x = xOf(double(ms[size_t(i)].at));
        const int next = i + 1 < int(ms.size()) ? xOf(double(ms[size_t(i + 1)].at)) : width() + 400;
        if (next < -10 || x > width() + 2)
            continue;
        p.setPen(QPen(mc, 1, Qt::DashLine));
        p.drawLine(x, lanes.top(), x, lanes.bottom());
        if (m_rulerH == 0)
            continue;
        // Flag in the ruler, with the name as far as the next marker
        p.setPen(Qt::NoPen);
        p.setBrush(mc);
        p.drawPolygon(QPolygon({QPoint(x, 1), QPoint(x + 9, 1), QPoint(x + 9, 11), QPoint(x, 16)}));
        p.fillRect(QRect(x, 1, 1, m_rulerH - 2), mc);
        const int room = next - x - 14;
        if (room > 12) {
            const QString text = fm.elidedText(ms[size_t(i)].name, Qt::ElideRight, std::min(room, 220));
            const QRect r(x + 11, 1, fm.horizontalAdvance(text) + 6, 14);
            QColor bg = Theme::colors().ruler;
            bg.setAlpha(225);
            p.fillRect(r, bg);
            p.setPen(mc);
            p.drawText(r.adjusted(2, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, text);
        }
    }
    p.setBrush(Qt::NoBrush);
}

// ---------------------------------------------------------------- mouse

void WaveformView::mousePressEvent(QMouseEvent* e)
{
    setFocus();
    m_pressPos = m_mousePos = e->pos();
    Handle fade;
    if (e->button() == Qt::LeftButton && !(m_tool < Tool::Razor && m_tool != Tool::Forward && handleAt(e->pos(), &fade)) && autoPress(e))
        return;
    emit activated();
    if (e->button() != Qt::LeftButton)
        return;
    m_tag.clear();
    m_pressFade = m_tool < Tool::Razor && m_tool != Tool::Forward && !handleAt(e->pos(), &fade) && !(e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier))
                      ? crossfadeAt(e->pos(), true) : -1;
    const int64_t t = std::min(frameAt(e->pos().x()), reach());
    if (m_tool == Tool::Scrub && toolPress(e, t)) // along the ruler too
        return;
    if (e->pos().y() < m_rulerH && markerAt(e->pos().x()) >= 0) {
        m_dragMarker = markerAt(e->pos().x());
        m_dragMarkers = m_project->markers();
        m_drag = Drag::Marker;
        ++m_mergeKey;
        const int64_t at = m_dragMarkers[size_t(m_dragMarker)].at;
        setCursorFrame(at);
        emit seekRequested(at);
        return;
    }
    if (e->pos().y() < m_rulerH) {
        m_drag = Drag::Ruler;
        setCursorFrame(t);
        emit seekRequested(t);
        return;
    }
    Handle h;
    const bool handles = m_tool == Tool::Range || m_tool == Tool::Move || m_tool == Tool::Ripple;
    if ((!handles || !handleAt(e->pos(), &h)) && toolPress(e, t))
        return;
    if (handles && handleAt(e->pos(), &h)) {
        m_drag = h.fadeIn ? Drag::FadeIn : Drag::FadeOut;
        m_dragHandle = h;
        m_dragClips = deckClips();
        ++m_mergeKey;
        return;
    }
    int64_t gapFrom = 0, gapTo = 0;
    if ((e->pos().y() < lanesRect().top() + kHeaderH || m_tool != Tool::Range) && t < m_project->length() && gapAt(deckClips(), t, &gapFrom, &gapTo)) {
        setSelection(gapFrom, gapTo);
        setCursorFrame(t); // it can be played from here
        emit message(tr("Empty space selected. Delete closes it; the fades of the blocks at both sides are set below the Blocks list on the left."));
        return;
    }
    if (const int id = blockToMoveAt(e->pos())) {
        const bool chosen = std::find(m_chosen.begin(), m_chosen.end(), id) != m_chosen.end();
        if (e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) {
            emit blockClicked(id, e->modifiers());
            return;
        }
        if (!chosen && m_tool != Tool::Forward)
            emit blockClicked(id, e->modifiers() & Qt::AltModifier);
        m_drag = Drag::Block;
        m_dragBlock = id;
        m_dropBefore = -1;
        m_moving = false;
        m_moveDelta = 0;
        m_pressFrame = m_start + e->pos().x() * m_fpp;
        return;
    }
    m_drag = Drag::Select;
    const int64_t st = snap(t, e->pos().x());
    if (e->modifiers() & Qt::ShiftModifier) {
        const int64_t other = std::abs(st - m_selA) > std::abs(st - m_selB) ? m_selA : m_selB;
        m_anchor = hasSelection() ? other : m_cursor;
        setSelection(std::min(m_anchor, st), std::max(m_anchor, st));
    } else {
        m_anchor = st;
        setSelection(st, st);
        setCursorFrame(st);
    }
}

void WaveformView::mouseMoveEvent(QMouseEvent* e)
{
    m_mousePos = e->pos();
    const bool anywhere = m_drag == Drag::Select || m_drag == Drag::Ruler; // also after the end
    const int64_t t = std::clamp<int64_t>(frameAt(e->pos().x()), 0, anywhere ? reach() : m_project->length());
    switch (m_drag) {
    case Drag::None: {
        Handle h;
        const bool inRuler = e->pos().y() < m_rulerH;
        if (m_tool >= Tool::Razor && (!inRuler || m_tool == Tool::Scrub)) {
            toolCursor();
            const int x = m_tool == Tool::Razor && t < m_project->length() && blockAt(deckClips(), t) ? xOf(double(snap(t, e->pos().x()))) : -1;
            if (x != m_hoverX) {
                m_hoverX = x;
                update();
            }
            return;
        }
        if (m_hoverX >= 0) {
            m_hoverX = -1;
            update();
        }
        End end;
        int autoPoint = -1, autoLine = -1;
        const bool onLine = !handleAt(e->pos(), &h) && autoHit(e->pos(), &autoPoint, &autoLine);
        const bool ends = !onLine && m_tool != Tool::Forward && !handleAt(e->pos(), &h) && edgeAt(e->pos(), &end);
        const int fadeHere = onLine || ends || m_tool == Tool::Forward || handleAt(e->pos(), &h) || boxWanted(e->pos()) ? -1 : crossfadeAt(e->pos(), false);
        if (const End now = ends ? end : End{}; now != m_hoverEnd || fadeHere != m_hoverFade) {
            m_hoverEnd = now;
            m_hoverFade = fadeHere;
            update();
        }
        if (onLine) {
            setCursor(autoPoint >= 0 ? Qt::SizeAllCursor : Qt::PointingHandCursor);
            emit message(autoPoint >= 0 ? tr("Drag to move the point (Shift: only across or up), Delete removes it, right-click for the curve")
                                        : tr("Click to add a point. Alt and drag: bend the line. Ctrl and drag: move this part of it."));
            return;
        }
        if (boxWanted(e->pos())) {
            setCursor(Qt::CrossCursor);
            emit message(tr("Drag a frame around points of the line to choose them; then drag one of them, or press Delete. Ctrl: one more, or one less."));
            return;
        }
        if (m_tool != Tool::Forward && handleAt(e->pos(), &h)) {
            setCursor(Qt::SizeHorCursor);
            emit message(h.fadeIn ? tr("Drag to change the fade-in") : tr("Drag to change the fade-out"));
        } else if (ends) {
            setCursor(Qt::SplitHCursor);
            emit message(end.join >= 0 ? tr("Something was cut out here. Drag this side of the cut to bring it back, or to cut more; what follows moves along.")
                         : m_tool == Tool::Ripple ? tr("Drag the end of the block: what follows moves along") : tr("Drag the end of the block to make it shorter or longer: the other blocks stay (Ctrl: they move along)"));
        } else if (fadeHere >= 0) {
            setCursor(Qt::PointingHandCursor);
            emit message(tr("Crossfade: click to change its curve or length, or to turn it off"));
        } else if (cutMarkAt(e->pos())) {
            setCursor(Qt::ArrowCursor);
            emit message(tr("There is more of this sound than fitted into the range. Drag the right end of the block to pull it out."));
        } else if (const int id = blockToMoveAt(e->pos())) {
            setCursor(m_tool == Tool::Range ? Qt::OpenHandCursor : Qt::ArrowCursor);
            if (const Block* b = deckBlocks().find(id))
                emit message(tr("Block “%1”: click to select it (Ctrl or Shift: several), drag to move it in time, double-click its name to rename it").arg(b->name));
        } else {
            const int mk = e->pos().y() < m_rulerH ? markerAt(e->pos().x()) : -1;
            setCursor(mk >= 0 ? Qt::SizeHorCursor : e->pos().y() < m_rulerH ? Qt::PointingHandCursor : m_tool == Tool::Range ? Qt::IBeamCursor : Qt::ArrowCursor);
            if (mk >= 0)
                emit message(tr("Marker “%1”: drag to move it, double-click to rename it").arg(m_project->markers()[size_t(mk)].name));
        }
        return;
    }
    case Drag::AutoBox:
        boxDrag(e->pos());
        return;
    case Drag::AutoPoint:
    case Drag::AutoBend:
        autoDrag(e->pos(), e->modifiers());
        return;
    case Drag::Trim:
        dragTrim(e->pos(), e->modifiers());
        return;
    case Drag::Level: {
        const double was = blockGain(m_dragClips, m_dragBlock);
        const double db = std::clamp(std::round((was + (m_pressPos.y() - e->pos().y()) * 0.1) * 10) / 10, -48.0, 24.0);
        ClipList clips = m_dragClips;
        setBlockGain(clips, m_dragBlock, db);
        m_tag = QStringLiteral("%1%2 dB").arg(db > 0 ? QStringLiteral("+") : QString()).arg(db, 0, 'f', 1);
        m_project->applyBlocks(tr("Block level"), clips, m_dragData, m_mergeKey);
        update();
        return;
    }
    case Drag::Scrub:
        setCursorFrame(t);
        m_tag = timeText(t, m_project->rate());
        emit scrubMoved(t);
        update();
        if (e->pos().x() < 0 || e->pos().x() > width())
            m_scrollTimer.start();
        else
            m_scrollTimer.stop();
        return;
    case Drag::Hand:
        setView(m_dragFrom - (e->pos().x() - m_pressPos.x()) * m_fpp, m_fpp);
        return;
    case Drag::Zoom:
        update();
        return;
    case Drag::Block: {
        dragBlocks(e->pos(), e->modifiers());
        return;
    }
    case Drag::Marker: {
        if ((e->pos() - m_pressPos).manhattanLength() < 3)
            return;
        MarkerList ms = m_dragMarkers;
        ms[size_t(m_dragMarker)].at = snap(t, e->pos().x());
        m_project->applyMarkers(tr("Move marker"), ms, m_mergeKey);
        setCursorFrame(ms[size_t(m_dragMarker)].at);
        return;
    }
    case Drag::Ruler:
        setCursorFrame(t);
        emit seekRequested(t);
        return;
    case Drag::Select: {
        const int64_t st = snap(t, e->pos().x());
        setSelection(std::min(m_anchor, st), std::max(m_anchor, st));
        setCursorFrame(st == m_anchor ? st : std::min(m_anchor, st));
        if (e->pos().x() < 0 || e->pos().x() > width())
            m_scrollTimer.start();
        else
            m_scrollTimer.stop();
        return;
    }
    case Drag::FadeIn:
    case Drag::FadeOut: {
        ClipList clips = m_dragClips;
        Clip& c = clips[size_t(m_dragHandle.clip)];
        const int64_t start = clipStart(clips, m_dragHandle.clip);
        if (m_drag == Drag::FadeIn) {
            const int64_t len = std::clamp<int64_t>(t - start, 0, c.length);
            c.fadeIn = len;
            c.fadeInOffset = 0;
            if (len > 0 && m_dragClips[size_t(m_dragHandle.clip)].fadeIn == 0)
                c.fadeInShape = AppSettings::fadeShape();
            emit message(tr("Fade-in %1").arg(timeText(len, m_project->rate())));
        } else {
            const int64_t len = std::clamp<int64_t>(start + c.length - t, 0, c.length);
            c.fadeOut = len;
            c.fadeOutOffset = 0;
            if (len > 0 && m_dragClips[size_t(m_dragHandle.clip)].fadeOut == 0)
                c.fadeOutShape = AppSettings::fadeShape();
            emit message(tr("Fade-out %1").arg(timeText(len, m_project->rate())));
        }
        m_project->apply(m_drag == Drag::FadeIn ? tr("Fade-in") : tr("Fade-out"), clips, deckState().params, m_mergeKey);
        return;
    }
    }
}

void WaveformView::mouseReleaseEvent(QMouseEvent* e)
{
    m_scrollTimer.stop();
    m_tag.clear();
    if (m_drag == Drag::AutoPoint || m_drag == Drag::AutoBend) {
        m_drag = Drag::None;
        update();
        return;
    }
    if (m_drag == Drag::AutoBox) {
        m_drag = Drag::None;
        update();
        if ((e->pos() - m_pressPos).manhattanLength() >= 4) {
            if (m_autoChosen.size() > 1)
                emit message(tr("%1 points chosen: drag one of them to move them all, Delete takes them away").arg(m_autoChosen.size()));
            return;
        }
        // Only a click: as without automation
        m_noBox = true;
        QMouseEvent press(QEvent::MouseButtonPress, m_pressPos, mapToGlobal(m_pressPos), Qt::LeftButton, Qt::LeftButton, e->modifiers());
        mousePressEvent(&press);
        m_noBox = false;
    }
    if (m_drag == Drag::Scrub || m_drag == Drag::Hand || m_drag == Drag::Zoom || m_drag == Drag::Trim || m_drag == Drag::Level) {
        const Drag was = m_drag;
        m_scrollTimer.stop();
        m_drag = Drag::None;
        if (was == Drag::Scrub) {
            emit scrubEnded();
        } else if (was == Drag::Zoom) {
            const int a = std::min(m_pressPos.x(), e->pos().x()), b = std::max(m_pressPos.x(), e->pos().x());
            if (b - a >= 6)
                setView(m_start + a * m_fpp, (b - a) * m_fpp / std::max(1, laneWidth()));
            else
                zoomBy(e->modifiers() & (Qt::AltModifier | Qt::ShiftModifier) ? 0.5 : 2.0, m_start + e->pos().x() * m_fpp);
        }
        toolCursor();
        if (was == Drag::Trim && !m_trimmed) { // only a click
            const int64_t t = snap(std::min(frameAt(e->pos().x()), reach()), e->pos().x());
            if (m_tool == Tool::Range) {
                setSelection(t, t);
                setCursorFrame(t);
            } else {
                emit blockClicked(m_dragEnd.id, e->modifiers());
            }
            if (m_pressFade >= 0)
                emit crossfadeClicked(m_pressFade, mapToGlobal(e->pos()));
        }
        m_trimmed = false;
        update();
        return;
    }
    if (m_drag == Drag::Block) {
        if (m_moving)
            dragBlocks(e->pos(), e->modifiers());
        m_scrollTimer.stop();
        const int before = m_dropBefore;
        const int64_t delta = m_moveDelta;
        const bool moved = m_moving;
        const bool other = std::exchange(m_toOther, false);
        if (other)
            emit overOtherDeck(false);
        m_drag = Drag::None;
        m_dropBefore = -1;
        m_moving = false;
        m_moveDelta = 0;
        setCursor(Qt::OpenHandCursor);
        update();
        if (moved && other)
            emit blocksToOtherDeck(delta);
        else if (moved && before >= 0)
            emit blocksMoveRequested(before);
        else if (moved && delta != 0)
            emit blocksShiftRequested(delta);
        else if (moved)
            clampView();
        else if (m_tool != Tool::Forward) {
            emit blockClicked(m_dragBlock, e->modifiers() & Qt::AltModifier);
            if (m_pressFade >= 0)
                emit crossfadeClicked(m_pressFade, mapToGlobal(e->pos()));
        }
        return;
    }
    if (m_drag == Drag::Select && (e->pos() - m_pressPos).manhattanLength() < 3 && !(e->modifiers() & Qt::ShiftModifier)) {
        setSelection(m_cursor, m_cursor);
        if (m_pressFade >= 0) {
            m_drag = Drag::None;
            emit crossfadeClicked(m_pressFade, mapToGlobal(e->pos()));
        }
    }
    m_drag = Drag::None;
}

void WaveformView::mouseDoubleClickEvent(QMouseEvent* e)
{
    if (m_tool >= Tool::Razor) { // two quick clicks
        mousePressEvent(e);
        return;
    }
    if (int point = -1, line = -1; autoHit(e->pos(), &point, &line))
        return;
    if (e->pos().y() < m_rulerH) {
        const int mk = markerAt(e->pos().x());
        if (mk >= 0)
            emit markerRenameRequested(mk);
        return;
    }
    if (const int id = blockNameAt(e->pos())) {
        m_drag = Drag::None;
        emit blockRenameRequested(id);
        return;
    }
    const int64_t t = frameAt(e->pos().x());
    const ClipList& clips = deckClips();
    const int i = clipAt(clips, t);
    if (i < int(clips.size())) {
        const int64_t s = clipStart(clips, i);
        setSelection(s, s + clips[size_t(i)].length);
        setCursorFrame(s);
    }
}

void WaveformView::autoScroll()
{
    const int x = m_mousePos.x();
    const double visible = m_fpp * width();
    if (m_drag == Drag::Block) {
        if (x < 14 || x > width() - 14)
            setView(m_start + (x < 14 ? -0.03 : 0.03) * visible, m_fpp);
        dragBlocks(m_mousePos, QGuiApplication::keyboardModifiers());
        return;
    }
    if (m_drag == Drag::Trim) {
        if (x < 0 || x > width())
            setView(m_start + (x < 0 ? -0.03 : 0.03) * visible, m_fpp);
        dragTrim(m_mousePos, QGuiApplication::keyboardModifiers());
        return;
    }
    if (x < 0)
        setView(m_start - visible * 0.05, m_fpp);
    else if (x > width())
        setView(m_start + visible * 0.05, m_fpp);
    const int64_t t = std::clamp<int64_t>(frameAt(std::clamp(x, 0, width())), 0, m_drag == Drag::Select ? reach() : m_project->length());
    if (m_drag == Drag::Scrub) {
        setCursorFrame(t);
        emit scrubMoved(t);
        return;
    }
    setSelection(std::min(m_anchor, t), std::max(m_anchor, t));
}

void WaveformView::wheelEvent(QWheelEvent* e)
{
    const QPoint d = e->angleDelta();
    const int64_t anchor = frameAt(int(e->position().x()));
    if (e->modifiers() & Qt::ControlModifier) {
        zoomBy(d.y() > 0 ? 1.25 : 0.8, double(anchor));
    } else if (e->modifiers() & (Qt::AltModifier | Qt::ShiftModifier)) {
        const int dy = d.y() != 0 ? d.y() : d.x();
        if (dy != 0)
            zoomVerticalStep(dy > 0 ? 1 : -1);
    } else {
        const int delta = d.x() != 0 ? d.x() : d.y();
        setView(m_start - delta / 120.0 * width() * 0.15 * m_fpp, m_fpp);
    }
    e->accept();
}

void WaveformView::contextMenuEvent(QContextMenuEvent* e)
{
    if (int point = -1, line = -1; autoHit(e->pos(), &point, &line)) {
        emit activated();
        const int it = point >= 0 ? point : line;
        if (it < 0 || std::find(m_autoChosen.begin(), m_autoChosen.end(), it) == m_autoChosen.end())
            choosePoints(it >= 0 ? std::vector<int>{it} : std::vector<int>{}, it);
        emit autoMenuAt(e->globalPos());
        return;
    }
    emit activated();
    const int64_t t = std::clamp<int64_t>(frameAt(e->pos().x()), 0, reach());
    if (!hasRange() || t < m_selA || t > m_selB) {
        int64_t from = 0, to = 0;
        if (t < m_project->length() && gapAt(deckClips(), t, &from, &to)) // the menu is about the empty space
            setSelection(from, to);
        else if (hasRange() && t >= m_project->length())
            setSelection(t, t);
        setCursorFrame(t);
    }
    emit contextMenuAt(e->globalPos(), t);
}

void WaveformView::leaveEvent(QEvent*)
{
    if (m_drag == Drag::None && (m_hoverEnd.id || m_hoverFade >= 0)) {
        m_hoverEnd = {};
        m_hoverFade = -1;
        update();
    }
    if (m_hoverX >= 0) {
        m_hoverX = -1;
        update();
    }
    if (m_drag == Drag::None)
        emit message(QString());
}

} // namespace tc
