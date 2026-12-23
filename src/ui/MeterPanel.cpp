// SPDX-License-Identifier: GPL-3.0-only
#include "MeterPanel.h"

#include "../app/AppSettings.h"
#include "../app/Theme.h"
#include "../dsp/MeterScale.h"
#include "Hardware.h"

#include <QComboBox>
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>

#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace tc {

namespace {
double toDb(double v) { return v > 1e-9 ? 20.0 * std::log10(v) : -180.0; }

QFont fontOf(const QWidget* w, double pt, bool bold = false, bool mono = false)
{
    QFont f = w->font();
    if (mono)
        f.setFamilies({QStringLiteral("Consolas"), QStringLiteral("Cascadia Mono")});
    f.setPointSizeF(pt);
    f.setBold(bold);
    return f;
}
} // namespace

// ---------------------------------------------------------------- digital peak bars

class DigitalBars : public QWidget {
public:
    explicit DigitalBars(QWidget* parent) : QWidget(parent)
    {
        m_clock.start();
        setMinimumHeight(220);
        setToolTip(QCoreApplication::translate("tc::MeterPanel", "Sample peak in dBFS. Click the numbers or the OVER lamps to reset them."));
        connect(Theme::Notifier::instance(), &Theme::Notifier::changed, this, qOverload<>(&QWidget::update));
    }
    int channels = 2;
    bool compact = false; // VU bars at the outer sides, moving as the needles do
    double vuRef = -18;
    void feed(const MeterSnapshot& s)
    {
        const qint64 now = m_clock.elapsed();
        for (int c = 0; c < 2; ++c) {
            m_vuTarget[c] = c < channels ? std::clamp(vuPos(toDb(s.vu[c]) - vuRef), 0.0, 1.04) : 0.0;
            if (c < channels && s.peak[c] >= 0.794f) { // −2 dBFS, as on the needle meter
                m_peakLamp[c] = true;
                m_peakLampTime[c] = now;
            }
        }
        decay(now);
        for (int c = 0; c < channels; ++c) {
            const double pk = toDb(s.peak[c]);
            m_peak[c] = std::max(m_peak[c], pk);
            if (pk >= m_hold[c]) {
                m_hold[c] = pk;
                m_holdTime[c] = now;
            }
            m_max[c] = std::max(m_max[c], pk);
            if (s.clipped[c])
                m_over[c] = true;
        }
        update();
    }
    void idle()
    {
        m_vuTarget[0] = m_vuTarget[1] = 0;
        decay(m_clock.elapsed());
        update();
    }
    void reset()
    {
        for (int c = 0; c < 2; ++c) {
            m_max[c] = m_hold[c] = -120;
            m_over[c] = false;
        }
        update();
    }

protected:
    void decay(qint64 now)
    {
        const double dt = std::clamp((now - m_last) / 1000.0, 0.0, 0.5);
        m_last = now;
        for (int c = 0; c < 2; ++c) {
            // The value already has the VU movement (300 ms); only the frames are smoothed, as for the needle.
            m_vu[c] += (m_vuTarget[c] - m_vu[c]) * std::min(1.0, dt * 30.0);
            if (now - m_peakLampTime[c] > 1500)
                m_peakLamp[c] = false;
            m_peak[c] = std::max(-120.0, m_peak[c] - 12.0 * dt); // digital peak meter: about 12 dB a second
            if (now - m_holdTime[c] > 1500)
                m_hold[c] = std::max(m_peak[c], m_hold[c] - 24.0 * dt);
        }
    }
    // Height of a VU value: the place of the needle on its scale (−20 to +3)
    static double vuPos(double vu) { return std::pow(10.0, vu / 20.0) / 1.4125; }
    // Colour of the VU numbers: tells them from the dBFS ones
    static QColor vuInk() { return Theme::isDark() ? QColor(0xF2, 0xD9, 0x8C) : QColor(0x8A, 0x62, 0x00); }
    // One VU bar with its scale outside and the PEAK lamp on top
    void paintVu(QPainter& p, const QRect& bar, int ch)
    {
        const Theme::Colors& c = Theme::colors();
        const bool left = ch == 0;
        p.fillRect(bar.adjusted(-1, -1, 1, 1), c.meterBg);
        const double zero = vuPos(0);
        for (int y = bar.bottom(); y > bar.top(); y -= 4) {
            const double f = double(bar.bottom() - y) / bar.height();
            const QColor col = f >= zero ? c.meterRed : QColor(0xF2, 0xD9, 0x8C); // the cream of a VU face, red above 0
            QColor off = col;
            off.setAlpha(Theme::isDark() ? 34 : 60);
            p.fillRect(QRect(bar.left(), y - 2, bar.width(), 3), m_vu[ch] >= f && m_vu[ch] > 0.004 ? col : off);
        }
        for (int vu : {-20, -10, -7, -5, -3, -1, 0, 1, 2, 3}) {
            const int y = bar.bottom() - int(std::round(vuPos(vu) * bar.height()));
            const bool major = vu == -20 || vu == -10 || vu == -5 || vu == 0 || vu == 3;
            const QColor col = vu >= 0 ? c.meterRed : vuInk();
            p.setPen(col);
            // Marks on the outer side of both bars; the numbers stand once, beside those in dBFS
            if (left) {
                p.drawLine(bar.left() - (major ? 6 : 4), y, bar.left() - 2, y);
                p.setFont(fontOf(this, major ? 8 : 7, major));
                p.drawText(QRect(bar.left() - 30, y - 8, 22, 16), Qt::AlignRight | Qt::AlignVCenter, QString::number(std::abs(vu)));
            } else {
                p.drawLine(bar.right() + 3, y, bar.right() + (major ? 7 : 5), y);
            }
        }
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(m_peakLamp[ch] ? QColor(0xFF, 0x3B, 0x2A) : QColor(0x6A, 0x2A, 0x22));
        p.drawEllipse(QPointF(bar.center().x() + 0.5, 8.5), 7, 7);
        p.setRenderHint(QPainter::Antialiasing, false);
        p.setFont(fontOf(this, 8, true));
        p.setPen(m_peakLamp[0] || (channels == 2 && m_peakLamp[1]) ? c.meterRed : c.muted);
        if (left) // the name stands once, for the lamps of both sides
            p.drawText(QRect(bar.left() - 60, 0, 54, 17), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("PEAK"));
        p.setPen(vuInk());
        p.setFont(fontOf(this, 7.5, true));
        p.drawText(QRect(bar.left() - 8, bar.bottom() + 3, bar.width() + 16, 12), Qt::AlignCenter, QStringLiteral("VU"));
    }
    // More room for the upper part of the scale, where the work is done.
    static double frac(double db) { return meterFrac(db); }
    int head() const { return 42; } // lamps and numbers over the bars
    QRect area() const { return rect().adjusted(30, head(), -8, -16); }
    void mousePressEvent(QMouseEvent* e) override
    {
        if (e->pos().y() < head())
            reset();
    }
    void paintEvent(QPaintEvent*) override
    {
        const Theme::Colors& c = Theme::colors();
        QPainter p(this);
        const QRect a = area();
        const int nb = channels;
        // Compact: the numbers side by side, dBFS and VU, then four bars of one width: VU L, L, R, VU R
        constexpr int kDbScale = 28, kScale = 30, kVuGap = 6, kEdge = 7;
        const int gap = compact ? 14 : 8; // compact: room for the two numbers over the bars
        const int fixed = kDbScale + kScale + 2 * kVuGap + gap + kEdge;
        const int barW = compact ? std::clamp((width() - fixed) / 4, 16, 36) : std::min(52, (a.width() - gap * (nb - 1)) / nb);
        const int total = nb * barW + (nb - 1) * gap;
        const int whole = kDbScale + kScale + total + nb * (barW + kVuGap) + (nb == 2 ? kEdge : 0);
        const int x0 = compact ? std::max(0, (width() - whole) / 2) + kDbScale + kScale + barW + kVuGap : a.left() + (a.width() - total) / 2;
        if (compact) {
            paintVu(p, QRect(x0 - kVuGap - barW, a.top(), barW, a.height()), 0);
            if (nb == 2)
                paintVu(p, QRect(x0 + total + kVuGap, a.top(), barW, a.height()), 1);
        }
        const auto yOf = [&](double db) { return a.bottom() - int(std::round(frac(db) * a.height())); };
        p.setFont(fontOf(this, 7));
        for (int db : {0, -3, -6, -9, -12, -15, -18, -20, -30, -40, -50, -60}) {
            const int y = yOf(db);
            if (std::abs(y - yOf(vuRef)) < 13)
                continue; // the reference level is drawn here
            const bool major = db == 0 || db == -6 || db == -12 || db == -20 || db == -40 || db == -60;
            p.setFont(fontOf(this, major ? 8 : 7, major));
            p.setPen(db == 0 ? c.meterRed : major ? c.text : c.muted);
            const int right = compact ? x0 - kVuGap - barW - kScale : x0 - 6;
            p.drawText(QRect(right - 30, y - 8, 30, 16), Qt::AlignRight | Qt::AlignVCenter, db == 0 ? QStringLiteral("0") : QString::number(db).replace(QLatin1Char('-'), QChar(0x2212)));
            // Marks right at the bars, between them all the way across
            p.setPen(db == 0 ? c.meterRed : c.muted);
            p.drawLine(x0 - (compact ? 4 : 5), y, x0 - 2, y);
            if (nb == 2)
                p.drawLine(x0 + barW + 1, y, x0 + barW + gap - 2, y);
        }
        { // The reference level chosen below: here is 0 VU
            const int y = yOf(vuRef);
            const int right = compact ? x0 - kVuGap - barW - kScale : x0 - 6;
            p.setPen(vuInk());
            p.setFont(fontOf(this, 8.5, true));
            p.drawText(QRect(right - 34, y - 8, 34, 16), Qt::AlignRight | Qt::AlignVCenter, QString::number(int(vuRef)).replace(QLatin1Char('-'), QChar(0x2212)));
            p.fillRect(QRect(x0 - (compact ? 5 : 6), y - 1, compact ? 4 : 5, 3), vuInk());
            if (nb == 2)
                p.fillRect(QRect(x0 + barW + 1, y - 1, gap - 2, 3), vuInk());
            if (!compact) {
                p.fillRect(QRect(x0 + total + 1, y - 1, 6, 3), vuInk());
                p.drawText(QRect(x0 + total + 11, y - 8, 50, 16), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("0 VU"));
            }
        }
        // LED segments, 3 px with a 1 px gap
        const int segH = 3, step = 4;
        for (int ch = 0; ch < nb; ++ch) {
            const int x = x0 + ch * (barW + gap);
            p.fillRect(QRect(x - 1, a.top() - 1, barW + 2, a.height() + 3), c.meterBg);
            for (int y = a.bottom(); y > a.top(); y -= step) {
                const double f = double(a.bottom() - y) / a.height();
                const double db = meterDb(f); // of this segment
                const int zone = meterZone(db, vuRef);
                const QColor col = zone == 2 ? c.meterRed : zone == 1 ? c.meterYellow : c.meterGreen;
                const bool lit = m_peak[ch] >= db;
                QColor off = col;
                off.setAlpha(Theme::isDark() ? 34 : 48);
                p.fillRect(QRect(x, y - segH + 1, barW, segH), lit ? col : off);
            }
            if (m_hold[ch] > -60) {
                const int yh = yOf(m_hold[ch]);
                p.fillRect(QRect(x, yh - 1, barW, 2), m_hold[ch] > -3 ? c.meterRed : c.text);
            }
            p.setPen(c.muted);
            p.setFont(fontOf(this, 7.5, true));
            p.drawText(QRect(x, a.bottom() + 3, barW, 12), Qt::AlignCenter, nb == 1 ? QStringLiteral("1CH") : (ch == 0 ? QStringLiteral("L") : QStringLiteral("R")));
            // OVER lamp and the highest value
            const int lampW = std::max(barW, 28);
            const QRect lamp(x + (barW - lampW) / 2, 2, lampW, 12);
            p.fillRect(lamp, m_over[ch] ? c.meterRed : c.meterBg);
            p.setFont(fontOf(this, 6.5, true));
            p.setPen(m_over[ch] ? QColor(Qt::white) : c.faint);
            p.drawText(lamp, Qt::AlignCenter, QStringLiteral("OVER"));
            p.setFont(fontOf(this, compact ? 8 : 9, true, true));
            p.setPen(m_max[ch] > -0.1 ? c.meterRed : c.text);
            const QString txt = m_max[ch] <= -120 ? QStringLiteral("−∞") : QString::number(m_max[ch], 'f', 1).replace(QLatin1Char('-'), QChar(0x2212));
            p.drawText(QRect(x - 10, compact ? 19 : 16, barW + 20, compact ? 16 : 20), Qt::AlignCenter, txt);
        }
        p.setFont(fontOf(this, 6.5));
        p.setPen(c.faint);
        if (compact) { // the VU numbers stand beside a bar that is named
            const int left = x0 - kVuGap - barW - kScale;
            p.setPen(c.text);
            p.drawText(QRect(left - 32, height() - 13, 34, 13), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("dBFS"));
        } else {
            p.drawText(QRect(x0 - 40, height() - 13, 36, 13), Qt::AlignCenter, QStringLiteral("dBFS"));
        }
    }

private:
    double m_vu[2] = {0, 0}, m_vuTarget[2] = {0, 0};
    bool m_peakLamp[2] = {false, false};
    qint64 m_peakLampTime[2] = {0, 0};
    double m_peak[2] = {-120, -120}, m_hold[2] = {-120, -120}, m_max[2] = {-120, -120};
    qint64 m_holdTime[2] = {0, 0};
    bool m_over[2] = {false, false};
    QElapsedTimer m_clock;
    qint64 m_last = 0;
};

