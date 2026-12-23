// SPDX-License-Identifier: GPL-3.0-only
#include "Hardware.h"
#include "AutomationBar.h"

#include "../app/Theme.h"
#include "../dsp/MeterScale.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QPushButton>
#include <QTextBrowser>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>

namespace tc {

namespace {

constexpr double kPi = std::numbers::pi;

QFont smallFont(const QWidget* w, double pt, bool bold = false)
{
    QFont f = w->font();
    f.setPointSizeF(pt);
    f.setBold(bold);
    return f;
}

QFont monoFont(const QWidget* w, double pt)
{
    QFont f = w->font();
    f.setFamilies({QStringLiteral("Consolas"), QStringLiteral("Cascadia Mono")});
    f.setPointSizeF(pt);
    f.setBold(true);
    return f;
}

QPointF polar(QPointF c, double r, double deg)
{
    const double a = deg * kPi / 180.0;
    return {c.x() + r * std::cos(a), c.y() - r * std::sin(a)};
}

} // namespace

// ================================================================ Knob

Knob::Knob(const QString& label, double min, double max, double def, Scale scale, QWidget* parent)
    : QWidget(parent), m_label(label), m_min(min), m_max(max), m_def(def), m_value(def), m_scale(scale)
{
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::SizeVerCursor);
    setToolTip(tr("Drag up or down (hold Shift for fine steps), or use the wheel. Double-click: back to the default. Right-click: type a value."));
    connect(Theme::Notifier::instance(), &Theme::Notifier::changed, this, qOverload<>(&QWidget::update));
}

void Knob::setDetents(const std::vector<double>& values)
{
    m_detents = values;
    setValue(m_value);
}

void Knob::setDecimals(int d, const QString& unit)
{
    m_decimals = d;
    m_unit = unit;
    update();
}

void Knob::setDiameter(int d)
{
    m_d = d;
    updateGeometry();
    update();
}

void Knob::setFader(bool on)
{
    m_fader = on;
    setSizePolicy(QSizePolicy::Fixed, on ? QSizePolicy::Expanding : QSizePolicy::Preferred);
    updateGeometry();
    update();
}

QRectF Knob::track() const { return {width() / 2.0 + 6, 28, 5, std::max(20.0, height() - 28.0 - 34.0)}; }

int Knob::topMargin() const
{
    if (!m_detents.empty())
        return 18 + 16; // room for the step labels above the knob
    return m_compact ? 18 + 6 : 18 + 9;
}

QSize Knob::sizeHint() const
{
    if (m_fader)
        return {78, 180};
    const int labels = m_detents.empty() ? 30 : 40;
    const int below = m_compact && m_detents.empty() ? 8 + 18 : 14 + 18;
    return {std::max(m_d + labels, 70), topMargin() + m_d + below + 2};
}

QString Knob::text(double v) const
{
    if (m_scale == Scale::Meter && v <= m_min)
        return QStringLiteral("−∞ dB");
    if (m_format)
        return m_format(v);
    QString s = QString::number(v, 'f', m_decimals);
    if (v < 0)
        s.replace(0, 1, QChar(0x2212)); // minus sign
    return m_unit.isEmpty() ? s : s + QLatin1Char(' ') + m_unit;
}

double Knob::toNorm(double v) const
{
    if (!m_detents.empty()) {
        size_t best = 0;
        for (size_t i = 1; i < m_detents.size(); ++i)
            if (std::abs(m_detents[i] - v) < std::abs(m_detents[best] - v))
                best = i;
        return m_detents.size() > 1 ? double(best) / double(m_detents.size() - 1) : 0.0;
    }
    v = std::clamp(v, m_min, m_max);
    if (m_scale == Scale::Meter)
        return volumeFrac(v);
    if (m_scale == Scale::Log && m_min > 0)
        return std::log(v / m_min) / std::log(m_max / m_min);
    return (v - m_min) / (m_max - m_min);
}

double Knob::fromNorm(double n) const
{
    n = std::clamp(n, 0.0, 1.0);
    if (!m_detents.empty())
        return m_detents[size_t(std::lround(n * double(m_detents.size() - 1)))];
    double v = m_scale == Scale::Meter ? volumeDb(n) : m_scale == Scale::Log && m_min > 0 ? m_min * std::pow(m_max / m_min, n) : m_min + n * (m_max - m_min);
    // Round to what is shown, so a value can be reached exactly (0.0 dB, 1000 Hz).
    int dec = m_decimals;
    if (m_scale == Scale::Log && v >= 100)
        dec = 0;
    const double k = std::pow(10.0, dec);
    v = std::round(v * k) / k;
    return std::clamp(v, m_min, m_max);
}

void Knob::setNorm(double n, bool emitSignal)
{
    const double v = fromNorm(n);
    if (v == m_value)
        return;
    m_value = v;
    update();
    if (emitSignal)
        emit changed(v);
}

void Knob::setValue(double v)
{
    m_value = m_detents.empty() ? std::clamp(v, m_min, m_max) : v;
    update();
}

void Knob::step(int steps, bool fine)
{
    if (!m_detents.empty()) {
        const double n = toNorm(m_value) + double(steps) / double(std::max<size_t>(1, m_detents.size() - 1));
        setNorm(n, true);
        return;
    }
    // At least one visible step, even when fine.
    const double before = m_value;
    double n = toNorm(m_value) + steps * (fine ? 0.002 : 0.02);
    setNorm(n, true);
    for (int i = 0; m_value == before && i < 50; ++i) {
        n += steps * 0.002;
        setNorm(n, true);
    }
}

