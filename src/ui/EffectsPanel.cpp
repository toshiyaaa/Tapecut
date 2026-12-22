// SPDX-License-Identifier: GPL-3.0-only
#include "EffectsPanel.h"

#include "../app/Icons.h"
#include "../app/Theme.h"
#include "../dsp/Chain.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <cmath>

namespace tc {

// ---------------------------------------------------------------- EQ graph

class EqGraph : public QWidget {
public:
    EqGraph(Project* project, QWidget* parent) : QWidget(parent), m_project(project)
    {
        setMinimumHeight(150);
        setMouseTracking(true);
        connect(project, &Project::changed, this, qOverload<>(&QWidget::update));
        connect(Theme::Notifier::instance(), &Theme::Notifier::changed, this, qOverload<>(&QWidget::update));
        setToolTip(tr("Drag a point to change the frequency and gain; use the wheel over a point to change its width (Q)."));
    }
    std::function<void(int, const EqBand&)> onBand;

protected:
    double fMax() const { return std::min(20000.0, m_project->rate() * 0.49); }
    double xOfF(double f) const
    {
        const QRect r = plot();
        return r.left() + r.width() * std::log(f / 20.0) / std::log(fMax() / 20.0);
    }
    double fOfX(double x) const
    {
        const QRect r = plot();
        return 20.0 * std::pow(fMax() / 20.0, std::clamp((x - r.left()) / double(r.width()), 0.0, 1.0));
    }
    double yOfDb(double db) const
    {
        const QRect r = plot();
        return r.center().y() - db / 18.0 * (r.height() / 2.0);
    }
    double dbOfY(double y) const
    {
        const QRect r = plot();
        return std::clamp((r.center().y() - y) / (r.height() / 2.0) * 18.0, -18.0, 18.0);
    }
    QRect plot() const { return rect().adjusted(30, 6, -6, -18); }
    QPointF pointOf(const EqBand& b) const
    {
        const bool pass = b.type == EqType::HighPass || b.type == EqType::LowPass;
        return {xOfF(b.freq), pass ? yOfDb(0) : yOfDb(b.gainDb)};
    }
    int bandAt(const QPoint& pos) const
    {
        const auto& eq = m_project->params().eq;
        for (int i = 0; i < kEqBands; ++i)
            if (QLineF(pointOf(eq[size_t(i)]), pos).length() < 9)
                return i;
        return -1;
    }
    void paintEvent(QPaintEvent*) override
    {
        const Theme::Colors& c = Theme::colors();
        QPainter p(this);
        p.fillRect(rect(), c.waveBg);
        const QRect r = plot();
        QFont f = font();
        f.setPointSizeF(7.5);
        p.setFont(f);
        for (double fr : {20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0}) {
            if (fr > fMax())
                break;
            const int x = int(xOfF(fr));
            p.setPen(c.grid);
            p.drawLine(x, r.top(), x, r.bottom());
            p.setPen(c.faint);
            p.drawText(QRect(x - 20, r.bottom() + 2, 40, 14), Qt::AlignCenter, fr >= 1000 ? QStringLiteral("%1k").arg(fr / 1000) : QString::number(fr));
        }
        for (int db : {-18, -12, -6, 0, 6, 12, 18}) {
            const int y = int(yOfDb(db));
            p.setPen(db == 0 ? c.border : c.grid);
            p.drawLine(r.left(), y, r.right(), y);
            p.setPen(c.faint);
            p.drawText(QRect(0, y - 7, 26, 14), Qt::AlignRight | Qt::AlignVCenter, QString::number(db));
        }
        const ChainParams& prm = m_project->params();
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath path;
        for (int x = r.left(); x <= r.right(); ++x) {
            const double db = std::clamp(eqResponseDb(prm, m_project->rate(), fOfX(x)), -24.0, 24.0);
            if (x == r.left()) path.moveTo(x, yOfDb(db)); else path.lineTo(x, yOfDb(db));
        }
        QColor line = prm.eqOn ? c.accent : c.faint;
        p.setPen(QPen(line, 2));
        p.save();
        p.setClipRect(r);
        p.drawPath(path);
        p.restore();
        for (int i = 0; i < kEqBands; ++i) {
            const EqBand& b = prm.eq[size_t(i)];
            const QPointF pt = pointOf(b);
            p.setPen(QPen(b.on ? c.fade : c.faint, 1.5));
            p.setBrush(i == m_drag || i == m_hover ? QBrush(b.on ? c.fade : c.faint) : QBrush(c.waveBg));
            p.drawEllipse(pt, 6, 6);
            p.setPen(i == m_drag || i == m_hover ? c.waveBg : (b.on ? c.fade : c.faint));
            p.drawText(QRectF(pt.x() - 6, pt.y() - 6, 12, 12), Qt::AlignCenter, QString::number(i + 1));
        }
    }
    void mousePressEvent(QMouseEvent* e) override { m_drag = bandAt(e->pos()); }
    void mouseMoveEvent(QMouseEvent* e) override
    {
        if (m_drag < 0) {
            const int h = bandAt(e->pos());
            if (h != m_hover) {
                m_hover = h;
                update();
            }
            return;
        }
        EqBand b = m_project->params().eq[size_t(m_drag)];
        b.on = true;
        b.freq = std::clamp(fOfX(e->pos().x()), 20.0, fMax());
        if (b.type != EqType::HighPass && b.type != EqType::LowPass)
            b.gainDb = std::round(dbOfY(e->pos().y()) * 10.0) / 10.0;
        if (onBand) onBand(m_drag, b);
    }
    void mouseReleaseEvent(QMouseEvent*) override { m_drag = -1; update(); }
    void wheelEvent(QWheelEvent* e) override
    {
        const int i = bandAt(e->position().toPoint());
        if (i < 0)
            return;
        EqBand b = m_project->params().eq[size_t(i)];
        if (b.type == EqType::HighPass || b.type == EqType::LowPass)
            return;
        b.q = std::clamp(b.q * (e->angleDelta().y() > 0 ? 1.15 : 1 / 1.15), 0.1, 18.0);
        if (onBand) onBand(i, b);
        e->accept();
    }

private:
    Project* m_project;
    int m_drag = -1, m_hover = -1;
};

// ---------------------------------------------------------------- compressor graph

class CompGraph : public QWidget {
public:
    CompGraph(Project* project, QWidget* parent) : QWidget(parent), m_project(project)
    {
        setFixedSize(112, 112);
        connect(project, &Project::changed, this, qOverload<>(&QWidget::update));
        connect(Theme::Notifier::instance(), &Theme::Notifier::changed, this, qOverload<>(&QWidget::update));
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const Theme::Colors& c = Theme::colors();
        QPainter p(this);
        p.fillRect(rect(), c.waveBg);
        const QRectF r = QRectF(rect()).adjusted(4, 4, -4, -4);
        const auto px = [&](double db) { return r.left() + (db + 60.0) / 60.0 * r.width(); };
        const auto py = [&](double db) { return r.bottom() - (db + 60.0) / 60.0 * r.height(); };
        p.setPen(c.grid);
        for (int db = -60; db <= 0; db += 12) {
            p.drawLine(QPointF(px(db), r.top()), QPointF(px(db), r.bottom()));
            p.drawLine(QPointF(r.left(), py(db)), QPointF(r.right(), py(db)));
        }
        p.setPen(QPen(c.faint, 1, Qt::DashLine));
        p.drawLine(QPointF(px(-60), py(-60)), QPointF(px(0), py(0)));
        const ChainParams& prm = m_project->params();
        const double makeup = prm.compAutoMakeup ? compAutoMakeupDb(prm) : prm.compMakeupDb;
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath path;
        for (double x = -60; x <= 0.001; x += 0.5) {
            const double y = std::clamp(compCurveDb(prm, x) + makeup, -60.0, 6.0);
            if (x == -60) path.moveTo(px(x), py(y)); else path.lineTo(px(x), py(y));
        }
        p.save();
        p.setClipRect(r);
        p.setPen(QPen(prm.compOn ? c.accent : c.faint, 2));
        p.drawPath(path);
        p.restore();
    }

private:
    Project* m_project;
};


// ---------------------------------------------------------------- panel

namespace {

// A tab page: scrolls when the panel is made small.
QWidget* page(QWidget* parent, QWidget** inner, QVBoxLayout** lay)
{
    auto* scroll = new QScrollArea(parent);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* w = new QWidget(scroll);
    *lay = new QVBoxLayout(w);
    (*lay)->setContentsMargins(8, 8, 8, 8);
    (*lay)->setSpacing(6);
    scroll->setWidget(w);
    *inner = w;
    return scroll;
}

QLabel* note(const QString& text, QWidget* parent)
{
    auto* l = Theme::makeLabel(text, "note", parent);
    l->setWordWrap(true);
    return l;
}

QString msText(double v)
{
    return v < 10 ? QStringLiteral("%1 ms").arg(v, 0, 'f', 1) : QStringLiteral("%1 ms").arg(v, 0, 'f', 0);
}

} // namespace

EffectsPanel::EffectsPanel(Project* project, QWidget* parent) : QWidget(parent), m_project(project)
{
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    m_tabs = new QTabWidget(this);
    m_tabs->addTab(buildChannels(), tr("Channels"));
    m_tabs->addTab(buildNoise(), tr("Noise reduction"));
    m_tabs->addTab(buildGate(), tr("Gate"));
    m_tabs->addTab(buildEq(), tr("EQ"));
    m_tabs->addTab(buildComp(), tr("Compressor"));
    m_tabs->addTab(buildOutput(), tr("Limiter / output"));
    for (int i = 0; i < m_tabs->count(); ++i)
        m_tabs->setTabToolTip(i, QStringLiteral("Alt+%1").arg(i + 1));
    lay->addWidget(m_tabs);
    connect(project, &Project::changed, this, &EffectsPanel::refresh);
    refresh();
}

void EffectsPanel::showTab(int index) { m_tabs->setCurrentIndex(index); }
int EffectsPanel::tabCount() const { return m_tabs->count(); }

void EffectsPanel::change(const QString& text, int key, const std::function<void(ChainParams&)>& edit)
{
    if (m_refreshing)
        return;
    ChainParams p = m_project->params();
    edit(p);
    m_project->applyParams(text, p, key);
}

Knob* EffectsPanel::knob(QWidget* parent, const QString& label, double min, double max, double def, Knob::Scale scale, int decimals,
                         const QString& unit, const QString& undoText, int key, double ChainParams::*member)
{
    auto* k = new Knob(label, min, max, def, scale, parent);
    k->setDecimals(decimals, unit);
    connect(k, &Knob::changed, this, [this, undoText, key, member](double v) {
        change(undoText, key, [member, v](ChainParams& p) { p.*member = v; });
    });
    m_refreshers.push_back([this, k, member]() { k->setValue(m_project->params().*member); });
    return k;
}

PowerSwitch* EffectsPanel::power(QWidget* parent, const QString& text, const QString& undoText, bool ChainParams::*member)
{
    auto* b = new PowerSwitch(text, parent);
    connect(b, &PowerSwitch::toggled, this, [this, undoText, member](bool v) {
        change(undoText, -1, [member, v](ChainParams& p) { p.*member = v; });
    });
    m_refreshers.push_back([this, b, member]() { b->setChecked(m_project->params().*member); });
    return b;
}

void EffectsPanel::refresh()
{
    m_refreshing = true;
    for (auto& f : m_refreshers)
        f();
    const ChainParams& p = m_project->params();
    const bool mono = p.outChannels == 1;
    m_stereo->setChecked(!mono);
    m_mono->setChecked(mono);
    m_monoMode->setCurrentIndex(int(p.monoMode));
    m_monoMode->setEnabled(mono);
    m_invL->setChecked(p.invertL);
    m_invR->setChecked(p.invertR);
    m_invM->setChecked(p.invertMono);
    m_invM->setEnabled(mono);
    m_channelNote->setText(mono ? tr("1CH: the two channels are made into one (see “How”). L / R polarity is applied before that.")
                                : tr("2CH: left and right are kept. Use the buttons to turn a channel's polarity around."));
    const bool learned = p.nrFftSize == nrFftSizeFor(m_project->rate()) && !p.nrProfile.empty();
    m_nrState->setText(learned ? tr("Noise profile: learned")
                               : tr("Noise profile: not learned yet. Select a part with only noise and press “Learn from selection”, or use “Find automatically”."));
    Theme::setStyleProperty(m_nrState, "role", learned ? QStringLiteral("muted") : QStringLiteral("warn"));
    m_nrOn->setEnabled(learned);
    m_refreshing = false;
}

void EffectsPanel::setGainReduction(float gateDb, float compDb, float limDb, bool playing)
{
    const ChainParams& p = m_project->params();
    const bool gate = playing && p.gateOn;
    m_gateOpen->setLit(gate && gateDb < 1.0f);
    m_gateClosed->setLit(gate && gateDb >= 1.0f);
    m_gateAtten->setValue(gate ? gateDb : 0.0);
    m_compGr->setReduction(playing && p.compOn ? compDb : 0.0);
    m_limGr->setValue(playing && p.limOn ? limDb : 0.0);
}

QWidget* EffectsPanel::buildChannels()
{
    QWidget* w;
    QVBoxLayout* lay;
    QWidget* pg = page(this, &w, &lay);
    auto* plate = new Faceplate(tr("Channels"), w);
    plate->header()->addWidget(new HelpButton(QStringLiteral("channels"), plate));
    auto* box = new QWidget(plate);
    auto* grid = new QGridLayout(box);
    grid->setContentsMargins(0, 4, 0, 4);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(8);
    grid->addWidget(new QLabel(tr("Output"), box), 0, 0);
    m_stereo = new QRadioButton(tr("2CH (stereo)"), box);
    m_mono = new QRadioButton(tr("1CH (mono)"), box);
    auto* group = new QButtonGroup(box);
    group->addButton(m_stereo);
    group->addButton(m_mono);
    auto* row = new QHBoxLayout;
    row->setSpacing(18);
    row->addWidget(m_stereo);
    row->addWidget(m_mono);
    row->addStretch();
    grid->addLayout(row, 0, 1);
    grid->addWidget(new QLabel(tr("How (1CH)"), box), 1, 0);
    m_monoMode = new QComboBox(box);
    m_monoMode->addItems({tr("Mix L + R"), tr("Left only"), tr("Right only")});
    grid->addWidget(m_monoMode, 1, 1, Qt::AlignLeft);
    grid->addWidget(new QLabel(tr("Polarity"), box), 2, 0);
    const auto mk = [box](const QString& text, const QString& tip) {
        auto* b = new QToolButton(box);
        b->setText(text);
        b->setIcon(Icons::make(QStringLiteral("invert")));
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setCheckable(true);
        b->setToolTip(tip);
        return b;
    };
    m_invL = mk(tr("Invert L"), tr("Turn the left channel's polarity around (phase 180°)"));
    m_invR = mk(tr("Invert R"), tr("Turn the right channel's polarity around (phase 180°)"));
    m_invM = mk(tr("Invert 1CH"), tr("Turn the 1CH output's polarity around (phase 180°)"));
    auto* inv = new QHBoxLayout;
    inv->addWidget(m_invL);
    inv->addWidget(m_invR);
    inv->addSpacing(16);
    inv->addWidget(m_invM);
    inv->addStretch();
    grid->addLayout(inv, 2, 1);
    grid->setColumnStretch(1, 1);
    plate->body()->addWidget(box, 1);
    lay->addWidget(plate);
    m_channelNote = note(QString(), w);
    lay->addWidget(m_channelNote);
    lay->addStretch();

    connect(m_stereo, &QRadioButton::toggled, this, [this](bool on) {
        if (on) change(tr("2CH (stereo)"), -1, [](ChainParams& p) { p.outChannels = 2; });
    });
    connect(m_mono, &QRadioButton::toggled, this, [this](bool on) {
        if (on) change(tr("1CH (mono)"), -1, [](ChainParams& p) { p.outChannels = 1; });
    });
    connect(m_monoMode, &QComboBox::currentIndexChanged, this, [this](int i) {
        change(tr("1CH: how"), -1, [i](ChainParams& p) { p.monoMode = MonoMode(i); });
    });
    connect(m_invL, &QToolButton::toggled, this, [this](bool on) { change(tr("Polarity L"), -1, [on](ChainParams& p) { p.invertL = on; }); });
    connect(m_invR, &QToolButton::toggled, this, [this](bool on) { change(tr("Polarity R"), -1, [on](ChainParams& p) { p.invertR = on; }); });
    connect(m_invM, &QToolButton::toggled, this, [this](bool on) { change(tr("Polarity 1CH"), -1, [on](ChainParams& p) { p.invertMono = on; }); });
    return pg;
}

QWidget* EffectsPanel::buildNoise()
{
    QWidget* w;
    QVBoxLayout* lay;
    QWidget* pg = page(this, &w, &lay);
    auto* plate = new Faceplate(tr("Noise reduction"), w);
    m_nrOn = power(plate, tr("ON"), tr("Noise reduction on/off"), &ChainParams::nrOn);
    plate->header()->addWidget(m_nrOn);
    plate->header()->addWidget(new HelpButton(QStringLiteral("noise"), plate));
    auto* b = plate->body();
    b->addWidget(knob(plate, tr("Reduction"), 0, 40, 12, Knob::Scale::Linear, 1, QStringLiteral("dB"), tr("Noise reduction amount"), 110, &ChainParams::nrReductionDb));
    b->addWidget(knob(plate, tr("Sensitivity"), -6, 18, 6, Knob::Scale::Linear, 1, QStringLiteral("dB"), tr("Noise reduction sensitivity"), 111, &ChainParams::nrSensitivityDb));
    b->addWidget(plateDivider(plate));
    auto* col = new QVBoxLayout;
    col->setSpacing(6);
    auto* learn = new QPushButton(Icons::make(QStringLiteral("learn")), tr("Learn from selection"), plate);
    learn->setToolTip(tr("Select a part where there is only the noise (no voice or music), then press this."));
    auto* autoFind = new QPushButton(tr("Find automatically"), plate);
    autoFind->setToolTip(tr("Uses the quietest parts of the whole program as the noise."));
    auto* btns = new QHBoxLayout;
    btns->addWidget(learn);
    btns->addWidget(autoFind);
    btns->addStretch();
    col->addLayout(btns);
    m_nrState = Theme::makeLabel(QString(), "muted", plate);
    m_nrState->setWordWrap(true);
    col->addWidget(m_nrState);
    col->addStretch();
    b->addLayout(col, 1);
    lay->addWidget(plate);
    lay->addWidget(note(tr("Higher sensitivity removes more, but can make the sound “watery”. Listen while you adjust."), w));
    lay->addStretch();
    connect(learn, &QPushButton::clicked, this, [this]() { emit learnNoiseRequested(true); });
    connect(autoFind, &QPushButton::clicked, this, [this]() { emit learnNoiseRequested(false); });
    return pg;
}

QWidget* EffectsPanel::buildGate()
{
    QWidget* w;
    QVBoxLayout* lay;
    QWidget* pg = page(this, &w, &lay);
    auto* plate = new Faceplate(tr("Gate"), w);
    plate->header()->addWidget(power(plate, tr("ON"), tr("Gate on/off"), &ChainParams::gateOn));
    plate->header()->addWidget(new HelpButton(QStringLiteral("gate"), plate));
    auto* b = plate->body();
    b->addWidget(knob(plate, tr("Threshold"), -90, 0, -50, Knob::Scale::Linear, 1, QStringLiteral("dB"), tr("Gate threshold"), 120, &ChainParams::gateThresholdDb));
    b->addWidget(knob(plate, tr("RANGE"), 0, 90, 40, Knob::Scale::Linear, 1, QStringLiteral("dB"), tr("Gate range"), 121, &ChainParams::gateRangeDb));
    b->addWidget(plateDivider(plate));
    auto* attack = knob(plate, tr("Attack"), 0.1, 50, 1, Knob::Scale::Log, 1, QStringLiteral("ms"), tr("Gate attack"), 122, &ChainParams::gateAttackMs);
    attack->setFormat(msText);
    b->addWidget(attack);
    b->addWidget(knob(plate, tr("Hold"), 0, 1000, 50, Knob::Scale::Linear, 0, QStringLiteral("ms"), tr("Gate hold"), 123, &ChainParams::gateHoldMs));
    auto* release = knob(plate, tr("Release"), 5, 2000, 150, Knob::Scale::Log, 0, QStringLiteral("ms"), tr("Gate release"), 124, &ChainParams::gateReleaseMs);
    release->setFormat(msText);
    b->addWidget(release);
    b->addWidget(plateDivider(plate));
    auto* lamps = new QVBoxLayout;
    m_gateOpen = new Lamp(tr("OPEN"), QColor(0x3D, 0xE0, 0x7A), plate);
    m_gateClosed = new Lamp(tr("CLOSED"), QColor(0xFF, 0x3B, 0x2A), plate);
    lamps->addStretch();
    lamps->addWidget(m_gateOpen);
    lamps->addWidget(m_gateClosed);
    lamps->addStretch();
    b->addLayout(lamps);
    m_gateAtten = new LedLadder(tr("ATTEN"), {2, 4, 6, 10, 15, 20, 30, 40, 60}, Qt::Vertical, plate);
    m_gateAtten->setColors(QColor(0xFF, 0xA0, 0x1E), QColor(0xFF, 0x3B, 0x2A), 6);
    b->addWidget(m_gateAtten);
    b->addStretch();
    lay->addWidget(plate);
    lay->addWidget(note(tr("Sound below the threshold is lowered by the range. Useful between words or phrases."), w));
    lay->addStretch();
    return pg;
}

QWidget* EffectsPanel::buildEq()
{
    QWidget* w;
    QVBoxLayout* lay;
    QWidget* pg = page(this, &w, &lay);
    auto* plate = new Faceplate(tr("EQ"), w);
    plate->header()->addWidget(power(plate, tr("ON"), tr("EQ on/off"), &ChainParams::eqOn));
    auto* reset = new QPushButton(tr("Reset"), plate);
    plate->header()->addWidget(reset);
    plate->header()->addWidget(new HelpButton(QStringLiteral("eq"), plate));
    auto* b = plate->body();
    m_eqGraph = new EqGraph(m_project, plate);
    m_eqGraph->setMinimumWidth(260);
    m_eqGraph->setMinimumHeight(200);
    b->addWidget(m_eqGraph, 1);
    const auto freqText = [](double v) {
        return v >= 1000 ? QStringLiteral("%1k").arg(v / 1000.0, 0, 'f', v >= 10000 ? 1 : 2) : QString::number(v, 'f', 0);
    };
    for (int band = 0; band < kEqBands; ++band) {
        b->addWidget(plateDivider(plate));
        auto* col = new QVBoxLayout;
        col->setSpacing(2);
        auto* bon = new PowerSwitch(QString::number(band + 1), plate);
        auto* type = new QComboBox(plate);
        type->addItems({tr("HPF"), tr("LO SHELF"), tr("PEAK"), tr("HI SHELF"), tr("LPF")});
        const QStringList full = {tr("High-pass"), tr("Low shelf"), tr("Peak"), tr("High shelf"), tr("Low-pass")};
        for (int i = 0; i < full.size(); ++i)
            type->setItemData(i, full[i], Qt::ToolTipRole);
        type->setToolTip(tr("Type of band %1").arg(band + 1));
        QFont sf = type->font();
        sf.setPointSizeF(8);
        type->setFont(sf);
        type->setFixedWidth(98);
        auto* freq = new Knob(tr("Freq"), 20, 20000, ChainParams::defaultEq()[size_t(band)].freq, Knob::Scale::Log, plate);
        freq->setDiameter(30);
        freq->setCompact(true);
        freq->setFormat(freqText);
        auto* gain = new Knob(tr("Gain"), -18, 18, 0, Knob::Scale::Linear, plate);
        gain->setDiameter(30);
        gain->setCompact(true);
        gain->setDecimals(1, QStringLiteral("dB"));
        gain->setBipolar(true);
        auto* q = new Knob(QStringLiteral("Q"), 0.1, 18, ChainParams::defaultEq()[size_t(band)].q, Knob::Scale::Log, plate);
        q->setDiameter(30);
        q->setCompact(true);
        q->setDecimals(2, QString());
        auto* slope = new Knob(tr("Slope"), 12, 24, 12, Knob::Scale::Linear, plate);
        slope->setDiameter(30);
        slope->setCompact(true);
        slope->setDetents({12, 24});
        slope->setFormat([](double v) { return QStringLiteral("%1 dB/oct").arg(int(v)); });
        col->addWidget(bon, 0, Qt::AlignHCenter);
        col->addWidget(type, 0, Qt::AlignHCenter);
        col->addWidget(freq, 0, Qt::AlignHCenter);
        col->addWidget(gain, 0, Qt::AlignHCenter);
        col->addWidget(q, 0, Qt::AlignHCenter);
        col->addWidget(slope, 0, Qt::AlignHCenter);
        col->addStretch();
        b->addLayout(col);
        const auto edit = [this, band](const std::function<void(EqBand&)>& f) {
            change(tr("EQ band %1").arg(band + 1), 300 + band, [band, f](ChainParams& p) { f(p.eq[size_t(band)]); });
        };
        connect(bon, &PowerSwitch::toggled, this, [edit](bool v) { edit([v](EqBand& e) { e.on = v; }); });
        connect(type, &QComboBox::currentIndexChanged, this, [edit](int v) { edit([v](EqBand& e) { e.type = EqType(v); }); });
        connect(freq, &Knob::changed, this, [edit](double v) { edit([v](EqBand& e) { e.freq = v; e.on = true; }); });
        connect(gain, &Knob::changed, this, [edit](double v) { edit([v](EqBand& e) { e.gainDb = v; e.on = true; }); });
        connect(q, &Knob::changed, this, [edit](double v) { edit([v](EqBand& e) { e.q = v; e.on = true; }); });
        connect(slope, &Knob::changed, this, [edit](double v) { edit([v](EqBand& e) { e.slope = int(v); e.on = true; }); });
        m_refreshers.push_back([this, band, bon, type, freq, gain, q, slope]() {
            const EqBand& e = m_project->params().eq[size_t(band)];
            bon->setChecked(e.on);
            type->setCurrentIndex(int(e.type));
            freq->setValue(e.freq);
            gain->setValue(e.gainDb);
            q->setValue(e.q);
            slope->setValue(e.slope >= 24 ? 24 : 12);
            const bool pass = e.type == EqType::HighPass || e.type == EqType::LowPass;
            gain->setEnabled(!pass);
            q->setVisible(!pass);
            slope->setVisible(pass);
        });
    }
    lay->addWidget(plate, 1);
    m_eqGraph->onBand = [this](int band, const EqBand& eb) {
        change(tr("EQ band %1").arg(band + 1), 300 + band, [band, eb](ChainParams& p) {
            p.eq[size_t(band)] = eb;
            p.eqOn = true;
        });
    };
    connect(reset, &QPushButton::clicked, this, [this]() { change(tr("EQ reset"), -1, [](ChainParams& p) { p.eq = ChainParams::defaultEq(); }); });
    return pg;
}

QWidget* EffectsPanel::buildComp()
{
    QWidget* w;
    QVBoxLayout* lay;
    QWidget* pg = page(this, &w, &lay);
    auto* plate = new Faceplate(tr("Compressor"), w);
    plate->header()->addWidget(power(plate, tr("ON"), tr("Compressor on/off"), &ChainParams::compOn));
    plate->header()->addWidget(new HelpButton(QStringLiteral("comp"), plate));
    auto* b = plate->body();
    b->addWidget(knob(plate, tr("Threshold"), -60, 0, -18, Knob::Scale::Linear, 1, QStringLiteral("dB"), tr("Compressor threshold"), 130, &ChainParams::compThresholdDb));
    auto* ratio = knob(plate, tr("Ratio"), 1.5, 20, 3, Knob::Scale::Linear, 1, QString(), tr("Compressor ratio"), 131, &ChainParams::compRatio);
    ratio->setDetents({1.5, 2, 3, 4, 6, 8, 10, 20});
    ratio->setFormat([](double v) { return QStringLiteral("%1 : 1").arg(QString::number(v, 'g', 3)); });
    b->addWidget(ratio);
    b->addWidget(knob(plate, tr("Knee"), 0, 24, 6, Knob::Scale::Linear, 1, QStringLiteral("dB"), tr("Compressor knee"), 134, &ChainParams::compKneeDb));
    b->addWidget(plateDivider(plate));
    auto* attack = knob(plate, tr("Attack"), 0.1, 200, 10, Knob::Scale::Log, 1, QStringLiteral("ms"), tr("Compressor attack"), 132, &ChainParams::compAttackMs);
    attack->setFormat(msText);
    b->addWidget(attack);
    auto* release = knob(plate, tr("Release"), 5, 2000, 150, Knob::Scale::Log, 0, QStringLiteral("ms"), tr("Compressor release"), 133, &ChainParams::compReleaseMs);
    release->setFormat(msText);
    b->addWidget(release);
    b->addWidget(plateDivider(plate));
    auto* mk = new QVBoxLayout;
    mk->setSpacing(2);
    auto* makeup = knob(plate, tr("Make-up"), -12, 24, 0, Knob::Scale::Linear, 1, QStringLiteral("dB"), tr("Compressor make-up gain"), 135, &ChainParams::compMakeupDb);
    makeup->setBipolar(true);
    mk->addWidget(makeup, 0, Qt::AlignHCenter);
    auto* autoMk = power(plate, tr("AUTO"), tr("Automatic make-up gain"), &ChainParams::compAutoMakeup);
    autoMk->setLampColor(QColor(0xFF, 0xB0, 0x20));
    autoMk->setToolTip(tr("Automatic make-up gain"));
    mk->addWidget(autoMk, 0, Qt::AlignHCenter);
    mk->addStretch();
    b->addLayout(mk);
    b->addWidget(plateDivider(plate));
    m_compGr = new NeedleMeter(NeedleMeter::Kind::GainReduction, QString(), plate);
    m_compGr->setMinimumSize(200, 116);
    m_compGr->setMaximumWidth(260);
    b->addWidget(m_compGr, 1);
    m_compGraph = new CompGraph(m_project, plate);
    m_compGraph->setToolTip(tr("Input level (across) and output level (up), in dB"));
    b->addWidget(m_compGraph, 0, Qt::AlignVCenter);
    lay->addWidget(plate);
    lay->addStretch();
    m_refreshers.push_back([this, makeup]() { makeup->setEnabled(!m_project->params().compAutoMakeup); });
    return pg;
}

QWidget* EffectsPanel::buildOutput()
{
    QWidget* w;
    QVBoxLayout* lay;
    QWidget* pg = page(this, &w, &lay);
    auto* plate = new Faceplate(tr("Output / limiter"), w);
    auto* limOn = power(plate, tr("LIMITER"), tr("Limiter on/off"), &ChainParams::limOn);
    limOn->setToolTip(tr("Limiter on/off"));
    plate->header()->addWidget(limOn);
    plate->header()->addWidget(new HelpButton(QStringLiteral("limiter"), plate));
    auto* b = plate->body();
    auto* gain = knob(plate, tr("Master gain"), -24, 24, 0, Knob::Scale::Linear, 1, QStringLiteral("dB"), tr("Master gain"), 140, &ChainParams::masterGainDb);
    gain->setBipolar(true);
    gain->setDiameter(54);
    b->addWidget(gain);
    b->addWidget(plateDivider(plate));
    b->addWidget(knob(plate, tr("Ceiling"), -12, 0, -1, Knob::Scale::Linear, 1, QStringLiteral("dBFS"), tr("Limiter ceiling"), 141, &ChainParams::limCeilingDb));
    auto* release = knob(plate, tr("Release"), 1, 1000, 60, Knob::Scale::Log, 0, QStringLiteral("ms"), tr("Limiter release"), 142, &ChainParams::limReleaseMs);
    release->setFormat(msText);
    b->addWidget(release);
    b->addWidget(plateDivider(plate));
    m_limGr = new LedLadder(tr("GR dB"), {0.5, 1, 2, 3, 4, 6, 8, 10, 12, 16}, Qt::Vertical, plate);
    m_limGr->setColors(QColor(0xF5, 0xC5, 0x18), QColor(0xFF, 0x3B, 0x2A), 6);
    b->addWidget(m_limGr);
    b->addStretch();
    lay->addWidget(plate);
    lay->addWidget(note(tr("The limiter looks 1.5 ms ahead, so peaks never go above the ceiling. The master gain is applied before it."), w));
    lay->addStretch();
    return pg;
}

} // namespace tc