// ---------------------------------------------------------------- phase

class PhaseView : public QWidget {
public:
    explicit PhaseView(QWidget* parent) : QWidget(parent)
    {
        setCompact(false);
        setToolTip(QCoreApplication::translate("tc::MeterPanel", "Goniometer (L/R scope) and phase correlation: +1 is mono, 0 is wide stereo, below 0 is out of phase."));
        connect(Theme::Notifier::instance(), &Theme::Notifier::changed, this, qOverload<>(&QWidget::update));
    }
    void feed(const MeterSnapshot& s)
    {
        m_corr = s.correlation;
        if (!s.scope.empty())
            m_scope = s.scope;
        update();
    }
    void idle()
    {
        if (!m_scope.empty()) {
            m_scope.clear();
            update();
        }
    }
    int heightForWidth(int w) const override { return m_compact ? 34 : w + 40; }
    bool hasHeightForWidth() const override { return true; }
    void setCompact(bool on) // narrow: only the bar from −1 to +1
    {
        m_compact = on;
        setFixedHeight(on ? 34 : 220);
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        const int side = std::max(40, std::min(width() - 8, height() - 40));
        const QRect sr = m_compact ? QRect(0, -4, width(), 0) : QRect((width() - side) / 2, 0, side, side);
        if (!m_compact)
            paintScope(p, sr);
        paintCorrelation(p, sr.bottom() + 8);
    }
    void paintScope(QPainter& p, const QRect& sr)
    {
        const Theme::Colors& c = Theme::colors();
        p.fillRect(sr, c.meterBg);
        p.setPen(QColor(0x4A, 0x50, 0x5A));
        const QPoint ctr = sr.center();
        p.drawLine(sr.left(), ctr.y(), sr.right(), ctr.y());
        p.drawLine(ctr.x(), sr.top(), ctr.x(), sr.bottom());
        p.drawLine(sr.topLeft(), sr.bottomRight());
        p.drawLine(sr.bottomLeft(), sr.topRight());
        p.setFont(fontOf(this, 7));
        p.setPen(QColor(0x9A, 0xA0, 0xA6));
        p.drawText(sr.adjusted(3, 2, 0, 0), Qt::AlignLeft | Qt::AlignTop, QStringLiteral("L"));
        p.drawText(sr.adjusted(0, 2, -3, 0), Qt::AlignRight | Qt::AlignTop, QStringLiteral("R"));
        p.drawText(sr.adjusted(0, 2, 0, 0), Qt::AlignHCenter | Qt::AlignTop, QStringLiteral("M"));
        p.setRenderHint(QPainter::Antialiasing, true);
        QColor dot = c.meterRms;
        dot.setAlpha(150);
        p.setPen(Qt::NoPen);
        p.setBrush(dot);
        const double r = sr.width() / 2.0 - 2;
        // Rotated 45 degrees: mono (L = R) is vertical, out of phase is horizontal.
        for (size_t i = 0; i + 1 < m_scope.size(); i += 2) {
            const double l = m_scope[i], rr = m_scope[i + 1];
            double xs = (rr - l) * 0.7071, ys = (l + rr) * 0.7071;
            const double mag = std::sqrt(xs * xs + ys * ys);
            if (mag > 1.0) { xs /= mag; ys /= mag; }
            p.drawRect(QRectF(ctr.x() + xs * r - 0.6, ctr.y() - ys * r - 0.6, 1.4, 1.4));
        }
        p.setRenderHint(QPainter::Antialiasing, false);
    }
    void paintCorrelation(QPainter& p, int top)
    {
        const Theme::Colors& c = Theme::colors();
        const QRect track(16, top, width() - 32, 10);
        p.fillRect(track, c.meterBg);
        const int mid = track.center().x();
        const int xv = mid + int(m_corr * track.width() / 2.0);
        const QColor col = m_corr < -0.05 ? c.meterRed : m_corr < 0.3 ? c.meterYellow : c.meterGreen;
        p.fillRect(QRect(QPoint(std::min(mid, xv), track.top() + 1), QPoint(std::max(mid, xv), track.bottom() - 1)), col);
        p.setPen(c.muted);
        p.drawLine(mid, track.top() - 2, mid, track.bottom() + 2);
        p.setFont(fontOf(this, 7));
        p.drawText(QRect(0, track.top() - 2, 15, 14), Qt::AlignCenter, QStringLiteral("−1"));
        p.drawText(QRect(width() - 15, track.top() - 2, 15, 14), Qt::AlignCenter, QStringLiteral("+1"));
        p.drawText(QRect(0, track.bottom() + 1, width(), 13), Qt::AlignCenter,
                   QCoreApplication::translate("tc::MeterPanel", "Phase %1").arg(m_corr, 0, 'f', 2));
    }

private:
    bool m_compact = false;
    double m_corr = 0;
    std::vector<float> m_scope;
};

