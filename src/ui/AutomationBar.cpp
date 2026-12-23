// SPDX-License-Identifier: GPL-3.0-only
#include "AutomationBar.h"

#include "../app/Theme.h"
#include "Hardware.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QRegularExpression>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace tc {

static QString trA(const char* s) { return QCoreApplication::translate("tc::Automation", s); }

QColor autoColor() { return Theme::isDark() ? QColor(0xFF, 0x7A, 0xC8) : QColor(0xC2, 0x18, 0x7B); }

QString autoParamName(int param, const ChainParams& p)
{
    const AutoParam& a = autoParams()[size_t(param)];
    if (a.band >= 0) {
        const QString what = a.bandFlag ? trA(QT_TRANSLATE_NOOP("tc::Automation", "ON / OFF")) : a.bandValue == &EqBand::freq ? trA(QT_TRANSLATE_NOOP("tc::Automation", "Frequency"))
                             : a.bandValue == &EqBand::gainDb ? trA(QT_TRANSLATE_NOOP("tc::Automation", "Gain")) : QStringLiteral("Q");
        return trA(QT_TRANSLATE_NOOP("tc::Automation", "EQ %1: %2")).arg(a.band + 1).arg(what);
    }
    if (p.linkLevel && a.value == &ChainParams::trimLDb)
        return trA(QT_TRANSLATE_NOOP("tc::Automation", "Channels: L/R trim"));
    if (p.linkVolume && a.value == &ChainParams::volLDb)
        return trA(QT_TRANSLATE_NOOP("tc::Automation", "Channels: L/R volume"));
    if (p.linkPan && a.value == &ChainParams::panL)
        return trA(QT_TRANSLATE_NOOP("tc::Automation", "Channels: L/R pan (R mirrored)"));
    static const struct { const char *key, *name; } names[] = {
        {"gain", QT_TRANSLATE_NOOP("tc::Automation", "Output: gain")},
        {"levelL", QT_TRANSLATE_NOOP("tc::Automation", "Channels: L trim")},
        {"levelR", QT_TRANSLATE_NOOP("tc::Automation", "Channels: R trim")},
        {"volumeL", QT_TRANSLATE_NOOP("tc::Automation", "Channels: L volume")},
        {"volumeR", QT_TRANSLATE_NOOP("tc::Automation", "Channels: R volume")},
        {"panL", QT_TRANSLATE_NOOP("tc::Automation", "Channels: L pan")},
        {"panR", QT_TRANSLATE_NOOP("tc::Automation", "Channels: R pan")},
        {"invertL", QT_TRANSLATE_NOOP("tc::Automation", "Channels: invert L")},
        {"invertR", QT_TRANSLATE_NOOP("tc::Automation", "Channels: invert R")},
        {"nrOn", QT_TRANSLATE_NOOP("tc::Automation", "Noise reduction: ON / OFF")},
        {"nrReduction", QT_TRANSLATE_NOOP("tc::Automation", "Noise reduction: reduction")},
        {"nrSensitivity", QT_TRANSLATE_NOOP("tc::Automation", "Noise reduction: sensitivity")},
        {"gateOn", QT_TRANSLATE_NOOP("tc::Automation", "Gate: ON / OFF")},
        {"gateThreshold", QT_TRANSLATE_NOOP("tc::Automation", "Gate: threshold")},
        {"gateRange", QT_TRANSLATE_NOOP("tc::Automation", "Gate: range")},
        {"gateAttack", QT_TRANSLATE_NOOP("tc::Automation", "Gate: attack")},
        {"gateHold", QT_TRANSLATE_NOOP("tc::Automation", "Gate: hold")},
        {"gateRelease", QT_TRANSLATE_NOOP("tc::Automation", "Gate: release")},
        {"eqOn", QT_TRANSLATE_NOOP("tc::Automation", "EQ: ON / OFF")},
        {"deOn", QT_TRANSLATE_NOOP("tc::Automation", "De-esser: ON / OFF")},
        {"deFreq", QT_TRANSLATE_NOOP("tc::Automation", "De-esser: frequency")},
        {"deThreshold", QT_TRANSLATE_NOOP("tc::Automation", "De-esser: threshold")},
        {"deRange", QT_TRANSLATE_NOOP("tc::Automation", "De-esser: range")},
        {"compOn", QT_TRANSLATE_NOOP("tc::Automation", "Compressor: ON / OFF")},
        {"compThreshold", QT_TRANSLATE_NOOP("tc::Automation", "Compressor: threshold")},
        {"compRatio", QT_TRANSLATE_NOOP("tc::Automation", "Compressor: ratio")},
        {"compKnee", QT_TRANSLATE_NOOP("tc::Automation", "Compressor: knee")},
        {"compAttack", QT_TRANSLATE_NOOP("tc::Automation", "Compressor: attack")},
        {"compRelease", QT_TRANSLATE_NOOP("tc::Automation", "Compressor: release")},
        {"compMakeup", QT_TRANSLATE_NOOP("tc::Automation", "Compressor: make-up")},
        {"limOn", QT_TRANSLATE_NOOP("tc::Automation", "Limiter: ON / OFF")},
        {"limCeiling", QT_TRANSLATE_NOOP("tc::Automation", "Limiter: ceiling")},
        {"limRelease", QT_TRANSLATE_NOOP("tc::Automation", "Limiter: release")},
        {"ditherOn", QT_TRANSLATE_NOOP("tc::Automation", "Dither removal: ON / OFF")},
        {"ditherThreshold", QT_TRANSLATE_NOOP("tc::Automation", "Dither removal: threshold")},
    };
    for (const auto& n : names)
        if (std::strcmp(n.key, a.key) == 0)
            return trA(n.name);
    return QString::fromLatin1(a.key);
}

