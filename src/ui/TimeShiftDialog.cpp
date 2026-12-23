// SPDX-License-Identifier: GPL-3.0-only
#include "TimeShiftDialog.h"

#include "../app/DialogFit.h"
#include "../app/AppSettings.h"
#include "../app/Icons.h"
#include "../app/Theme.h"
#include "../core/AudioFormat.h"
#include "Hardware.h"
#include "TimeBox.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace tc {

namespace {

// Seconds shown and typed as 1:02:03.456 (also 2:03.4 or just 123.4)
// The slider has the original speed in the middle and half / double speed at its ends.
double speedOfSlider(int v) { return 100.0 * std::pow(2.0, v / 200.0); }
int sliderOfSpeed(double s) { return int(std::lround(200.0 * std::log2(s / 100.0))); }

} // namespace

TimeShiftDialog::TimeShiftDialog(const TimeShiftRange& range, QWidget* parent)
    : QDialog(parent), m_r(range), m_out(range.length), m_player(new Player(this))
{
    setFont(dialogFont()); // some widths are measured here
    setWindowTitle(tr("Time shift"));
    m_mode = shiftModeFor(extract(m_r.original, m_r.from, m_r.to), m_r.sources, m_r.repairs, m_r.rate);
    m_position = m_r.from;
    const double seconds = double(m_r.to - m_r.from) / m_r.rate;

    auto* lay = new QVBoxLayout(this);
    lay->setSpacing(10);
    auto* head = new QHBoxLayout;
    auto* what = Theme::makeLabel(tr("Makes the sound slower or faster. The pitch stays exactly as it is. The audio file itself is not changed."), "muted", this);
    what->setWordWrap(true);
    head->addWidget(what, 1);
    head->addWidget(new HelpButton(QStringLiteral("timeshift"), this), 0, Qt::AlignTop);
    lay->addLayout(head);

    auto* form = new QFormLayout;
    m_speedSlider = new QSlider(Qt::Horizontal, this);
    m_speedSlider->setRange(-200, 200);
    m_speedSlider->setPageStep(10);
    m_speedSlider->setTickInterval(200);
    m_speedSlider->setTickPosition(QSlider::TicksBelow);
    m_speedSlider->setToolTip(tr("Left: slower, right: faster, middle: the original speed"));
    m_speedBox = new QDoubleSpinBox(this);
    m_speedBox->setRange(kMinSpeed, kMaxShiftSpeed);
    m_speedBox->setDecimals(2);
    m_speedBox->setSingleStep(1.0);
    m_speedBox->setSuffix(QStringLiteral(" %"));
    m_speedBox->setKeyboardTracking(false);
    auto* normal = new QPushButton(tr("Original speed"), this);
    normal->setAutoDefault(false);
    auto* row = new QHBoxLayout;
    row->addWidget(m_speedSlider, 1);
    row->addWidget(m_speedBox);
    row->addWidget(normal);
    form->addRow(tr("Speed"), row);
    m_kind = new QComboBox(this);
    m_kind->addItems({tr("Voice (talk, reading, interviews)"), tr("Music, singing and other sounds")});
    m_kind->setCurrentIndex(QSettings().value(QStringLiteral("timeshift/voice"), true).toBool() ? 0 : 1);
    int widest = 0;
    for (int i = 0; i < m_kind->count(); ++i)
        widest = std::max(widest, m_kind->fontMetrics().horizontalAdvance(m_kind->itemText(i)));
    m_kind->setMinimumWidth(widest + 64); // the arrow and the margins
    m_kind->setToolTip(tr("Voice keeps the recording itself and only joins it anew. Music handles several notes at once."));
    m_lengthBox = new TimeBox(this);
    m_lengthBox->setDecimals(3);
    m_lengthBox->setRange(seconds * 100.0 / kMaxShiftSpeed, seconds * 100.0 / kMinSpeed);
    m_lengthBox->setSingleStep(0.1);
    m_lengthBox->setKeyboardTracking(false);
    m_lengthBox->setMinimumWidth(205);
    m_lengthBox->setToolTip(tr("Type the length you need (minutes:seconds); the speed follows."));
    auto* row2 = new QHBoxLayout;
    row2->addWidget(m_lengthBox);
    m_info = Theme::makeLabel(QString(), "muted", this);
    row2->addWidget(m_info, 1);
    form->addRow(tr("Finished length"), row2);
    auto* row3 = new QHBoxLayout;
    row3->addWidget(m_kind);
    row3->addStretch(1);
    form->addRow(tr("Kind of sound"), row3);
    lay->addLayout(form);

    auto* listen = new QHBoxLayout;
    m_play = new QPushButton(Icons::make(QStringLiteral("play")), tr("Listen"), this);
    m_play->setAutoDefault(false);
    m_play->setToolTip(tr("Space"));
    m_compare = new QPushButton(tr("Hear the original speed"), this);
    m_compare->setCheckable(true);
    m_compare->setAutoDefault(false);
    m_compare->setToolTip(tr("While it is on you hear the original, to compare."));
    m_place = new QSlider(Qt::Horizontal, this);
    m_place->setRange(0, 10000);
    m_place->setPageStep(500);
    m_place->setToolTip(tr("Where to listen"));
    m_time = new QLabel(this);
    m_time->setMinimumWidth(m_time->fontMetrics().horizontalAdvance(QStringLiteral("0:00:00.000 ")));
    listen->addWidget(m_play);
    listen->addWidget(m_place, 1);
    listen->addWidget(m_time);
    listen->addWidget(m_compare);
    lay->addLayout(listen);
    m_state = Theme::makeLabel(QString(), "note", this);
    lay->addWidget(m_state);

    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    box->button(QDialogButtonBox::Ok)->setText(tr("Change the speed"));
    box->button(QDialogButtonBox::Ok)->setProperty("kind", QStringLiteral("primary"));
    box->button(QDialogButtonBox::Cancel)->setText(tr("Cancel"));
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    lay->addWidget(box);
    setMinimumWidth(720);

    connect(m_speedSlider, &QSlider::valueChanged, this, [this](int v) { setSpeed(speedOfSlider(v)); });
    connect(m_speedBox, &QDoubleSpinBox::valueChanged, this, [this](double v) { setSpeed(v); });
    connect(m_lengthBox, &QDoubleSpinBox::valueChanged, this, [this](double v) { setOutLength(int64_t(std::llround(v * m_r.rate))); });
    connect(normal, &QPushButton::clicked, this, [this]() { setSpeed(100.0); });
    connect(m_play, &QPushButton::clicked, this, [this]() { m_playing ? stop() : play(m_position); });
    connect(new QShortcut(QKeySequence(Qt::Key_Space), this), &QShortcut::activated, m_play, &QPushButton::click);
    connect(m_compare, &QPushButton::toggled, this, [this]() {
        if (m_playing)
            play(position());
        else
            tick();
    });
    connect(m_kind, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_playing)
            play(position());
    });
    connect(m_place, &QSlider::valueChanged, this, [this](int v) {
        m_position = m_r.from + (m_r.to - m_r.from) * v / 10000;
        m_time->setText(timeText(m_position - m_r.from, m_r.rate));
        if (m_playing)
            m_again.start(150);
    });
    connect(m_player, &Player::finished, this, [this](const QString& message) {
        if (message.isEmpty() && m_previewEnd < m_r.to) { // the next piece
            play(m_previewEnd);
            return;
        }
        stop();
        m_position = m_r.from;
        showPosition(m_position);
        if (!message.isEmpty())
            m_state->setText(message);
    });
    m_again.setSingleShot(true);
    connect(&m_again, &QTimer::timeout, this, [this]() { if (m_playing) play(m_position); });
    m_timer.setInterval(30);
    connect(&m_timer, &QTimer::timeout, this, &TimeShiftDialog::tick);
    showPosition(m_position);
    changed();
}

