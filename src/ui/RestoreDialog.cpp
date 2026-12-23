// SPDX-License-Identifier: GPL-3.0-only
#include "RestoreDialog.h"

#include "../app/AppSettings.h"
#include "../app/DialogFit.h"
#include "../app/Icons.h"
#include "../app/Theme.h"
#include "Hardware.h"
#include "Presets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace tc {

RestoreDialog::RestoreDialog(const RestoreRange& range, QWidget* parent)
    : QDialog(parent), m_r(range), m_from(range.analysis.from), m_to(range.analysis.to), m_rate(range.analysis.rate), m_player(new Player(this))
{
    setFont(dialogFont());
    setWindowTitle(tr("Old recording to high resolution"));
    m_position = m_from;
    const RestoreAnalysis& a = m_r.analysis;
    QSettings s;

    auto* lay = new QVBoxLayout(this);
    lay->setSpacing(10);
    auto* head = new QHBoxLayout;
    auto* what = Theme::makeLabel(tr("Cleans the recording, makes it clearer and adds overtones above it, then writes it as a new file. Sound that was never recorded "
                                     "cannot come back: the overtones are made from what is there. The original file is not changed."), "muted", this);
    what->setWordWrap(true);
    head->addWidget(what, 1);
    head->addWidget(new HelpButton(QStringLiteral("restore"), this), 0, Qt::AlignTop);
    lay->addLayout(head);

    QStringList found;
    const bool full = a.bandwidth > 0.42 * a.rate;
    found << (a.bandwidth <= 0 ? tr("no sound") : full ? tr("treble: complete") : tr("treble: up to %1 kHz").arg(a.bandwidth / 1000.0, 0, 'f', 1));
    found << tr("noise: %1 dBFS").arg(a.noiseDb, 0, 'f', 0);
    found << (a.hum.empty() ? tr("hum: none") : tr("hum: %1 Hz").arg(a.hum[0] < 90 ? a.hum[0] : a.hum[0] / 2.0, 0, 'f', 0));
    found << tr("clicks: %1").arg(a.clicks);
    auto* result = new QLabel(tr("Found: %1").arg(found.join(QStringLiteral("　·　"))), this);
    result->setWordWrap(true);
    lay->addWidget(result);

    auto* how = new QGroupBox(tr("How strongly"), this);
    auto* grid = new QGridLayout(how);
    grid->setHorizontalSpacing(14);
    auto* radios = new QHBoxLayout;
    const QString names[4] = {tr("Gentle"), tr("Normal"), tr("Strong"), tr("My own settings")};
    for (int i = 0; i < 4; ++i) {
        m_strength[i] = new QRadioButton(names[i], how);
        radios->addWidget(m_strength[i]);
        radios->addSpacing(12);
        connect(m_strength[i], &QRadioButton::toggled, this, [this, i](bool on) { if (on) setStrength(i); });
    }
    radios->addStretch();
    grid->addLayout(radios, 0, 0, 1, 3);
    const auto slider = [&](int row, const QString& name, const QString& tip, int value) {
        auto* sl = new QSlider(Qt::Horizontal, how);
        sl->setRange(0, 100);
        sl->setPageStep(10);
        sl->setValue(value);
        sl->setToolTip(tip);
        auto* number = new QLabel(how);
        number->setMinimumWidth(number->fontMetrics().horizontalAdvance(QStringLiteral("100 % ")));
        number->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        const auto show = [number](int v) { number->setText(v ? QStringLiteral("%1 %").arg(v) : tr("Off")); };
        show(value);
        grid->addWidget(new QLabel(name, how), row, 0);
        grid->addWidget(sl, row, 1);
        grid->addWidget(number, row, 2);
        connect(sl, &QSlider::valueChanged, this, [this, show](int v) {
            show(v);
            if (!m_setting) {
                m_setting = true;
                m_strength[3]->setChecked(true);
                m_setting = false;
            }
            changed();
        });
        return sl;
    };
    m_noise = slider(1, tr("Noise reduction"), tr("Hiss and other steady noise. Too much makes the sound dull or watery."), s.value(QStringLiteral("restore/noise"), 50).toInt());
    m_clarity = slider(2, tr("Clarity"), tr("Evens out a dull or thin balance."), s.value(QStringLiteral("restore/clarity"), 50).toInt());
    m_treble = slider(3, tr("Treble overtones"), tr("Adds overtones above the end of the recording, made from its own highest octave."), s.value(QStringLiteral("restore/treble"), 50).toInt());
    m_treble->setEnabled(a.bandwidth >= 2500);
    auto* checks = new QHBoxLayout;
    m_clicks = new QCheckBox(tr("Remove clicks"), how);
    m_hum = new QCheckBox(tr("Remove hum"), how);
    m_clicks->setChecked(s.value(QStringLiteral("restore/clicks"), true).toBool());
    m_hum->setChecked(s.value(QStringLiteral("restore/hum"), true).toBool());
    checks->addWidget(m_clicks);
    checks->addSpacing(12);
    checks->addWidget(m_hum);
    checks->addStretch();
    grid->addLayout(checks, 4, 0, 1, 3);
    if (m_r.project) {
        m_presets = new PresetBar(restorePresets(), m_r.project, how);
        m_presets->setNote(tr("Noise reduction, clarity, treble overtones, and the removal of clicks and hum are kept."));
        m_presets->setListTip(tr("Choose a preset to use its settings"));
        m_presets->current = [this]() { return restoreOptionsToJson(options()); };
        m_presets->use = [this](const QString&, const QJsonObject& o) { setOptions(restoreOptionsFromJson(o)); };
        connect(m_presets, &PresetBar::message, this, [this](const QString& t) { m_state->setText(t); });
        grid->addWidget(m_presets, 5, 0, 1, 3);
    }
    lay->addWidget(how);
    connect(m_clicks, &QCheckBox::toggled, this, &RestoreDialog::changed);
    connect(m_hum, &QCheckBox::toggled, this, &RestoreDialog::changed);

    auto* listen = new QHBoxLayout;
    m_play = new QPushButton(Icons::make(QStringLiteral("play")), tr("Listen"), this);
    m_play->setAutoDefault(false);
    m_play->setToolTip(tr("Space"));
    m_compare = new QPushButton(tr("Hear it as it was"), this);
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

    auto* file = new QGroupBox(tr("New file (WAV)"), this);
    auto* fg = new QGridLayout(file);
    m_path = new QLineEdit(QDir::toNativeSeparators(m_r.path), file);
    m_path->setCursorPosition(0);
    auto* browse = new QPushButton(tr("Browse"), file);
    browse->setAutoDefault(false);
    fg->addWidget(new QLabel(tr("File"), file), 0, 0);
    fg->addWidget(m_path, 0, 1, 1, 3);
    fg->addWidget(browse, 0, 4);
    m_rateBox = new QComboBox(file);
    for (int r : {48000, 96000, 192000})
        m_rateBox->addItem(rateName(r), r);
    m_rateBox->setCurrentIndex(std::max(0, m_rateBox->findData(s.value(QStringLiteral("restore/rate"), 96000).toInt())));
    m_bits = new QComboBox(file);
    m_bits->addItem(sampleFormatName(SampleFormat::Int24), int(SampleFormat::Int24));
    m_bits->addItem(sampleFormatName(SampleFormat::Float32), int(SampleFormat::Float32));
    m_bits->setCurrentIndex(std::max(0, m_bits->findData(s.value(QStringLiteral("restore/bits"), int(SampleFormat::Int24)).toInt())));
    fg->addWidget(new QLabel(tr("Sample rate"), file), 1, 0);
    fg->addWidget(m_rateBox, 1, 1);
    fg->addWidget(new QLabel(tr("Bit depth"), file), 1, 2);
    fg->addWidget(m_bits, 1, 3);
    fg->setColumnStretch(1, 1);
    fg->setColumnStretch(3, 1);
    m_replace = new QCheckBox(tr("Put the new sound into the program, in place of the old one"), file);
    m_replace->setChecked(s.value(QStringLiteral("restore/replace"), true).toBool());
    fg->addWidget(m_replace, 2, 0, 1, 5);
    lay->addWidget(file);
    connect(browse, &QPushButton::clicked, this, [this]() {
        const QString p = QFileDialog::getSaveFileName(this, tr("New file"), path(), tr("WAV files (*.wav)"), nullptr, QFileDialog::DontConfirmOverwrite);
        if (!p.isEmpty())
            m_path->setText(QDir::toNativeSeparators(p));
    });

    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    box->button(QDialogButtonBox::Ok)->setText(tr("Convert"));
    box->button(QDialogButtonBox::Ok)->setProperty("kind", QStringLiteral("primary"));
    box->button(QDialogButtonBox::Cancel)->setText(tr("Cancel"));
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    lay->addWidget(box);
    setMinimumWidth(780);

    connect(m_play, &QPushButton::clicked, this, [this]() { m_playing ? stop() : play(m_position); });
    connect(new QShortcut(QKeySequence(Qt::Key_Space), this), &QShortcut::activated, m_play, &QPushButton::click);
    connect(m_compare, &QPushButton::toggled, this, [this]() { m_playing ? play(position()) : tick(); });
    connect(m_place, &QSlider::valueChanged, this, [this](int v) {
        m_position = m_from + (m_to - m_from) * v / 10000;
        m_time->setText(timeText(m_position - m_from, m_rate));
        if (m_playing)
            m_again.start(150);
    });
    connect(m_player, &Player::finished, this, [this](const QString& message) {
        if (message.isEmpty() && m_end < m_to) { // the next piece
            play(m_end);
            return;
        }
        stop();
        m_position = m_from;
        showPosition(m_position);
        if (!message.isEmpty())
            m_state->setText(message);
    });
    m_again.setSingleShot(true);
    connect(&m_again, &QTimer::timeout, this, [this]() { if (m_playing) play(m_position); });
    m_timer.setInterval(30);
    connect(&m_timer, &QTimer::timeout, this, &RestoreDialog::tick);
    m_strength[std::clamp(s.value(QStringLiteral("restore/strength"), 1).toInt(), 0, 3)]->setChecked(true);
    showPosition(m_position);
    tick();
}