// ---------------------------------------------------------------- loudness

class LoudnessView : public QWidget {
public:
    explicit LoudnessView(QWidget* parent) : QWidget(parent)
    {
        setFixedHeight(56);
        setCursor(Qt::PointingHandCursor);
        setToolTip(QCoreApplication::translate("tc::MeterPanel", "Loudness (ITU-R BS.1770). Click to measure the integrated value again."));
        connect(Theme::Notifier::instance(), &Theme::Notifier::changed, this, qOverload<>(&QWidget::update));
    }
    std::function<void()> onReset;
    void setCompact(bool on) // narrow: one value a line
    {
        m_compact = on;
        setFixedHeight(on ? 78 : 56);
        update();
    }
    void feed(const MeterSnapshot& s)
    {
        m_v[0] = s.momentaryLufs;
        m_v[1] = s.shortTermLufs;
        m_v[2] = s.integratedLufs;
        update();
    }
    void resetIntegrated()
    {
        m_v[2] = -200;
        update();
    }

protected:
    void mousePressEvent(QMouseEvent*) override
    {
        resetIntegrated();
        if (onReset) onReset();
    }
    void paintEvent(QPaintEvent*) override
    {
        const Theme::Colors& c = Theme::colors();
        QPainter p(this);
        const QRect lr = rect();
        p.fillRect(lr, c.raised);
        const QString labels[3] = {QCoreApplication::translate("tc::MeterPanel", "Momentary"),
                                   QCoreApplication::translate("tc::MeterPanel", "Short-term"),
                                   QCoreApplication::translate("tc::MeterPanel", "Integrated")};
        if (m_compact) {
            for (int k = 0; k < 3; ++k) {
                const QRect row(lr.left() + 8, lr.top() + 4 + k * 19, lr.width() - 16, 18);
                p.setPen(c.muted);
                p.setFont(fontOf(this, 7.5));
                p.drawText(row, Qt::AlignLeft | Qt::AlignVCenter, labels[k]);
                p.setPen(c.text);
                p.setFont(fontOf(this, 10, true, true));
                p.drawText(row, Qt::AlignRight | Qt::AlignVCenter, m_v[k] <= -70 ? QStringLiteral("—") : QString::number(m_v[k], 'f', 1).replace(QLatin1Char('-'), QChar(0x2212)));
            }
            p.setPen(c.faint);
            p.setFont(fontOf(this, 7));
            p.drawText(lr.adjusted(0, 0, -8, -3), Qt::AlignRight | Qt::AlignBottom, QStringLiteral("LUFS"));
            return;
        }
        const int colW = lr.width() / 3;
        for (int k = 0; k < 3; ++k) {
            const QRect cell(lr.left() + k * colW, lr.top() + 4, colW, lr.height() - 8);
            p.setPen(c.muted);
            p.setFont(fontOf(this, 7));
            p.drawText(cell, Qt::AlignHCenter | Qt::AlignTop, labels[k]);
            p.setPen(c.text);
            p.setFont(fontOf(this, 9, true, true));
            const QString v = m_v[k] <= -70 ? QStringLiteral("—") : QString::number(m_v[k], 'f', 1).replace(QLatin1Char('-'), QChar(0x2212));
            p.drawText(cell.adjusted(0, 14, 0, 0), Qt::AlignHCenter | Qt::AlignTop, v);
        }
        p.setPen(c.faint);
        p.setFont(fontOf(this, 7));
        p.drawText(lr.adjusted(0, 0, 0, -3), Qt::AlignHCenter | Qt::AlignBottom, QStringLiteral("LUFS"));
    }

private:
    bool m_compact = false;
    double m_v[3] = {-200, -200, -200};
};