QRectF Knob::knobRect() const
{
    const double cx = width() / 2.0;
    return {cx - m_d / 2.0, double(topMargin()), double(m_d), double(m_d)};
}

void Knob::paintFader()
{
    const Theme::Colors& c = Theme::colors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool on = isEnabled();
    p.setFont(smallFont(this, 7.5, true));
    p.setPen(m_automated ? autoColor() : on ? c.muted : c.faint);
    p.drawText(QRectF(0, 0, width(), 16), Qt::AlignCenter, m_label.toUpper());
    const QRectF t = track();
    const auto yOf = [&](double db) { return t.bottom() - toNorm(db) * t.height(); };
    p.setFont(smallFont(this, 6.5));
    for (int db : {12, 6, 0, -6, -12, -20, -40, -60}) {
        const double y = yOf(db);
        p.setPen(QPen(on ? c.muted : c.faint, db == 0 ? 1.4 : 0.9));
        p.drawLine(QPointF(t.left() - 9, y), QPointF(t.left() - 4, y));
        p.drawLine(QPointF(t.right() + 4, y), QPointF(t.right() + 9, y));
        const QString s = db == -60 ? QStringLiteral("−∞") : (db > 0 ? QStringLiteral("+%1").arg(db) : QString::number(db)).replace(QLatin1Char('-'), QChar(0x2212));
        p.setPen(on ? c.muted : c.faint);
        p.drawText(QRectF(0, y - 7, t.left() - 12, 14), Qt::AlignRight | Qt::AlignVCenter, s);
    }
    p.setPen(QPen(QColor(0x0C, 0x0D, 0x0F), 1));
    p.setBrush(QColor(0x10, 0x12, 0x15));
    p.drawRoundedRect(t, 2, 2);
    const double y = yOf(m_value);
    if (y < t.bottom() - 1) {
        p.setPen(Qt::NoPen);
        p.setBrush(!on ? c.faint : m_automated ? autoColor() : c.accent);
        p.drawRoundedRect(QRectF(t.left() + 1, y, t.width() - 2, t.bottom() - y), 1.5, 1.5);
    }
    const QRectF cap(t.center().x() - 14, y - 9, 28, 18);
    QLinearGradient g(cap.topLeft(), cap.bottomLeft());
    g.setColorAt(0.0, QColor(0x6A, 0x71, 0x7B));
    g.setColorAt(0.5, QColor(0x2C, 0x30, 0x36));
    g.setColorAt(1.0, QColor(0x4B, 0x51, 0x59));
    p.setBrush(g);
    p.setPen(hasFocus() ? QPen(c.accent, 1.4) : QPen(QColor(0x0C, 0x0D, 0x0F), 1.2));
    p.drawRoundedRect(cap, 3, 3);
    p.setPen(QPen(on ? QColor(0xF4, 0xF4, 0xF0) : QColor(0x99, 0x99, 0x99), 2));
    p.drawLine(QPointF(cap.left() + 3, y), QPointF(cap.right() - 3, y));
    const QRectF vr(4, height() - 19, width() - 8, 17);
    p.setPen(Qt::NoPen);
    p.setBrush(c.inset);
    p.drawRoundedRect(vr, 3, 3);
    p.setFont(monoFont(this, 8));
    p.setPen(on ? c.accent : c.faint);
    p.drawText(vr, Qt::AlignCenter, text(m_value));
}

