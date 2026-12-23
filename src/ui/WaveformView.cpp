// SPDX-License-Identifier: GPL-3.0-only
#include "WaveformView.h"

#include "../app/AppSettings.h"
#include "../app/Theme.h"

#include <QContextMenuEvent>
#include <QFileInfo>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace tc {

namespace {
constexpr int kRulerH = 24;
constexpr int kHeaderH = 16;
constexpr int kHandle = 9;
constexpr int kSnapPx = 7;
} // namespace

WaveformView::WaveformView(Project* project, QWidget* parent) : QWidget(parent), m_project(project)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumHeight(160);
    setAttribute(Qt::WA_OpaquePaintEvent);
    connect(project, &Project::changed, this, [this]() {
        m_colsValid = false;
        clampView();
        update();
    });
    connect(Theme::Notifier::instance(), &Theme::Notifier::changed, this, qOverload<>(&QWidget::update));
    m_scrollTimer.setInterval(40);
    connect(&m_scrollTimer, &QTimer::timeout, this, &WaveformView::autoScroll);
}

QRect WaveformView::lanesRect() const
{
    return QRect(0, kRulerH, width(), height() - kRulerH);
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
    update();
    emit viewChanged();
}

void WaveformView::clampView()
{
    const double len = double(m_project->length());
    const double visible = m_fpp * std::max(1, laneWidth());
    const double maxStart = std::max(0.0, len - visible * 0.75);
    m_start = std::clamp(m_start, 0.0, maxStart);
}