// ---------------------------------------------------------------- panel

MeterPanel::MeterPanel(QWidget* parent) : QWidget(parent)
{
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(4, 0, 4, 0);
    lay->setSpacing(6);
    auto* head = new QHBoxLayout;
    head->setSpacing(4);
    m_refBox = new QComboBox(this);
    m_refBox->setObjectName(QStringLiteral("meterReference"));
    for (int r : {-20, -18, -16, -14, -12})
        m_refBox->addItem(QString(), r);
    nameLevels();
    m_refBox->setToolTip(tr("The reference level of all meters: the digital level that reads 0 VU. The digital meters mark it and turn yellow above it. (−18 dBFS is the usual choice; −20 for film, −14 for loud music)"));
    head->addWidget(m_refBox, 1);
    head->addWidget(new HelpButton(QStringLiteral("meters"), this));

    // VU: L and R side by side, keeping the face's proportions
    m_vuRow = new QWidget(this);
    auto* vl = new QHBoxLayout(m_vuRow);
    vl->setContentsMargins(0, 0, 0, 0);
    vl->setSpacing(6);
    m_vu[0] = new NeedleMeter(NeedleMeter::Kind::Vu, QStringLiteral("L"), m_vuRow);
    m_vu[1] = new NeedleMeter(NeedleMeter::Kind::Vu, QStringLiteral("R"), m_vuRow);
    for (NeedleMeter* m : m_vu) {
        m->setMinimumSize(100, 58);
        vl->addWidget(m);
    }
    lay->addWidget(m_vuRow);

    // Digital peak bars under it
    m_bars = new DigitalBars(this);
    lay->addWidget(m_bars, 1);
    m_phase = new PhaseView(this);
    lay->addWidget(m_phase);
    m_loud = new LoudnessView(this);
    m_loud->onReset = [this]() { emit resetLoudness(); };
    lay->addWidget(m_loud);
    lay->addLayout(head); // the choice of the 0 VU level, under everything

    m_vuRef = AppSettings::vuReferenceDb();
    m_bars->vuRef = m_vuRef;
    m_refBox->setCurrentIndex(std::max(0, m_refBox->findData(int(m_vuRef))));
    connect(m_refBox, &QComboBox::currentIndexChanged, this, [this]() {
        m_vuRef = m_refBox->currentData().toInt();
        m_bars->vuRef = m_vuRef;
        m_bars->update();
        AppSettings::setVuReferenceDb(m_vuRef);
        emit referenceChanged(m_vuRef);
    });
    updateLayout();
}