void Knob::paintEvent(QPaintEvent*)
{
    if (m_fader) {
        paintFader();
        return;
    }
    const Theme::Colors& c = Theme::colors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool on = isEnabled();
    // label
    p.setFont(smallFont(this, 7.5, true));
    p.setPen(on ? c.muted : c.faint);
    if (m_automated)
        p.setPen(autoColor());
    p.drawText(QRectF(0, 0, width(), 16), Qt::AlignCenter, m_label.toUpper());

    const QRectF kr = knobRect();
    const QPointF ctr = kr.center();
    const double r = m_d / 2.0;
    const double n = toNorm(m_value);
    const double ang = 225.0 - 270.0 * n;

    // scale: ticks (and the steps of a stepped knob)
    p.setFont(smallFont(this, 6.5));
    if (!m_detents.empty()) {
        for (size_t i = 0; i < m_detents.size(); ++i) {
            const double a = 225.0 - 270.0 * double(i) / double(std::max<size_t>(1, m_detents.size() - 1));
            p.setPen(QPen(on ? c.muted : c.faint, 1.2));
            p.drawLine(polar(ctr, r + 3, a), polar(ctr, r + 7, a));
            const QPointF t = polar(ctr, r + 14, a);
            QString lab = QString::number(m_detents[i]);
            p.setPen(std::abs(m_detents[i] - m_value) < 1e-9 ? (on ? c.text : c.faint) : c.faint);
            p.drawText(QRectF(t.x() - 14, t.y() - 7, 28, 14), Qt::AlignCenter, lab);
        }
    } else {
        for (int i = 0; i <= 10; ++i) {
            const double a = 225.0 - 27.0 * i;
            p.setPen(QPen(on ? c.muted : c.faint, i == 0 || i == 10 || i == 5 ? 1.4 : 0.9));
            p.drawLine(polar(ctr, r + 3, a), polar(ctr, r + (i % 5 == 0 ? 7 : 5), a));
        }
        // lit arc of the value
        double from = 225.0;
        if (m_bipolar && m_min < 0 && m_max > 0)
            from = 225.0 - 270.0 * toNorm(0.0);
        QPen arc(!on ? c.faint : m_automated ? autoColor() : c.accent, 2.4);
        arc.setCapStyle(Qt::FlatCap);
        p.setPen(arc);
        const QRectF ar(ctr.x() - r - 1.5, ctr.y() - r - 1.5, 2 * r + 3, 2 * r + 3);
        p.drawArc(ar, int(from * 16), int((ang - from) * 16));
        // min / max under the knob
        p.setPen(m_compact ? Qt::transparent : c.faint);
        const QString lo = text(m_min).section(QLatin1Char(' '), 0, 0), hi = text(m_max).section(QLatin1Char(' '), 0, 0);
        const QPointF pl = polar(ctr, r + 9, 225), ph = polar(ctr, r + 9, -45);
        p.drawText(QRectF(pl.x() - 22, pl.y(), 30, 12), Qt::AlignRight | Qt::AlignTop, lo);
        p.drawText(QRectF(ph.x() - 8, ph.y(), 30, 12), Qt::AlignLeft | Qt::AlignTop, hi);
    }

    // knob body: a black cap with a skirt
    QRadialGradient g(ctr.x() - r * 0.35, ctr.y() - r * 0.45, r * 1.5);
    g.setColorAt(0.0, on ? QColor(0x6A, 0x71, 0x7B) : QColor(0x55, 0x58, 0x5E));
    g.setColorAt(0.55, on ? QColor(0x2C, 0x30, 0x36) : QColor(0x33, 0x35, 0x39));
    g.setColorAt(1.0, QColor(0x14, 0x16, 0x19));
    p.setPen(QPen(QColor(0x0C, 0x0D, 0x0F), 1.2));
    p.setBrush(g);
    p.drawEllipse(ctr, r, r);
    // inner cap
    QRadialGradient g2(ctr.x() - r * 0.2, ctr.y() - r * 0.3, r);
    g2.setColorAt(0.0, QColor(0x4B, 0x51, 0x59));
    g2.setColorAt(1.0, QColor(0x1D, 0x20, 0x24));
    p.setBrush(g2);
    p.setPen(QPen(QColor(0x0A, 0x0B, 0x0D, 160), 0.8));
    p.drawEllipse(ctr, r * 0.72, r * 0.72);
    // pointer
    QPen ptr(on ? QColor(0xF4, 0xF4, 0xF0) : QColor(0x99, 0x99, 0x99), std::max(2.0, m_d / 18.0));
    ptr.setCapStyle(Qt::RoundCap);
    p.setPen(ptr);
    p.drawLine(polar(ctr, r * 0.28, ang), polar(ctr, r * 0.92, ang));
    if (hasFocus()) {
        p.setPen(QPen(c.accent, 1, Qt::DotLine));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(ctr, r + 1.5, r + 1.5);
    }

    // value window
    const QRectF vr(4, kr.bottom() + (m_compact && m_detents.empty() ? 8 : 14), width() - 8, 17);
    p.setPen(Qt::NoPen);
    p.setBrush(c.inset);
    p.drawRoundedRect(vr, 3, 3);
    p.setFont(monoFont(this, 8));
    p.setPen(on ? c.accent : c.faint);
    p.drawText(vr, Qt::AlignCenter, text(m_value));
}

void Knob::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    setFocus(Qt::MouseFocusReason);
    m_dragging = true;
    m_dragNorm = toNorm(m_value);
    m_dragY = e->pos().y();
}

void Knob::mouseMoveEvent(QMouseEvent* e)
{
    if (!m_dragging)
        return;
    const bool fine = e->modifiers() & Qt::ShiftModifier;
    // The position is kept unrounded while dragging, so slow and fine moves add up.
    const double span = m_fader ? track().height() * (fine ? 8 : 1) : m_detents.empty() ? (fine ? 1600.0 : 180.0) : 28.0 * double(std::max<size_t>(1, m_detents.size() - 1));
    m_dragNorm = std::clamp(m_dragNorm + (m_dragY - e->pos().y()) / span, 0.0, 1.0);
    m_dragY = e->pos().y();
    setNorm(m_dragNorm, true);
}

void Knob::mouseReleaseEvent(QMouseEvent*) { m_dragging = false; }

void Knob::mouseDoubleClickEvent(QMouseEvent*)
{
    if (m_value != m_def) {
        m_value = m_def;
        update();
        emit changed(m_def);
    }
}

void Knob::wheelEvent(QWheelEvent* e)
{
    const int dy = e->angleDelta().y();
    if (dy == 0)
        return;
    step(dy > 0 ? 1 : -1, e->modifiers() & Qt::ShiftModifier);
    e->accept();
}

void Knob::keyPressEvent(QKeyEvent* e)
{
    const bool fine = e->modifiers() & Qt::ShiftModifier;
    switch (e->key()) {
    case Qt::Key_Up: step(1, fine); break;
    case Qt::Key_Down: step(-1, fine); break;
    case Qt::Key_PageUp: step(5, false); break;
    case Qt::Key_PageDown: step(-5, false); break;
    case Qt::Key_Home: setNorm(0, true); break;
    case Qt::Key_End: setNorm(1, true); break;
    default: QWidget::keyPressEvent(e); return;
    }
}

bool Knob::event(QEvent* e)
{
    // Keys the knob uses are not taken by the window's shortcuts while it has the focus.
    if (e->type() == QEvent::ShortcutOverride) {
        const int k = static_cast<QKeyEvent*>(e)->key();
        if (k == Qt::Key_Up || k == Qt::Key_Down || k == Qt::Key_PageUp || k == Qt::Key_PageDown || k == Qt::Key_Home || k == Qt::Key_End) {
            e->accept();
            return true;
        }
    }
    return QWidget::event(e);
}