TimeShiftDialog::~TimeShiftDialog()
{
    m_player->stop();
}

double TimeShiftDialog::speed() const { return 100.0 * double(m_r.to - m_r.from) / double(m_out); }

bool TimeShiftDialog::voice() const { return m_kind->currentIndex() == 0; }
void TimeShiftDialog::setVoice(bool on) { m_kind->setCurrentIndex(on ? 0 : 1); }

void TimeShiftDialog::setSpeed(double percent)
{
    percent = std::clamp(percent, kMinSpeed, kMaxShiftSpeed);
    setOutLength(int64_t(std::llround(double(m_r.to - m_r.from) * 100.0 / percent)));
}

void TimeShiftDialog::setOutLength(int64_t frames)
{
    const double in = double(m_r.to - m_r.from);
    frames = std::clamp<int64_t>(frames, int64_t(std::ceil(in * 100.0 / kMaxShiftSpeed)), int64_t(std::floor(in * 100.0 / kMinSpeed)));
    // What is shown to a millisecond can still be exactly the original
    if (std::llabs(frames - (m_r.to - m_r.from)) * 2000 <= m_r.rate)
        frames = m_r.to - m_r.from;
    if (frames == m_out)
        return;
    if (m_playing)
        m_position = position();
    m_out = frames;
    changed();
}

void TimeShiftDialog::changed()
{
    {
        const QSignalBlocker b1(m_speedSlider), b2(m_speedBox), b3(m_lengthBox);
        m_speedSlider->setValue(sliderOfSpeed(speed()));
        m_speedBox->setValue(speed());
        m_lengthBox->setValue(double(m_out) / m_r.rate);
    }
    QString info = tr("original: %1").arg(timeText(m_r.to - m_r.from, m_r.rate));
    if (!m_r.whole)
        info += QStringLiteral("　") + tr("whole program: %1").arg(timeText(m_r.rest + m_out, m_r.rate));
    m_info->setText(info);
    if (m_playing) // hear the new speed from the same place, once the control rests
        m_again.start(200);
    tick();
}

void TimeShiftDialog::setCompare(bool original) { m_compare->setChecked(original); }