RestoreDialog::~RestoreDialog()
{
    m_player->stop();
}

void RestoreDialog::setStrength(int strength)
{
    if (m_setting)
        return;
    m_strength[strength]->setChecked(true);
    if (strength > 2)
        return;
    const RestoreOptions o = restorePreset(strength);
    m_setting = true;
    m_noise->setValue(o.noise);
    m_clarity->setValue(o.clarity);
    m_treble->setValue(o.treble);
    m_setting = false;
}

void RestoreDialog::setOptions(const RestoreOptions& o)
{
    m_strength[3]->setChecked(true);
    m_noise->setValue(o.noise);
    m_clarity->setValue(o.clarity);
    m_treble->setValue(o.treble);
    m_clicks->setChecked(o.clicks);
    m_hum->setChecked(o.hum);
}

RestoreOptions RestoreDialog::options() const
{
    return {m_noise->value(), m_clarity->value(), m_treble->value(), m_clicks->isChecked(), m_hum->isChecked()};
}

QString RestoreDialog::path() const
{
    QString p = QDir::fromNativeSeparators(m_path->text().trimmed());
    if (!p.isEmpty() && !p.endsWith(QLatin1String(".wav"), Qt::CaseInsensitive))
        p += QStringLiteral(".wav");
    return p;
}

