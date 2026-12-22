// SPDX-License-Identifier: GPL-3.0-only
#include "MeterPanel.h"

#include "../app/AppSettings.h"
#include "../app/Theme.h"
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
    void feed(const MeterSnapshot& s)
    {
        const qint64 now = m_clock.elapsed();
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
            m_peak[c] = std::max(-120.0, m_peak[c] - 12.0 * dt); // digital peak meter: about 12 dB a second
            if (now - m_holdTime[c] > 1500)
                m_hold[c] = std::max(m_peak[c], m_hold[c] - 24.0 * dt);
        }
    }
    // More room for the upper part of the scale, where the work is done.
    static double frac(double db)
    {
        if (db >= -20) return 0.38 + 0.62 * (db + 20.0) / 20.0;
        if (db >= -40) return 0.13 + 0.25 * (db + 40.0) / 20.0;
        return std::max(0.0, 0.13 * (db + 60.0) / 20.0);
    }
    QRect area() const { return rect().adjusted(30, 42, -8, -16); }
    void mousePressEvent(QMouseEvent* e) override
    {
        if (e->pos().y() < 42)
            reset();
    }
    void paintEvent(QPaintEvent*) override
    {
        const Theme::Colors& c = Theme::colors();
        QPainter p(this);
        const QRect a = area();
        const int nb = channels;
        const int gap = 8;
        const int barW = std::min(52, (a.width() - gap * (nb - 1)) / nb);
        const int total = nb * barW + (nb - 1) * gap;
        const int x0 = a.left() + (a.width() - total) / 2;
        const auto yOf = [&](double db) { return a.bottom() - int(std::round(frac(db) * a.height())); };
        p.setFont(fontOf(this, 7));
        for (int db : {0, -3, -6, -9, -12, -15, -18, -20, -30, -40, -50, -60}) {
            const int y = yOf(db);
            p.setPen(db == 0 ? c.meterRed : c.muted);
            p.drawText(QRect(x0 - 34, y - 7, 28, 14), Qt::AlignRight | Qt::AlignVCenter, db == 0 ? QStringLiteral("0") : QString::number(db).replace(QLatin1Char('-'), QChar(0x2212)));
            p.setPen(c.grid);
            p.drawLine(x0 - 4, y, x0 - 1, y);
        }
        // LED segments, 3 px with a 1 px gap
        const int segH = 3, step = 4;
        for (int ch = 0; ch < nb; ++ch) {
            const int x = x0 + ch * (barW + gap);
            p.fillRect(QRect(x - 1, a.top() - 1, barW + 2, a.height() + 3), c.meterBg);
            for (int y = a.bottom(); y > a.top(); y -= step) {
                const double f = double(a.bottom() - y) / a.height();
                // dB of this segment
                double db;
                if (f >= 0.38) db = -20.0 + (f - 0.38) / 0.62 * 20.0;
                else if (f >= 0.13) db = -40.0 + (f - 0.13) / 0.25 * 20.0;
                else db = -60.0 + f / 0.13 * 20.0;
                const QColor col = db > -3 ? c.meterRed : db > -12 ? c.meterYellow : c.meterGreen;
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
            const QRect lamp(x, 2, barW, 12);
            p.fillRect(lamp, m_over[ch] ? c.meterRed : c.meterBg);
            p.setFont(fontOf(this, 6.5, true));
            p.setPen(m_over[ch] ? QColor(Qt::white) : c.faint);
            p.drawText(lamp, Qt::AlignCenter, QStringLiteral("OVER"));
            p.setFont(fontOf(this, 9, true, true));
            p.setPen(m_max[ch] > -0.1 ? c.meterRed : c.text);
            const QString txt = m_max[ch] <= -120 ? QStringLiteral("−∞") : QString::number(m_max[ch], 'f', 1).replace(QLatin1Char('-'), QChar(0x2212));
            p.drawText(QRect(x - 10, 16, barW + 20, 20), Qt::AlignCenter, txt);
        }
        p.setFont(fontOf(this, 6.5));
        p.setPen(c.faint);
        p.drawText(QRect(x0 - 40, height() - 13, 36, 13), Qt::AlignCenter, QStringLiteral("dBFS"));
    }

private:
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
        setFixedHeight(220);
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
    int heightForWidth(int w) const override { return w + 40; }
    bool hasHeightForWidth() const override { return true; }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Theme::Colors& c = Theme::colors();
        QPainter p(this);
        const int side = std::max(40, std::min(width() - 8, height() - 40));
        const QRect sr((width() - side) / 2, 0, side, side);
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
        // correlation
        const QRect track(14, sr.bottom() + 8, width() - 28, 10);
        p.fillRect(track, c.meterBg);
        const int mid = track.center().x();
        const int xv = mid + int(m_corr * track.width() / 2.0);
        const QColor col = m_corr < -0.05 ? c.meterRed : m_corr < 0.3 ? c.meterYellow : c.meterGreen;
        p.fillRect(QRect(QPoint(std::min(mid, xv), track.top() + 1), QPoint(std::max(mid, xv), track.bottom() - 1)), col);
        p.setPen(c.muted);
        p.drawLine(mid, track.top() - 2, mid, track.bottom() + 2);
        p.setFont(fontOf(this, 7));
        p.drawText(QRect(0, track.top() - 2, 14, 14), Qt::AlignCenter, QStringLiteral("−1"));
        p.drawText(QRect(width() - 14, track.top() - 2, 14, 14), Qt::AlignCenter, QStringLiteral("+1"));
        p.drawText(QRect(0, track.bottom() + 1, width(), 13), Qt::AlignCenter,
                   QCoreApplication::translate("tc::MeterPanel", "Phase %1").arg(m_corr, 0, 'f', 2));
    }

private:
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
    for (int r : {-20, -18, -16, -14, -12})
        m_refBox->addItem(tr("0 VU = %1 dBFS").arg(QString::number(r).replace(QLatin1Char('-'), QChar(0x2212))), r);
    m_refBox->setToolTip(tr("The digital level that reads 0 VU (−18 dBFS is the usual choice; −20 for film, −14 for loud music)"));
    head->addWidget(m_refBox, 1);
    head->addWidget(new HelpButton(QStringLiteral("meters"), this));
    lay->addLayout(head);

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

    m_vuRef = AppSettings::vuReferenceDb();
    m_refBox->setCurrentIndex(std::max(0, m_refBox->findData(int(m_vuRef))));
    connect(m_refBox, &QComboBox::currentIndexChanged, this, [this]() {
        m_vuRef = m_refBox->currentData().toInt();
        AppSettings::setVuReferenceDb(m_vuRef);
    });
    updateLayout();
}

void MeterPanel::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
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