void Knob::contextMenuEvent(QContextMenuEvent* e)
{
    QMenu menu(this);
    QAction* type = m_detents.empty() ? menu.addAction(tr("Type a value…")) : nullptr;
    QAction* reset = menu.addAction(tr("Back to %1").arg(text(m_def)));
    QAction* got = menu.exec(e->globalPos());
    if (got == reset) {
        mouseDoubleClickEvent(nullptr);
    } else if (got && got == type) {
        bool ok = false;
        const int dec = m_scale == Scale::Log && m_max >= 1000 ? 0 : m_decimals;
        const double v = QInputDialog::getDouble(this, m_label, m_unit.isEmpty() ? m_label : QStringLiteral("%1 (%2)").arg(m_label, m_unit),
                                                 m_value, m_min, m_max, dec, &ok);
        if (ok && v != m_value) {
            m_value = v;
            update();
            emit changed(v);
        }
    }
}

// ================================================================ PowerSwitch

PowerSwitch::PowerSwitch(const QString& text, QWidget* parent) : QAbstractButton(parent), m_lamp(0x3D, 0xE0, 0x7A)
{
    setText(text);
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
    connect(Theme::Notifier::instance(), &Theme::Notifier::changed, this, qOverload<>(&QWidget::update));
}

QSize PowerSwitch::sizeHint() const
{
    const QFontMetrics fm(smallFont(this, 8, true));
    return {fm.horizontalAdvance(text()) + 34, 26};
}

void PowerSwitch::paintEvent(QPaintEvent*)
{
    const Theme::Colors& c = Theme::colors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
    QLinearGradient g(r.topLeft(), r.bottomLeft());
    const bool down = isDown();
    g.setColorAt(0, down ? QColor(0x26, 0x29, 0x2E) : QColor(0x4A, 0x4F, 0x57));
    g.setColorAt(1, down ? QColor(0x33, 0x37, 0x3D) : QColor(0x2A, 0x2E, 0x34));
    p.setPen(QPen(QColor(0x10, 0x12, 0x14), 1));
    p.setBrush(g);
    p.drawRoundedRect(r, 4, 4);
    // lamp
    const QPointF lc(r.left() + 11, r.center().y());
    const bool lit = isChecked() && isEnabled();
    if (lit) {
        QRadialGradient glow(lc, 9);
        QColor gc = m_lamp;
        gc.setAlpha(120);
        glow.setColorAt(0, gc);
        glow.setColorAt(1, Qt::transparent);
        p.setPen(Qt::NoPen);
        p.setBrush(glow);
        p.drawEllipse(lc, 9, 9);
    }
    p.setPen(QPen(QColor(0x0A, 0x0A, 0x0A), 0.8));
    p.setBrush(lit ? m_lamp : m_lamp.darker(isEnabled() ? 420 : 600));
    p.drawEllipse(lc, 4, 4);
    p.setFont(smallFont(this, 8, true));
    p.setPen(isEnabled() ? QColor(0xEE, 0xEE, 0xEE) : QColor(0x80, 0x80, 0x80));
    p.drawText(r.adjusted(20, 0, -4, 0), Qt::AlignCenter, text());
    if (hasFocus()) {
        p.setPen(QPen(c.accent, 1, Qt::DotLine));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r.adjusted(1, 1, -1, -1), 3, 3);
    }
}

// ================================================================ NeedleMeter

NeedleMeter::NeedleMeter(Kind kind, const QString& caption, QWidget* parent) : QWidget(parent), m_kind(kind), m_caption(caption)
{
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    setMinimumSize(150, 86);
    m_pos = m_target = kind == Kind::Vu ? 0.0 : 1.0;
    m_clock.start();
    m_timer.setInterval(16);
    connect(&m_timer, &QTimer::timeout, this, [this]() { animate(); });
    connect(Theme::Notifier::instance(), &Theme::Notifier::changed, this, qOverload<>(&QWidget::update));
}

double NeedleMeter::posOf(double v) const
{
    if (m_kind == Kind::Vu)
        return std::clamp(std::pow(10.0, v / 20.0) / 1.4125, 0.0, 1.04);
    return std::clamp(std::pow(10.0, -std::max(0.0, v) / 20.0), 0.0, 1.0);
}

void NeedleMeter::setVu(double vuDb)
{
    m_target = vuDb < -60 ? 0.0 : posOf(vuDb);
    if (!m_timer.isActive() && (std::abs(m_target - m_pos) > 1e-4 || std::abs(m_vel) > 1e-4)) {
        m_last = m_clock.elapsed();
        m_timer.start();
    }
}

void NeedleMeter::setReduction(double db)
{
    m_target = posOf(db);
    if (!m_timer.isActive() && (std::abs(m_target - m_pos) > 1e-4 || std::abs(m_vel) > 1e-4)) {
        m_last = m_clock.elapsed();
        m_timer.start();
    }
}

void NeedleMeter::setPeak(bool lit)
{
    if (lit) {
        m_peak = true;
        m_peakTime = m_clock.elapsed();
        update();
    }
}

void NeedleMeter::rest()
{
    if (m_kind == Kind::Vu)
        setVu(-100);
    else
        setReduction(0);
}