WriteFormat RestoreDialog::format() const
{
    WriteFormat f;
    f.sampleRate = m_rateBox->currentData().toInt();
    f.sampleFormat = SampleFormat(m_bits->currentData().toInt());
    f.channels = m_r.channels;
    return f;
}

bool RestoreDialog::replace() const { return m_replace->isChecked(); }
void RestoreDialog::setCompare(bool original) { m_compare->setChecked(original); }

void RestoreDialog::accept()
{
    const QFileInfo f(path());
    if (path().isEmpty() || !f.dir().exists() || f.isRelative()) {
        QMessageBox::warning(this, windowTitle(), tr("Choose a folder that exists, and a file name."));
        return;
    }
    for (const QString& used : m_r.inUse)
        if (QFileInfo(used) == f) {
            QMessageBox::warning(this, windowTitle(), tr("This file is used in the project. Choose another name."));
            return;
        }
    if (f.exists() && QMessageBox::question(this, windowTitle(), tr("“%1” exists already. Replace it?").arg(f.fileName())) != QMessageBox::Yes)
        return;
    QSettings s;
    for (int i = 0; i < 4; ++i)
        if (m_strength[i]->isChecked())
            s.setValue(QStringLiteral("restore/strength"), i);
    s.setValue(QStringLiteral("restore/noise"), m_noise->value());
    s.setValue(QStringLiteral("restore/clarity"), m_clarity->value());
    s.setValue(QStringLiteral("restore/treble"), m_treble->value());
    s.setValue(QStringLiteral("restore/clicks"), m_clicks->isChecked());
    s.setValue(QStringLiteral("restore/hum"), m_hum->isChecked());
    s.setValue(QStringLiteral("restore/rate"), m_rateBox->currentData());
    s.setValue(QStringLiteral("restore/bits"), m_bits->currentData());
    s.setValue(QStringLiteral("restore/replace"), replace());
    QDialog::accept();
}