QString autoValueText(int param, double v)
{
    const AutoParam& a = autoParams()[size_t(param)];
    const auto minus = [](QString s) { return s.replace(QLatin1Char('-'), QChar(0x2212)); };
    if (a.meter && v <= a.min)
        return QStringLiteral("−∞ dB");
    if (a.isSwitch)
        return v >= 0.5 ? QStringLiteral("ON") : QStringLiteral("OFF");
    if (a.value == &ChainParams::panL || a.value == &ChainParams::panR) {
        const int n = int(std::lround(v));
        return n == 0 ? QStringLiteral("C") : n < 0 ? QStringLiteral("L%1").arg(-n) : QStringLiteral("R%1").arg(n);
    }
    if (a.bandValue == &EqBand::freq || a.value == &ChainParams::deFreqHz)
        return v >= 1000 ? QStringLiteral("%1 kHz").arg(v / 1000, 0, 'f', 2) : QStringLiteral("%1 Hz").arg(v, 0, 'f', 0);
    if (a.bandValue == &EqBand::q)
        return QString::number(v, 'f', 2);
    if (a.value == &ChainParams::compRatio)
        return QStringLiteral("%1 : 1").arg(v, 0, 'f', 1);
    if (std::strstr(a.key, "Attack") || std::strstr(a.key, "Release") || std::strstr(a.key, "Hold"))
        return QStringLiteral("%1 ms").arg(v, 0, 'f', v < 10 ? 1 : 0);
    return minus(QStringLiteral("%1 dB").arg(v, 0, 'f', 1));
}

void AutoValueBox::setParam(int param)
{
    m_param = param;
    const AutoParam& a = autoParams()[size_t(param)];
    setDecimals(4);
    setRange(a.min, a.max);
}

double AutoValueBox::valueFromText(const QString& text) const
{
    const AutoParam& a = autoParams()[size_t(m_param)];
    QString s = text.trimmed().toUpper().replace(QChar(0x2212), QLatin1Char('-'));
    if (a.meter && (s.contains(QChar(0x221E)) || s.contains(u"INF")))
        return a.min;
    if (a.isSwitch)
        return s == u"ON" || s == u"1" ? 1 : 0;
    static const QRegularExpression number(QStringLiteral("-?[0-9]+([.][0-9]+)?"));
    const auto m = number.match(s);
    double v = m.hasMatch() ? m.captured().toDouble() : s == u"C" ? 0 : value();
    if (a.value == &ChainParams::panL || a.value == &ChainParams::panR)
        v = s.startsWith(u'L') ? -std::abs(v) : v;
    else if (s.contains(u'K') && m.hasMatch())
        v *= 1000;
    return std::clamp(v, a.min, a.max);
}

void AutoValueBox::stepBy(int steps)
{
    const AutoParam& a = autoParams()[size_t(m_param)];
    if (a.isSwitch)
        setValue(steps > 0 ? 1 : 0);
    else if (a.log)
        setValue(value() * std::pow(1.02, steps));
    else
        setValue(value() + steps * (a.max - a.min > 90 ? 1.0 : 0.1));
}

// ---------------------------------------------------------------- the row

namespace {
enum Kind { Line, Slow, Fast, SShape, Stepped };
int kindOf(const AutoPoint& p)
{
    return p.curve == AutoCurve::Step ? Stepped : p.curve == AutoCurve::SCurve ? SShape : p.curve == AutoCurve::Line || std::abs(p.bend) < 1e-6 ? Line : p.bend > 0 ? Slow : Fast;
}
QStringList kindNames()
{
    return {trA(QT_TRANSLATE_NOOP("tc::Automation", "Straight")), trA(QT_TRANSLATE_NOOP("tc::Automation", "Starts slowly")), trA(QT_TRANSLATE_NOOP("tc::Automation", "Starts fast")),
            trA(QT_TRANSLATE_NOOP("tc::Automation", "S curve")), trA(QT_TRANSLATE_NOOP("tc::Automation", "Step (hold)"))};
}
} // namespace