void WaveformView::zoomBy(double factor, double anchor)
{
    const double ax = (anchor - m_start) / m_fpp;
    const double fpp = std::clamp(m_fpp / factor, 1.0 / 32.0, std::max(256.0, double(m_project->length()) / std::max(1, width()) * 1.2));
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

void WaveformView::setSelection(int64_t a, int64_t b)
{
    const int64_t len = m_project->length();
    a = std::clamp<int64_t>(a, 0, len);
    b = std::clamp<int64_t>(b, 0, len);
    if (b < a)
        std::swap(a, b);
    if (a == m_selA && b == m_selB)
        return;
    m_selA = a;
    m_selB = b;
    update();
    emit selectionChanged();
}

void WaveformView::setCursorFrame(int64_t t)
{
    t = std::clamp<int64_t>(t, 0, m_project->length());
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
    if (t >= 0 && m_follow && m_drag == Drag::None) {
        const double visible = m_fpp * laneWidth();
        if (t > m_start + visible * 0.98 || t < m_start)
            setView(double(t) - visible * 0.02, m_fpp); // page along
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
    for (const Clip& c : m_project->clips()) {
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
    const ClipList& clips = m_project->clips();
    int64_t start = 0;
    int bestDist = kHandle;
    bool found = false;
    for (int i = 0; i < int(clips.size()); ++i) {
        const Clip& c = clips[size_t(i)];
        const int64_t end = start + c.length;
        if (xOf(double(end)) >= -kHandle && xOf(double(start)) <= width() + kHandle && xOf(double(end)) - xOf(double(start)) >= 3 * kHandle) {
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
    const RenderPlanPtr plan = m_project->plan();
    m_cols = computeColumns(*plan, m_project->params(), m_start, m_fpp, width());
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
    p.fillRect(0, 0, width(), kRulerH, c.ruler);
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
        p.drawLine(x, kRulerH - 8, x, kRulerH);
        for (int k = 1; k < 5; ++k) {
            const int xs = xOf((t + step * k / 5.0) * rate);
            p.drawLine(xs, kRulerH - 3, xs, kRulerH);
        }
        QString label;
        const int64_t ms = int64_t(std::llround(t * 1000.0));
        if (step < 1.0)
            label = timeText(int64_t(std::llround(t * rate)), rate, true);
        else
            label = timeText(ms * rate / 1000, rate, false);
        p.drawText(x + 3, 2, 120, kRulerH - 8, Qt::AlignLeft | Qt::AlignVCenter, label);
    }
    p.setPen(c.grid);
    p.drawLine(0, kRulerH - 1, width(), kRulerH - 1);
}

void WaveformView::drawClips(QPainter& p, const QRect& lanes)
{
    const Theme::Colors& c = Theme::colors();
    const RenderPlanPtr plan = m_project->plan();
    const auto& items = plan->items();
    const ClipList& clips = m_project->clips();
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
            label = QFileInfo(it.src->path).fileName();
        } else if (!it.src && x1 - x0 > 80) {
            label = tr("Silence");
        }
        if (std::abs(clip.gainDb) > 0.005)
            label += (label.isEmpty() ? QString() : QStringLiteral("  ")) + QStringLiteral("%1%2 dB").arg(clip.gainDb > 0 ? QStringLiteral("+") : QString()).arg(clip.gainDb, 0, 'f', 1);
        if (!label.isEmpty() && x1 - x0 > 40) {
            p.setPen(c.muted);
            p.drawText(QRect(std::max(x0, 0) + 14, lanes.top() + 1, std::min(x1, width()) - std::max(x0, 0) - 28, kHeaderH - 2),
                       Qt::AlignLeft | Qt::AlignVCenter, p.fontMetrics().elidedText(label, Qt::ElideRight, std::max(0, x1 - x0 - 28)));
        }
        // Crossfade region
        if (it.pre > 0) {
            const int xa = xOf(double(it.start - it.pre)), xb = xOf(double(it.start + it.pre));
            QColor fill = c.fade;
            fill.setAlpha(40);
            p.fillRect(QRect(QPoint(xa, top), QPoint(xb, bottom)), fill);
            p.setPen(QPen(c.fade, 1.2));
            p.drawLine(xa, top, xb, bottom);
            p.drawLine(xa, bottom, xb, top);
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
        if (x1 - x0 >= 3 * kHandle) {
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
        p.drawText(lanes, Qt::AlignCenter, tr("Drop WAV, AIFF or MP3 files here, or use File > Import (Ctrl+I)."));
        return;
    }
    ensureColumns();
    const int nl = m_cols.lanes;
    const int waveTop = lanes.top() + kHeaderH;
    const int laneH = (lanes.bottom() - waveTop) / nl;

    // Selection
    if (hasSelection()) {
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
        if (m_fpp < 1.0) {
            // Sample level: a line through the samples
            const RenderPlanPtr plan = m_project->plan();
            const int64_t a = std::max<int64_t>(0, int64_t(m_start) - 1), b = std::min<int64_t>(len, int64_t(m_start + width() * m_fpp) + 2);
            std::vector<float> L(size_t(std::max<int64_t>(1, b - a))), R(L.size());
            plan->render(a, int(b - a), L.data(), R.data());
            const ChainParams& prm = m_project->params();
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

    drawClips(p, lanes);
    drawClickMarks(p, lanes);
    drawMarkers(p, lanes);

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
    m_clickMarkClips = m_project->clips();
    update();
}

void WaveformView::drawClickMarks(QPainter& p, const QRect& lanes)
{
    if (m_clickMarks.empty())
        return;
    if (!(m_project->clips() == m_clickMarkClips)) { // edited: the places no longer hold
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
        p.drawPolygon(QPolygon({QPoint(x - 4, kRulerH - 7), QPoint(x + 4, kRulerH - 7), QPoint(x, kRulerH - 1)}));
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
        // Flag in the ruler, with the name as far as the next marker
        p.setPen(Qt::NoPen);
        p.setBrush(mc);
        p.drawPolygon(QPolygon({QPoint(x, 1), QPoint(x + 9, 1), QPoint(x + 9, 11), QPoint(x, 16)}));
        p.fillRect(QRect(x, 1, 1, kRulerH - 2), mc);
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
    m_pressPos = e->pos();
    if (e->button() != Qt::LeftButton)
        return;
    const int64_t t = std::min(frameAt(e->pos().x()), m_project->length());
    if (e->pos().y() < kRulerH && markerAt(e->pos().x()) >= 0) {
        m_dragMarker = markerAt(e->pos().x());
        m_dragMarkers = m_project->markers();
        m_drag = Drag::Marker;
        ++m_mergeKey;
        const int64_t at = m_dragMarkers[size_t(m_dragMarker)].at;
        setCursorFrame(at);
        emit seekRequested(at);
        return;
    }
    if (e->pos().y() < kRulerH) {
        m_drag = Drag::Ruler;
        setCursorFrame(t);
        emit seekRequested(t);
        return;
    }
    Handle h;
    if (handleAt(e->pos(), &h)) {
        m_drag = h.fadeIn ? Drag::FadeIn : Drag::FadeOut;
        m_dragHandle = h;
        m_dragClips = m_project->clips();
        ++m_mergeKey;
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
    const int64_t t = std::clamp<int64_t>(frameAt(e->pos().x()), 0, m_project->length());
    switch (m_drag) {
    case Drag::None: {
        Handle h;
        if (handleAt(e->pos(), &h)) {
            setCursor(Qt::SizeHorCursor);
            emit message(h.fadeIn ? tr("Drag to change the fade-in") : tr("Drag to change the fade-out"));
        } else {
            const int mk = e->pos().y() < kRulerH ? markerAt(e->pos().x()) : -1;
            setCursor(mk >= 0 ? Qt::SizeHorCursor : e->pos().y() < kRulerH ? Qt::PointingHandCursor : Qt::IBeamCursor);
            if (mk >= 0)
                emit message(tr("Marker “%1”: drag to move it, double-click to rename it").arg(m_project->markers()[size_t(mk)].name));
        }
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
        m_project->apply(m_drag == Drag::FadeIn ? tr("Fade-in") : tr("Fade-out"), clips, m_project->params(), m_mergeKey);
        return;
    }
    }
}

void WaveformView::mouseReleaseEvent(QMouseEvent* e)
{
    m_scrollTimer.stop();
    if (m_drag == Drag::Select && (e->pos() - m_pressPos).manhattanLength() < 3 && !(e->modifiers() & Qt::ShiftModifier)) {
        setSelection(m_cursor, m_cursor);
    }
    m_drag = Drag::None;
}

void WaveformView::mouseDoubleClickEvent(QMouseEvent* e)
{
    if (e->pos().y() < kRulerH) {
        const int mk = markerAt(e->pos().x());
        if (mk >= 0)
            emit markerRenameRequested(mk);
        return;
    }
    const int64_t t = frameAt(e->pos().x());
    const ClipList& clips = m_project->clips();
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
    if (x < 0)
        setView(m_start - visible * 0.05, m_fpp);
    else if (x > width())
        setView(m_start + visible * 0.05, m_fpp);
    const int64_t t = std::clamp<int64_t>(frameAt(std::clamp(x, 0, width())), 0, m_project->length());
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
    const int64_t t = std::clamp<int64_t>(frameAt(e->pos().x()), 0, m_project->length());
    if (!hasSelection() || t < m_selA || t > m_selB)
        setCursorFrame(t);
    emit contextMenuAt(e->globalPos(), t);
}

void WaveformView::leaveEvent(QEvent*)
{
    if (m_drag == Drag::None)
        emit message(QString());
}

} // namespace tc