void NeedleMeter::animate()
{
    const qint64 now = m_clock.elapsed();
    double dt = std::clamp((now - m_last) / 1000.0, 0.0, 0.1);
    m_last = now;
    if (m_kind == Kind::Vu) {
        // The level already moves like a VU needle (computed at the audio rate); only smooth the frames.
        m_pos += (m_target - m_pos) * std::min(1.0, dt * 30.0);
        m_vel = 0;
    } else {
        // Same movement as a VU meter: damping 0.8, 300 ms to 99 %.
        constexpr double wn = 13.19, zeta = 0.8;
        while (dt > 0) {
            const double h = std::min(dt, 0.002);
            m_vel += (wn * wn * (m_target - m_pos) - 2.0 * zeta * wn * m_vel) * h;
            m_pos += m_vel * h;
            dt -= h;
        }
    }
    if (m_peak && now - m_peakTime > 1500)
        m_peak = false;
    if (std::abs(m_pos - m_target) < 1e-4 && std::abs(m_vel) < 1e-4 && !m_peak) {
        m_pos = m_target;
        m_timer.stop();
    }
    update();
}

void NeedleMeter::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    // fit a 1.72 : 1 meter into the widget
    double w = width() - 2, h = w / 1.72;
    if (h > height() - 2) {
        h = height() - 2;
        w = h * 1.72;
    }
    const QRectF outer((width() - w) / 2.0, (height() - h) / 2.0, w, h);
    // bezel
    QLinearGradient bz(outer.topLeft(), outer.bottomLeft());
    bz.setColorAt(0, QColor(0x2E, 0x31, 0x36));
    bz.setColorAt(1, QColor(0x14, 0x15, 0x18));
    p.setPen(QPen(QColor(0x08, 0x08, 0x09), 1));
    p.setBrush(bz);
    p.drawRoundedRect(outer, 6, 6);
    const double inset = std::max(4.0, w * 0.03);
    const QRectF face = outer.adjusted(inset, inset, -inset, -inset);
    // backlit face
    QRadialGradient fg(face.center().x(), face.top() + face.height() * 0.7, face.width() * 0.75);
    fg.setColorAt(0, QColor(0xFB, 0xF1, 0xCF));
    fg.setColorAt(1, QColor(0xE6, 0xD2, 0x9C));
    p.setPen(Qt::NoPen);
    p.setBrush(fg);
    p.drawRoundedRect(face, 3, 3);
    p.save();
    p.setClipRect(face);

    const QPointF pivot(face.center().x(), face.bottom() + face.height() * 0.30);
    const double R = pivot.y() - (face.top() + face.height() * 0.36);
    const auto angleOf = [](double pos) { return 136.0 - 92.0 * pos; };
    const QColor ink(0x23, 0x1F, 0x1A), red(0xC4, 0x2A, 0x1C);
    const double fontPx = std::max(7.0, face.width() / 21.0);
    QFont lf = font();
    lf.setPixelSize(int(fontPx));
    p.setFont(lf);
    const QRectF arcRect(pivot.x() - R, pivot.y() - R, 2 * R, 2 * R);

    if (m_kind == Kind::Vu) {
        const double p0 = posOf(0.0);
        // scale arcs: black to 0, a wide red band above
        p.setPen(QPen(ink, 1.3));
        p.drawArc(arcRect, int(angleOf(posOf(-20)) * 16), int((angleOf(p0) - angleOf(posOf(-20))) * 16));
        QPen redPen(red, std::max(3.0, fontPx * 0.45));
        redPen.setCapStyle(Qt::FlatCap);
        p.setPen(redPen);
        const QRectF redRect = arcRect.adjusted(-redPen.widthF() / 2, -redPen.widthF() / 2, redPen.widthF() / 2, redPen.widthF() / 2);
        p.drawArc(redRect, int(angleOf(p0) * 16), int((angleOf(posOf(3)) - angleOf(p0)) * 16));
        const std::vector<std::pair<double, bool>> marks = {{-20, true}, {-10, true}, {-7, true}, {-6, false}, {-5, true}, {-4, false},
                                                            {-3, true},  {-2, true},  {-1, true}, {0, true},   {1, true},  {2, true}, {3, true}};
        for (const auto& [db, big] : marks) {
            const double a = angleOf(posOf(db));
            p.setPen(QPen(db > 0 ? red : ink, big ? 1.4 : 1.0));
            p.drawLine(polar(pivot, R, a), polar(pivot, R + (big ? fontPx * 0.8 : fontPx * 0.5), a));
            if (!big)
                continue;
            const QPointF t = polar(pivot, R + fontPx * 1.6, a);
            p.setPen(db > 0 ? red : ink);
            p.drawText(QRectF(t.x() - fontPx * 1.5, t.y() - fontPx * 0.7, fontPx * 3, fontPx * 1.4), Qt::AlignCenter,
                       QString::number(std::abs(int(db))));
        }
        // minus and plus signs at the ends
        const QPointF lm = polar(pivot, R + fontPx * 1.6, angleOf(posOf(-20)) + 6);
        const QPointF rp = polar(pivot, R + fontPx * 1.6, angleOf(posOf(3)) - 5);
        p.setPen(ink);
        p.drawText(QRectF(lm.x() - fontPx, lm.y() - fontPx, fontPx * 2, fontPx * 2), Qt::AlignCenter, QStringLiteral("−"));
        p.setPen(red);
        p.drawText(QRectF(rp.x() - fontPx, rp.y() - fontPx, fontPx * 2, fontPx * 2), Qt::AlignCenter, QStringLiteral("+"));
        // percentage scale under the arc (as on real meters)
        p.setPen(QPen(ink, 0.8));
        QFont pf = lf;
        pf.setPixelSize(int(fontPx * 0.72));
        p.setFont(pf);
        for (int pct : {0, 20, 40, 60, 80, 100}) {
            const double a = angleOf(pct / 100.0 / 1.4125);
            p.drawLine(polar(pivot, R - 2, a), polar(pivot, R - fontPx * 0.45, a));
            const QPointF t = polar(pivot, R - fontPx * 1.2, a);
            p.drawText(QRectF(t.x() - fontPx, t.y() - fontPx * 0.5, fontPx * 2, fontPx), Qt::AlignCenter, QString::number(pct));
        }
        // PEAK lamp: large enough to notice at a glance
        const double lr = fontPx * 0.95;
        const QPointF lc(face.right() - lr - fontPx * 0.5, face.top() + lr + fontPx * 0.45);
        if (m_peak) { // glow
            QRadialGradient glow(lc, lr * 2.0);
            glow.setColorAt(0.4, QColor(255, 59, 42, 170));
            glow.setColorAt(1.0, QColor(255, 59, 42, 0));
            p.setPen(Qt::NoPen);
            p.setBrush(glow);
            p.drawEllipse(lc, lr * 2.0, lr * 2.0);
        }
        p.setPen(QPen(QColor(0x30, 0x10, 0x0C), 1.0));
        p.setBrush(m_peak ? QColor(0xFF, 0x3B, 0x2A) : QColor(0x6A, 0x2A, 0x22));
        p.drawEllipse(lc, lr, lr);
        QFont kf = lf;
        kf.setPixelSize(int(std::lround(fontPx * 1.5)));
        kf.setBold(true);
        p.setFont(kf);
        p.setPen(m_peak ? red : ink);
        p.drawText(QRectF(lc.x() - lr - fontPx * 7.4, lc.y() - fontPx, fontPx * 7.0, fontPx * 2), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("PEAK"));
    } else {
        p.setPen(QPen(ink, 1.3));
        p.drawArc(arcRect, int(angleOf(posOf(20)) * 16), int((angleOf(posOf(0)) - angleOf(posOf(20))) * 16));
        for (double db : {0.0, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 8.0, 10.0, 15.0, 20.0}) {
            const bool big = db != 4 && db != 6 && db != 8 && db != 15;
            const double a = angleOf(posOf(db));
            p.setPen(QPen(ink, big ? 1.4 : 1.0));
            p.drawLine(polar(pivot, R, a), polar(pivot, R + (big ? fontPx * 0.8 : fontPx * 0.5), a));
            if (!big)
                continue;
            const QPointF t = polar(pivot, R + fontPx * 1.6, a);
            p.drawText(QRectF(t.x() - fontPx * 1.5, t.y() - fontPx * 0.7, fontPx * 3, fontPx * 1.4), Qt::AlignCenter, QString::number(int(db)));
        }
    }
    // caption
    QFont cf = lf;
    cf.setPixelSize(int(fontPx * (m_kind == Kind::Vu ? 1.5 : 1.0)));
    cf.setBold(true);
    p.setFont(cf);
    p.setPen(ink);
    p.drawText(QRectF(face.left(), face.top() + face.height() * 0.50, face.width(), fontPx * 2), Qt::AlignCenter,
               m_kind == Kind::Vu ? QStringLiteral("VU") : QStringLiteral("GAIN REDUCTION  dB"));
    if (!m_caption.isEmpty()) {
        QFont sf = lf;
        sf.setBold(true);
        p.setFont(sf);
        p.drawText(face.adjusted(fontPx * 0.6, 0, 0, -fontPx * 0.4), Qt::AlignLeft | Qt::AlignBottom, m_caption);
    }
    // needle
    QPen needle(QColor(0x15, 0x15, 0x15), std::max(1.2, w / 160.0));
    needle.setCapStyle(Qt::RoundCap);
    p.setPen(needle);
    const double a = angleOf(std::clamp(m_pos, -0.02, 1.06));
    p.drawLine(polar(pivot, R * 0.42, a), polar(pivot, R + fontPx * 0.9, a));
    // pivot cover
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x1E, 0x1E, 0x1C));
    p.drawEllipse(QRectF(pivot.x() - R * 0.42, pivot.y() - R * 0.42, R * 0.84, R * 0.84));
    // glass
    QLinearGradient gl(face.topLeft(), face.bottomLeft());
    gl.setColorAt(0, QColor(255, 255, 255, 46));
    gl.setColorAt(0.45, QColor(255, 255, 255, 8));
    gl.setColorAt(1, QColor(0, 0, 0, 20));
    p.setBrush(gl);
    p.drawRect(face);
    p.restore();
}