AutomationBar::AutomationBar(Project* project, QWidget* parent) : QWidget(parent), m_project(project)
{
    auto* lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(4);
    m_where = Theme::makeLabel(QString(), "muted", this);
    lay->addWidget(m_where);
    m_name = Theme::makeLabel(QString(), "autoName", this);
    m_name->setToolTip(tr("The setting whose line is shown. Click a knob or a switch in the effects below to choose another one."));
    lay->addWidget(m_name);
    const auto button = [this, lay](const QString& text, const QString& tip) {
        auto* b = new QToolButton(this);
        b->setText(text);
        b->setProperty("kind", QStringLiteral("target"));
        b->setFocusPolicy(Qt::NoFocus);
        b->setToolTip(tip);
        lay->addWidget(b);
        return b;
    };
    m_list = button(tr("Lines"), tr("All settings of this target that have a line; choose one to see it"));
    m_list->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(m_list);
    m_list->setMenu(menu);
    connect(menu, &QMenu::aboutToShow, this, [this, menu]() { fillList(menu); });
    lay->addStretch(1);
    m_on = button(tr("In use"), tr("Off: the points are kept, but the setting stays where the knob is"));
    m_on->setCheckable(true);
    lay->addSpacing(8);
    lay->addWidget(Theme::makeLabel(tr("Point"), "muted", this));
    m_value = new AutoValueBox(this);
    m_value->setKeyboardTracking(false);
    m_value->setMinimumWidth(104);
    m_value->setFocusPolicy(Qt::ClickFocus);
    lay->addWidget(m_value);
    m_curve = new QComboBox(this);
    m_curve->addItems(kindNames());
    m_curve->setFocusPolicy(Qt::ClickFocus);
    m_curve->setToolTip(tr("How the value goes on from the chosen point to the next one (Alt and drag the line: bend it)"));
    lay->addWidget(m_curve);
    m_delete = button(tr("Delete the point"), tr("Also: the Delete key. All chosen points go. To choose several: drag a frame around them with the Selection tool (V), or Ctrl and click."));
    m_clear = button(tr("Delete the line"), tr("Takes away all points of this setting"));
    lay->addWidget(new HelpButton(QStringLiteral("automation"), this));

    connect(m_on, &QToolButton::clicked, this, [this](bool on) { edit(on ? tr("Automation on") : tr("Automation off"), [on](AutoLane& l) { l.on = on; }); });
    connect(m_value, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (!m_busy)
            edit(tr("Automation: value"), [this, v](AutoLane& l) { l.points[size_t(m_point)].value = v; }, 6900000 + m_point);
    });
    connect(m_curve, &QComboBox::activated, this, &AutomationBar::setCurve);
    connect(m_delete, &QToolButton::clicked, this, &AutomationBar::deleteRequested);
    connect(m_clear, &QToolButton::clicked, this, [this]() {
        edit(tr("Delete the automation line"), [](AutoLane& l) { l.points.clear(); });
        setPoint(-1);
    });
    connect(project, &Project::changed, this, &AutomationBar::refresh);
    connect(project, &Project::fxPlaceChanged, this, [this]() { setPoint(-1); });
    refresh();
}

void AutomationBar::choose(int param)
{
    if (param < 0)
        return;
    const ChainParams p = m_project->fxParams();
    param = linkedParam(param, p);
    if (param != m_param) {
        m_param = param;
        m_point = -1;
        emit pointChosen(-1);
        emit paramChosen(param);
    }
    refresh();
}

void AutomationBar::start()
{
    if (!lane())
        if (const AutoLanes* all = m_project->lanesAt(m_project->fxPlace())) {
            const int block = m_project->fxPlace().target == Project::FxTarget::Block ? m_project->fxPlace().block : 0;
            for (const AutoLane& l : *all)
                if (l.block == block) {
                    choose(l.param);
                    break;
                }
        }
    emit paramChosen(m_param);
    refresh();
}

void AutomationBar::setPoint(int index)
{
    m_point = index;
    refresh();
}

void AutomationBar::edit(const QString& text, const std::function<void(AutoLane&)>& f, int key)
{
    const AutoLane* l = lane();
    if (m_busy || !l)
        return;
    AutoLane copy = *l;
    f(copy);
    if (!(copy == *l))
        m_project->applyLane(m_project->fxPlace(), text, copy, key);
}

void AutomationBar::setCurve(int kind)
{
    edit(tr("Automation: curve"), [this, kind](AutoLane& l) {
        if (m_point < 0 || m_point >= int(l.points.size()))
            return;
        AutoPoint& p = l.points[size_t(m_point)];
        p.curve = kind == Line ? AutoCurve::Line : kind == Stepped ? AutoCurve::Step : kind == SShape ? AutoCurve::SCurve : AutoCurve::Bend;
        p.bend = kind == Slow ? 3 : kind == Fast ? -3 : kind == SShape ? 4 : 0;
    });
}