void RestoreDialog::done(int result)
{
    stop();
    QDialog::done(result);
}

void RestoreDialog::changed()
{
    if (m_playing && !m_compare->isChecked()) {
        m_position = position();
        m_again.start(200);
    }
}

int64_t RestoreDialog::position() const
{
    if (!m_playing || m_waiting || !m_player->isPlaying())
        return m_position;
    return std::clamp(m_player->position() + (m_preview ? m_start : 0), m_from, m_to);
}

void RestoreDialog::showPosition(int64_t t)
{
    const QSignalBlocker b(m_place);
    if (!m_place->isSliderDown())
        m_place->setValue(int((t - m_from) * 10000 / std::max<int64_t>(1, m_to - m_from)));
    m_time->setText(timeText(t - m_from, m_rate));
}

void RestoreDialog::play(int64_t at)
{
    m_again.stop();
    m_player->stop();
    m_preview.reset();
    if (at < m_from || at >= m_to - m_rate / 20)
        at = m_from;
    m_position = m_start = at;
    m_playing = true;
    m_waiting = !m_compare->isChecked();
    m_play->setIcon(Icons::make(QStringLiteral("stop")));
    m_play->setText(tr("Stop"));
    m_timer.start();
    m_end = m_waiting ? std::min(m_to, at + 180LL * m_rate) : m_to; // made as it plays, three minutes at a time
    if (!m_waiting) {
        QString err;
        m_player->setDevice(AppSettings::outputDevice());
        m_player->setPlan(m_r.plan);
        m_player->setParams(m_r.params);
        if (!m_player->play(m_rate, at, -1, -1, m_to, &err)) {
            stop();
            m_state->setText(err);
            return;
        }
        tick();
        return;
    }
    m_preview = std::make_unique<Preview>();
    Preview* p = m_preview.get();
    p->source = std::make_shared<Source>();
    const int64_t total = m_end - at;
    const int ch = m_r.channels;
    float* out = p->source->allocate(total, ch, m_rate);
    p->thread = std::thread([p, out, total, ch, at, plan = m_r.plan, a = m_r.analysis, o = options(), rate = m_rate]() {
        const int64_t join = rate / 50;
        std::vector<float> tail;
        for (int64_t pos = 0; pos < total && !p->cancel;) {
            const int64_t n = std::min<int64_t>(total - pos, rate * 5LL), extra = std::min(join, total - pos - n);
            const auto v = restorePiece(*plan, a, o, ch, rate, at + pos, n + extra, &p->cancel);
            if (p->cancel)
                return;
            std::copy(v.begin(), v.begin() + n * ch, out + pos * ch);
            for (size_t i = 0; i < std::min(tail.size(), size_t(n * ch)); ++i) {
                const float u = float(i / size_t(ch)) / float(join);
                out[size_t(pos * ch) + i] = tail[i] * (1 - u) + v[i] * u;
            }
            tail.assign(v.begin() + n * ch, v.end());
            pos += n;
            p->ready = pos;
        }
    });
    tick();
}

void RestoreDialog::stop()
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

void RestoreDialog::tick()
{
    if (m_playing && m_waiting && m_preview && m_preview->ready > 0) {
        m_waiting = false;
        Clip c;
        c.source = 1;
        c.length = m_end - m_start;
        QString err;
        m_player->setDevice(AppSettings::outputDevice());
        m_player->setPlan(std::make_shared<RenderPlan>(ClipList{c}, SourceMap{{1, m_preview->source}}, FadeShape::EqualPower));
        m_player->setParams(m_r.params);
        if (!m_player->play(m_rate, 0, -1, -1, c.length, &err)) {
            stop();
            m_state->setText(err);
            return;
        }
    }
    if (m_playing && !m_again.isActive())
        showPosition(position());
    if (!m_playing)
        m_state->setText(tr("You can listen before you decide. The settings can be changed while it plays."));
    else if (m_waiting)
        m_state->setText(tr("Getting it ready…"));
    else if (m_preview)
        m_state->setText(tr("You hear the new sound."));
    else
        m_state->setText(tr("You hear the recording as it was."));
}

} // namespace tc