// ================================================================ LedLadder

LedLadder::LedLadder(const QString& caption, const std::vector<double>& steps, Qt::Orientation o, QWidget* parent)
    : QWidget(parent), m_caption(caption), m_steps(steps), m_orient(o), m_low(0xF5, 0xC5, 0x18), m_high(0xFF, 0x3B, 0x2A)
{
    m_clock.start();
}

QSize LedLadder::sizeHint() const
{
    const int n = int(m_steps.size());
    return m_orient == Qt::Vertical ? QSize(46, n * 9 + 18) : QSize(n * 18 + 8, 34);
}

void LedLadder::setValue(double db)
{
    const qint64 now = m_clock.elapsed();
    const double dt = std::clamp((now - m_last) / 1000.0, 0.0, 0.5);
    m_last = now;
    const double v = std::max(db, m_value - 30.0 * dt);
    if (std::abs(v - m_value) > 0.01) {
        m_value = v;
        update();
    }
}

void LedLadder::paintEvent(QPaintEvent*)
{
    const Theme::Colors& c = Theme::colors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const int n = int(m_steps.size());
    QFont f = smallFont(this, 6.5);
    p.setFont(f);
    for (int i = 0; i < n; ++i) {
        QRectF led, lab;
        if (m_orient == Qt::Vertical) {
            const double y = height() - 16 - (i + 1) * 9.0;
            led = QRectF(2, y + 1, 14, 6);
            lab = QRectF(19, y - 2, width() - 19, 12);
        } else {
            const double x = 4 + i * 18.0;
            led = QRectF(x + 2, 2, 13, 7);
            lab = QRectF(x - 2, 11, 21, 10);
        }
        const bool lit = m_value >= m_steps[size_t(i)] - 1e-6 && isEnabled();
        const QColor col = i >= m_firstHigh ? m_high : m_low;
        p.setPen(QPen(QColor(0, 0, 0, 120), 0.6));
        p.setBrush(lit ? col : QColor(col.red() / 5, col.green() / 5, col.blue() / 5));
        p.drawRoundedRect(led, 1.5, 1.5);
        p.setPen(c.faint);
        const double s = m_steps[size_t(i)];
        p.drawText(lab, (m_orient == Qt::Vertical ? Qt::AlignLeft : Qt::AlignHCenter) | Qt::AlignVCenter,
                   QString::number(s, 'g', 3));
    }
    p.setFont(smallFont(this, 6.5, true));
    p.setPen(c.muted);
    if (m_orient == Qt::Vertical)
        p.drawText(QRectF(0, height() - 13, width(), 13), Qt::AlignLeft | Qt::AlignVCenter, m_caption);
    else
        p.drawText(QRectF(0, height() - 12, width(), 12), Qt::AlignCenter, m_caption);
}