int64_t TimeShiftDialog::position() const
{
    if (!m_playing || m_waiting || !m_player->isPlaying())
        return m_position;
    const int64_t p = m_player->position();
    if (!m_preview)
        return std::clamp(p, m_r.from, m_r.to);
    const TimeShift& s = m_preview->shift;
    return std::clamp(m_start + int64_t(double(p - s.outFrom) / s.factor()), m_start, m_previewEnd);
}

void TimeShiftDialog::showPosition(int64_t t)
{
    const QSignalBlocker b(m_place);
    if (!m_place->isSliderDown())
        m_place->setValue(int((t - m_r.from) * 10000 / std::max<int64_t>(1, m_r.to - m_r.from)));
    m_time->setText(timeText(t - m_r.from, m_r.rate));
}

bool TimeShiftDialog::startPlayer(const RenderPlanPtr& plan, int64_t from, int64_t stopAt)
{
    m_player->setDevice(AppSettings::outputDevice());
    m_player->setPlan(plan);
    m_player->setParams(m_r.params);
    QString err;
    if (m_player->play(m_r.rate, from, -1, -1, stopAt, &err))
        return true;
    stop();
    m_state->setText(err);
    return false;
}

void TimeShiftDialog::play(int64_t at)
{
    m_again.stop();
    m_player->stop();
    m_preview.reset();
    if (at < m_r.from || at >= m_r.to - m_r.rate / 20)
        at = m_r.from;
    m_position = m_start = at;
    m_playing = true;
    m_waiting = false;
    m_play->setIcon(Icons::make(QStringLiteral("stop")));
    m_play->setText(tr("Stop"));
    m_timer.start();
    if (m_compare->isChecked() || m_out == m_r.to - m_r.from) {
        m_previewEnd = m_r.to;
        startPlayer(std::make_shared<RenderPlan>(m_r.original, m_r.sources, m_r.shape, m_r.repairs), at, m_r.to);
        tick();
        return;
    }
    // Made as it plays, in the same way as the real thing: up to three minutes at a time
    m_previewEnd = std::min(m_r.to, at + 180LL * m_r.rate);
    if (m_r.to - m_previewEnd < 5LL * m_r.rate)
        m_previewEnd = m_r.to;
    m_preview = std::make_unique<Preview>();
    Preview* p = m_preview.get();
    const int64_t outLength = std::max<int64_t>(1, int64_t(std::llround(double(m_previewEnd - at) * double(m_out) / double(m_r.to - m_r.from))));
    p->shift = describeShift(m_r.original, at, m_previewEnd, outLength, m_r.rate / 2, m_r.rate / 2, voice());
    p->shift.mode = m_mode;
    p->shift.shape = m_r.shape;
    p->shift.repairs = m_r.repairs;
    p->source = std::make_shared<Source>();
    float* out = p->source->allocate(p->shift.frames, m_mode == ShiftMode::Mono ? 1 : 2, m_r.rate);
    p->thread = std::thread([p, out, sources = m_r.sources, rate = m_r.rate]() {
        p->ok = renderShift(p->shift, sources, rate, out, &p->ready, &p->cancel);
        p->over = true;
    });
    m_waiting = true;
    tick();
}

void TimeShiftDialog::stop()
{
    m_position = position();
    m_playing = m_waiting = false;
    m_again.stop();
    m_timer.stop();
    m_player->stop();
    m_preview.reset();
    m_play->setIcon(Icons::make(QStringLiteral("play")));
    m_play->setText(tr("Listen"));
    showPosition(m_position);
    tick();
}

void TimeShiftDialog::tick()
{
    if (m_playing && m_waiting && m_preview) {
        // Enough of it is there to stay ahead of what is heard
        const TimeShift& s = m_preview->shift;
        if (m_preview->over && !m_preview->ok) {
            stop();
            m_state->setText(tr("The speed could not be changed."));
            return;
        }
        if (m_preview->over || m_preview->ready >= std::min(s.frames, s.outFrom + m_r.rate)) {
            m_waiting = false;
            Clip c;
            c.source = 1;
            c.length = s.frames;
            const SourceMap one{{1, m_preview->source}};
            if (!startPlayer(std::make_shared<RenderPlan>(ClipList{c}, one, FadeShape::EqualPower), s.outFrom, s.outTo))
                return;
        }
    }
    if (m_playing && !m_again.isActive())
        showPosition(position());
    if (!m_playing)
        m_state->setText(tr("You can listen before you decide. Speed and place can be changed while it plays."));
    else if (m_waiting)
        m_state->setText(tr("Getting it ready…"));
    else if (!m_preview)
        m_state->setText(tr("You hear the original speed."));
    else
        m_state->setText(tr("You hear it at %1 %.").arg(speed(), 0, 'f', 1));
}

void TimeShiftDialog::done(int result)
{
    stop();
    if (result == Accepted)
        QSettings().setValue(QStringLiteral("timeshift/voice"), voice());
    QDialog::done(result);
}

} // namespace tc