void AutomationBar::deletePoints(const std::vector<int>& points)
{
    edit(points.size() > 1 ? tr("Delete the points") : tr("Delete the point"), [&](AutoLane& l) {
        std::vector<AutoPoint> left;
        for (int i = 0; i < int(l.points.size()); ++i)
            if (std::find(points.begin(), points.end(), i) == points.end())
                left.push_back(l.points[size_t(i)]);
        l.points = left;
    });
    m_point = -1;
    emit pointChosen(-1);
    refresh();
}

void AutomationBar::fillMenu(QMenu* menu)
{
    const AutoLane* l = lane();
    const bool point = l && m_point >= 0 && m_point < int(l->points.size());
    if (!autoParams()[size_t(m_param)].isSwitch) {
        QMenu* curves = menu->addMenu(tr("Curve from here on"));
        curves->setEnabled(point && m_point + 1 < int(l->points.size()));
        const QStringList names = kindNames();
        for (int k = 0; k < names.size(); ++k) {
            QAction* a = curves->addAction(names[k]);
            a->setCheckable(true);
            a->setChecked(point && kindOf(l->points[size_t(m_point)]) == k);
            connect(a, &QAction::triggered, this, [this, k]() { setCurve(k); });
        }
    }
    QAction* del = menu->addAction(tr("Delete the point"));
    del->setEnabled(point);
    connect(del, &QAction::triggered, this, &AutomationBar::deleteRequested);
    menu->addSeparator();
    QAction* use = menu->addAction(tr("Use this line"));
    use->setCheckable(true);
    use->setChecked(l && l->on);
    use->setEnabled(l);
    connect(use, &QAction::triggered, m_on, &QToolButton::click);
    QAction* all = menu->addAction(tr("Delete the line"));
    all->setEnabled(l);
    connect(all, &QAction::triggered, m_clear, &QToolButton::click);
}

void AutomationBar::fillList(QMenu* menu)
{
    menu->clear();
    const auto place = m_project->fxPlace();
    const ChainParams p = m_project->fxParams();
    for (int i = 0; i < int(autoParams().size()); ++i)
        if (const AutoLane* l = m_project->lane(place, i)) {
            QAction* a = menu->addAction(autoParamName(i, p) + (l->on ? QString() : QStringLiteral(" (OFF)")));
            a->setCheckable(true);
            a->setChecked(i == m_param);
            connect(a, &QAction::triggered, this, [this, i]() {
                choose(i);
                emit listChosen(m_param);
            });
        }
}

void AutomationBar::refresh()
{
    m_busy = true;
    const auto place = m_project->fxPlace();
    const Sequence& s = m_project->sequence();
    const ChainParams p = m_project->fxParams();
    if (const int now = linkedParam(m_param, p); now != m_param) {
        m_param = now;
        emit paramChosen(m_param);
    }
    const Block* b = place.target == Project::FxTarget::Block ? m_project->blocks().find(place.block) : nullptr;
    m_where->setText(tr("Automation of %1").arg(b ? fontMetrics().elidedText(b->name, Qt::ElideRight, 130)
                                                : s.dual && place.target == Project::FxTarget::Deck ? (s.active == 0 ? tr("deck A") : tr("deck B")) : tr("the master")));
    m_name->setText(autoParamName(m_param, p));
    QPalette colour = m_name->palette();
    colour.setColor(QPalette::WindowText, autoColor());
    m_name->setPalette(colour);
    const AutoLanes* all = m_project->lanesAt(place);
    const int block = place.target == Project::FxTarget::Block ? place.block : 0;
    m_list->setEnabled(all && std::any_of(all->begin(), all->end(), [block](const AutoLane& x) { return x.block == block; }));
    const AutoLane* l = lane();
    if (!l || m_point >= int(l->points.size()))
        m_point = -1;
    const bool sw = autoParams()[size_t(m_param)].isSwitch;
    m_on->setEnabled(l);
    m_on->setChecked(l && l->on);
    m_clear->setEnabled(l);
    m_delete->setEnabled(m_point >= 0);
    m_value->setEnabled(m_point >= 0);
    m_value->setParam(m_param);
    m_value->setValue(m_point >= 0 ? l->points[size_t(m_point)].value : autoParams()[size_t(m_param)].get(p));
    m_curve->setEnabled(m_point >= 0 && !sw && m_point + 1 < int(l->points.size()));
    m_curve->setCurrentIndex(sw ? int(Stepped) : m_point >= 0 ? kindOf(l->points[size_t(m_point)]) : int(Line));
    m_busy = false;
}

} // namespace tc