void MeterPanel::nameLevels()
{
    for (int i = 0; i < m_refBox->count(); ++i) {
        const QString db = QString::number(m_refBox->itemData(i).toInt()).replace(QLatin1Char('-'), QChar(0x2212));
        m_refBox->setItemText(i, (m_compact ? tr("0 VU = %1") : tr("0 VU = %1 dBFS")).arg(db));
    }
}

void MeterPanel::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    const bool compact = width() < kCompactBelow;
    if (compact != m_compact) {
        m_compact = compact;
        m_loud->setCompact(compact);
        m_phase->setCompact(compact);
        nameLevels();
        updateLayout();
    }
    fitVuRow();
}

void MeterPanel::fitVuRow()
{
    // Each face is 1.72 : 1; in 1CH the single meter keeps the size it has in 2CH.
    const QMargins m = layout()->contentsMargins();
    const int w = (width() - m.left() - m.right() - 6) / 2;
    const int h = std::max(58, int(w / 1.72));
    m_vuRow->setFixedHeight(h);
    for (NeedleMeter* n : m_vu)
        n->setMaximumWidth(m_channels == 1 ? w : QWIDGETSIZE_MAX);
}

void MeterPanel::updateLayout()
{
    m_bars->channels = m_channels;
    m_bars->compact = m_compact;
    m_vuRow->setVisible(!m_compact);
    m_vu[0]->setVisible(true);
    m_vu[1]->setVisible(m_channels == 2);
    m_phase->setVisible(m_channels == 2);
    static_cast<QHBoxLayout*>(m_vuRow->layout())->setAlignment(m_vu[0], m_channels == 1 ? Qt::AlignHCenter : Qt::Alignment());
    fitVuRow();
    m_bars->update();
}

void MeterPanel::setChannels(int ch)
{
    m_channels = ch == 1 ? 1 : 2;
    m_vu[0]->setCaption(m_channels == 1 ? QStringLiteral("1CH") : QStringLiteral("L"));
    updateLayout();
}

void MeterPanel::feed(const MeterSnapshot& s)
{
    m_bars->feed(s);
    for (int c = 0; c < m_channels; ++c) {
        m_vu[c]->setVu(toDb(s.vu[c]) - m_vuRef);
        if (s.peak[c] >= 0.794f) // −2 dBFS
            m_vu[c]->setPeak(true);
    }
    if (m_channels == 2)
        m_phase->feed(s);
    m_loud->feed(s);
}

void MeterPanel::idle()
{
    m_bars->idle();
    m_vu[0]->rest();
    m_vu[1]->rest();
    m_phase->idle();
}

void MeterPanel::resetHolds()
{
    m_bars->reset();
    m_loud->resetIntegrated();
    emit resetLoudness();
}

} // namespace tc