// ================================================================ Lamp

Lamp::Lamp(const QString& caption, const QColor& color, QWidget* parent) : QWidget(parent), m_caption(caption), m_color(color) {}

void Lamp::paintEvent(QPaintEvent*)
{
    const Theme::Colors& c = Theme::colors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPointF lc(width() / 2.0, 9);
    if (m_on) {
        QRadialGradient glow(lc, 12);
        QColor gc = m_color;
        gc.setAlpha(110);
        glow.setColorAt(0, gc);
        glow.setColorAt(1, Qt::transparent);
        p.setPen(Qt::NoPen);
        p.setBrush(glow);
        p.drawEllipse(lc, 12, 12);
    }
    p.setPen(QPen(QColor(0, 0, 0, 150), 0.8));
    p.setBrush(m_on ? m_color : QColor(m_color.red() / 5, m_color.green() / 5, m_color.blue() / 5));
    p.drawEllipse(lc, 5.5, 5.5);
    p.setFont(smallFont(this, 6.5, true));
    p.setPen(m_on ? c.text : c.faint);
    p.drawText(QRectF(0, 18, width(), 14), Qt::AlignCenter, m_caption);
}

// ================================================================ Faceplate

Faceplate::Faceplate(const QString& title, QWidget* parent) : QWidget(parent)
{
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(22, 8, 22, 10);
    lay->setSpacing(4);
    m_header = new QHBoxLayout;
    m_header->setSpacing(8);
    auto* t = Theme::makeLabel(title.toUpper(), "plateTitle", this);
    m_header->addWidget(t);
    m_header->addStretch();
    lay->addLayout(m_header);
    m_body = new QHBoxLayout;
    m_body->setSpacing(6);
    lay->addLayout(m_body, 1);
    connect(Theme::Notifier::instance(), &Theme::Notifier::changed, this, qOverload<>(&QWidget::update));
}

void Faceplate::paintEvent(QPaintEvent*)
{
    const bool dark = Theme::isDark();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QLinearGradient g(r.topLeft(), r.bottomLeft());
    g.setColorAt(0, dark ? QColor(0x30, 0x34, 0x3B) : QColor(0xEE, 0xF0, 0xF3));
    g.setColorAt(1, dark ? QColor(0x25, 0x28, 0x2E) : QColor(0xDD, 0xE0, 0xE5));
    p.setPen(QPen(dark ? QColor(0x14, 0x16, 0x19) : QColor(0xB4, 0xB9, 0xC1), 1));
    p.setBrush(g);
    p.drawRoundedRect(r, 5, 5);
    // rack screws
    const double s = 4.2;
    for (const QPointF& pt : {QPointF(10, 10), QPointF(width() - 10, 10), QPointF(10, height() - 10), QPointF(width() - 10, height() - 10)}) {
        QRadialGradient sg(pt.x() - 1.2, pt.y() - 1.2, s * 1.6);
        sg.setColorAt(0, dark ? QColor(0x9A, 0x9F, 0xA6) : QColor(0xFA, 0xFA, 0xFA));
        sg.setColorAt(1, dark ? QColor(0x4A, 0x4E, 0x55) : QColor(0x9C, 0xA2, 0xAA));
        p.setPen(QPen(QColor(0, 0, 0, 110), 0.7));
        p.setBrush(sg);
        p.drawEllipse(pt, s, s);
        p.setPen(QPen(QColor(0, 0, 0, 140), 1.0));
        p.drawLine(QPointF(pt.x() - s * 0.6, pt.y() + s * 0.3), QPointF(pt.x() + s * 0.6, pt.y() - s * 0.3));
    }
}

namespace {
class Divider : public QWidget {
public:
    explicit Divider(QWidget* parent) : QWidget(parent) { setFixedWidth(9); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setPen(QPen(Theme::colors().border, 1));
        p.drawLine(4, 6, 4, height() - 6);
    }
};
} // namespace

QWidget* plateDivider(QWidget* parent) { return new Divider(parent); }

// ================================================================ Help

QString helpTitle(const QString& topic)
{
    const char* ctx = "tc::Help";
    static const std::map<QString, const char*> titles = {
        {QStringLiteral("meters"), QT_TRANSLATE_NOOP("tc::Help", "Level meters")},
        {QStringLiteral("editing"), QT_TRANSLATE_NOOP("tc::Help", "Editing the waveform")},
        {QStringLiteral("timeshift"), QT_TRANSLATE_NOOP("tc::Help", "Time shift")},
        {QStringLiteral("declick"), QT_TRANSLATE_NOOP("tc::Help", "Reducing momentary peaks")},
        {QStringLiteral("join"), QT_TRANSLATE_NOOP("tc::Help", "Joins at cuts")},
        {QStringLiteral("markers"), QT_TRANSLATE_NOOP("tc::Help", "Markers")},
        {QStringLiteral("restore"), QT_TRANSLATE_NOOP("tc::Help", "Old recordings to high resolution")},
        {QStringLiteral("blocks"), QT_TRANSLATE_NOOP("tc::Help", "Blocks and groups")},
        {QStringLiteral("media"), QT_TRANSLATE_NOOP("tc::Help", "Media explorer")},
        {QStringLiteral("presets"), QT_TRANSLATE_NOOP("tc::Help", "Effect presets")},
        {QStringLiteral("channels"), QT_TRANSLATE_NOOP("tc::Help", "Channels and polarity")},
        {QStringLiteral("noise"), QT_TRANSLATE_NOOP("tc::Help", "Noise reduction")},
        {QStringLiteral("gate"), QT_TRANSLATE_NOOP("tc::Help", "Gate")},
        {QStringLiteral("eq"), QT_TRANSLATE_NOOP("tc::Help", "EQ")},
        {QStringLiteral("deesser"), QT_TRANSLATE_NOOP("tc::Help", "De-esser")},
        {QStringLiteral("comp"), QT_TRANSLATE_NOOP("tc::Help", "Compressor")},
        {QStringLiteral("limiter"), QT_TRANSLATE_NOOP("tc::Help", "Output and limiter")},
        {QStringLiteral("tools"), QT_TRANSLATE_NOOP("tc::Help", "Tools")},
        {QStringLiteral("decks"), QT_TRANSLATE_NOOP("tc::Help", "Sequences and decks")},
        {QStringLiteral("automation"), QT_TRANSLATE_NOOP("tc::Help", "Automation")},
        {QStringLiteral("export"), QT_TRANSLATE_NOOP("tc::Help", "Export")},
        {QStringLiteral("start"), QT_TRANSLATE_NOOP("tc::Help", "Getting started")},
    };
    const auto it = titles.find(topic);
    return it == titles.end() ? topic : QCoreApplication::translate(ctx, it->second);
}

void showHelp(QWidget* parent, const QString& topic)
{
    static std::map<QString, QPointer<QDialog>> open;
    if (auto it = open.find(topic); it != open.end() && it->second) {
        it->second->raise();
        it->second->activateWindow();
        return;
    }
    QString lang = qApp->property("tc_lang").toString();
    if (lang.isEmpty())
        lang = QStringLiteral("en");
    QFile f(QStringLiteral(":/help/%1/%2.html").arg(lang, topic));
    if (!f.exists())
        f.setFileName(QStringLiteral(":/help/en/%1.html").arg(topic));
    QString html;
    if (f.open(QIODevice::ReadOnly))
        html = QString::fromUtf8(f.readAll());
    auto* d = new QDialog(parent ? parent->window() : nullptr);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setWindowTitle(helpTitle(topic));
    auto* lay = new QVBoxLayout(d);
    auto* text = new QTextBrowser(d);
    text->setOpenExternalLinks(true);
    const Theme::Colors& c = Theme::colors();
    text->document()->setDefaultStyleSheet(QStringLiteral(
        "h2 { font-size: 17pt; margin-bottom: 6px; } h3 { font-size: 13.5pt; margin-top: 14px; margin-bottom: 4px; color: %1; }"
        "p, li { line-height: 140%; } td { padding: 3px 10px 3px 0; } .key { font-family: Consolas; font-weight: bold; }"
        ".tip { color: %2; }")
        .arg(c.accent.name(), c.muted.name()));
    text->setHtml(html);
    lay->addWidget(text);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Close, d);
    box->button(QDialogButtonBox::Close)->setText(QCoreApplication::translate("tc::Help", "Close"));
    QObject::connect(box, &QDialogButtonBox::rejected, d, &QDialog::close);
    lay->addWidget(box);
    d->resize(640, 600);
    d->show();
    open[topic] = d;
}

HelpButton::HelpButton(const QString& topic, QWidget* parent) : QToolButton(parent)
{
    setText(QStringLiteral("?"));
    setProperty("kind", QStringLiteral("help"));
    setCursor(Qt::WhatsThisCursor);
    setToolTip(QCoreApplication::translate("tc::Help", "How to use: %1").arg(helpTitle(topic)));
    setFocusPolicy(Qt::NoFocus);
    connect(this, &QToolButton::clicked, this, [this, topic]() { showHelp(this, topic); });
}

} // namespace tc
