// SPDX-License-Identifier: GPL-3.0-only
#include "Decks.h"
#include "WaveformView.h"

#include "Hardware.h"

#include "../app/AppSettings.h"
#include "../app/Theme.h"
#include "../dsp/Automation.h"
#include "../dsp/MeterScale.h"

#include <QElapsedTimer>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QSettings>
#include <QSignalBlocker>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace tc {

SequenceBar::SequenceBar(Project* project, QAction* add, QAction* dual, QAction* master, QAction* automation, QWidget* parent) : QWidget(parent), m_project(project)
{
    auto* lay = new QHBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(4);
    m_tabs = new QTabBar(this);
    m_tabs->setObjectName(QStringLiteral("sequences"));
    m_tabs->setMovable(true);
    m_tabs->setExpanding(false);
    m_tabs->setDrawBase(false);
    m_tabs->setUsesScrollButtons(true);
    m_tabs->setFocusPolicy(Qt::NoFocus);
    m_tabs->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tabs->setToolTip(tr("Sequences: timelines of their own in one project. Double-click to rename, right-click for more, drag to change the order."));
    lay->addWidget(m_tabs, 0);
    const auto button = [this, lay](QAction* a) {
        auto* b = new QToolButton(this);
        b->setDefaultAction(a);
        b->setProperty("kind", QStringLiteral("sequence"));
        b->setFocusPolicy(Qt::NoFocus);
        b->setToolButtonStyle(Qt::ToolButtonTextOnly);
        const QString key = a->shortcut().toString(QKeySequence::NativeText);
        b->setToolTip(a->statusTip() + (key.isEmpty() ? QString() : QStringLiteral("  (%1)").arg(key)));
        lay->addWidget(b);
        return b;
    };
    button(add);
    lay->addStretch(1);
    button(dual);
    m_master = button(master); // only with two decks
    button(automation);
    lay->addWidget(new HelpButton(QStringLiteral("decks"), this));
    connect(m_tabs, &QTabBar::currentChanged, this, [this](int i) {
        if (!m_busy && i >= 0)
            emit chosen(i);
    });
    connect(m_tabs, &QTabBar::tabMoved, this, [this](int from, int to) {
        if (!m_busy)
            QMetaObject::invokeMethod(this, [this, from, to]() { m_project->moveSequence(from, to); }, Qt::QueuedConnection);
    });
    connect(m_tabs, &QTabBar::tabBarDoubleClicked, this, [this](int i) {
        if (i >= 0)
            emit renameRequested(i);
    });
    connect(m_tabs, &QWidget::customContextMenuRequested, this, [this](const QPoint& at) {
        if (const int i = m_tabs->tabAt(at); i >= 0)
            emit menuRequested(i, m_tabs->mapToGlobal(at));
    });
    connect(project, &Project::changed, this, &SequenceBar::rebuild);
    rebuild();
}

void SequenceBar::rebuild()
{
    m_master->setVisible(m_project->sequence().dual);
    m_busy = true;
    const auto& list = m_project->sequences();
    while (m_tabs->count() > int(list.size()))
        m_tabs->removeTab(m_tabs->count() - 1);
    for (int i = 0; i < int(list.size()); ++i) {
        QString name = list[size_t(i)].name.isEmpty() ? tr("Sequence %1").arg(i + 1) : list[size_t(i)].name;
        name.replace(QLatin1Char('&'), QStringLiteral("&&"));
        if (i >= m_tabs->count())
            m_tabs->addTab(name);
        else if (m_tabs->tabText(i) != name)
            m_tabs->setTabText(i, name);
    }
    m_tabs->setCurrentIndex(m_project->currentSequence());
    m_busy = false;
}

// ---------------------------------------------------------------- deck

static constexpr int kHeadWidth = 90; // of the decks and the master
// ---- which effects are at work, for the lamps
static const QColor kFxColor(0x8A, 0x63, 0xF5);

struct FxUse {
    QStringList names;
    bool paused = false; // all of them are off for now ("Effects off")
    const char* state() const { return names.isEmpty() ? "none" : paused ? "paused" : "on"; }
    QString tip() const
    {
        if (names.isEmpty())
            return FxTargetBar::tr("No effects here");
        const QString list = FxTargetBar::tr("Effects at work: %1").arg(names.join(QStringLiteral("、")));
        return paused ? FxTargetBar::tr("Off for now (“Effects off” is pressed): %1").arg(names.join(QStringLiteral("、"))) : list;
    }
};

// `deck`: 0, 1, or the master of two decks
static FxUse fxUse(const Project& project, int deck, bool bypass)
{
    const Sequence& s = project.sequence();
    const bool master = deck == WaveformView::kMaster;
    const auto parts = fxInUse(master ? s.master : s.decks[size_t(deck)].params, master ? s.masterAutom.get() : s.decks[size_t(deck)].autom.get());
    FxUse use;
    use.paused = bypass;
    for (FxPart part : parts) {
        QString name;
        switch (part) {
        case FxPart::Channels:
            name = FxTargetBar::tr("Channels");
            use.paused = false; // these stay on
            break;
        case FxPart::Noise: name = FxTargetBar::tr("Noise reduction"); break;
        case FxPart::Gate: name = FxTargetBar::tr("Gate"); break;
        case FxPart::Eq: name = FxTargetBar::tr("EQ"); break;
        case FxPart::DeEsser: name = FxTargetBar::tr("De-esser"); break;
        case FxPart::Comp: name = FxTargetBar::tr("Compressor"); break;
        case FxPart::Limiter: name = FxTargetBar::tr("Limiter"); break;
        case FxPart::Gain: name = FxTargetBar::tr("Output gain"); break;
        case FxPart::Dither: name = FxTargetBar::tr("Dither removal"); break;
        }
        use.names << name;
    }
    if (bypass && !use.paused) // only the channels are heard
        use.names = QStringList{use.names.first()};
    return use;
}

static QIcon fxDot(const QByteArray& state)
{
    QPixmap pm(24, 24);
    pm.fill(Qt::transparent);
    pm.setDevicePixelRatio(2);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(state == "on" ? QColor(Qt::white) : kFxColor, 1.4));
    p.setBrush(state == "on" ? QBrush(kFxColor) : QBrush(Qt::NoBrush));
    p.drawEllipse(QRectF(1.5, 1.5, 9, 9));
    return QIcon(pm);
}

// Digital peak meter of one deck, L and R: the colours and the ballistics of the big one
class DeckMeter : public QWidget {
public:
    explicit DeckMeter(QWidget* parent) : QWidget(parent)
    {
        setMinimumHeight(22);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
        m_clock.start();
    }
    double reference = AppSettings::vuReferenceDb();
    double peakDb(int c) const { return m_peak[c]; }
    void clear()
    {
        for (int c = 0; c < 2; ++c)
            m_peak[c] = m_hold[c] = -120;
        update();
    }
    void feed(const float* peak) // null: nothing plays
    {
        const qint64 now = m_clock.elapsed();
        const double dt = double(now - m_last) / 1000.0;
        m_last = now;
        bool any = false;
        for (int c = 0; c < 2; ++c) {
            const double was = m_peak[c], held = m_hold[c];
            const double in = peak && peak[c] > 1e-6f ? 20.0 * std::log10(double(peak[c])) : -120.0;
            m_peak[c] = std::max({in, m_peak[c] - 24.0 * dt, -120.0});
            if (in >= m_hold[c]) {
                m_hold[c] = in;
                m_heldAt[c] = now;
            } else if (now - m_heldAt[c] > 1500) {
                m_hold[c] = std::max(m_peak[c], m_hold[c] - 24.0 * dt);
            }
            any = any || was != m_peak[c] || held != m_hold[c];
        }
        if (any)
            update();
    }

protected:
    static double frac(double db) { return meterFrac(db); }
    void paintEvent(QPaintEvent*) override
    {
        const Theme::Colors& c = Theme::colors();
        QPainter p(this);
        const bool number = height() >= 64;
        QFont f = font();
        f.setPointSizeF(8);
        f.setBold(true);
        p.setFont(f);
        const QRect a = rect().adjusted(20, number ? 16 : 3, 0, -3);
        if (number) { // the highest of the last moments
            const double top = std::max(m_hold[0], m_hold[1]);
            p.setPen(top >= 0 ? c.meterRed : c.text);
            p.drawText(QRect(0, 0, width(), 14), Qt::AlignRight | Qt::AlignVCenter,
                       top <= -60 ? QStringLiteral("−∞") : QString::number(top, 'f', 1).replace(QLatin1Char('-'), QChar(0x2212)));
        }
        const auto yOf = [&](double db) { return a.bottom() - int(std::round(frac(std::min(0.0, db)) * a.height())); };
        f.setBold(false);
        f.setPointSizeF(7);
        p.setFont(f);
        int last = -100;
        for (int db : {0, -6, -12, -20, -40}) {
            const int y = std::clamp(yOf(db), 5, height() - 6);
            if (y - last < 11)
                continue;
            last = y;
            p.setPen(db == 0 ? c.meterRed : c.muted);
            p.drawText(QRect(0, y - 6, 17, 12), Qt::AlignRight | Qt::AlignVCenter, QString::number(std::abs(db)));
        }
        const int gap = 3, w = (a.width() - gap) / 2;
        for (int ch = 0; ch < 2; ++ch) {
            const int x = a.left() + ch * (w + gap);
            p.fillRect(QRect(x, a.top(), w, a.height()), c.meterBg);
            for (int y = a.bottom(); y > a.top(); y -= 3) {
                const double v = double(a.bottom() - y) / a.height();
                const double db = meterDb(v);
                const int zone = meterZone(db, reference);
                QColor col = zone == 2 ? c.meterRed : zone == 1 ? c.meterYellow : c.meterGreen;
                if (m_peak[ch] < db)
                    col.setAlpha(Theme::isDark() ? 34 : 48);
                p.fillRect(QRect(x, y - 1, w, 2), col);
            }
            if (m_hold[ch] > -60)
                p.fillRect(QRect(x, yOf(m_hold[ch]) - 1, w, 2), m_hold[ch] > -3 ? c.meterRed : c.text);
        }
    }

private:
    double m_peak[2] = {-120, -120}, m_hold[2] = {-120, -120};
    qint64 m_heldAt[2] = {0, 0}, m_last = 0;
    QElapsedTimer m_clock;
};

void DeckHead::setReference(double db)
{
    m_meter->reference = db;
    m_meter->update();
}

DeckHead::DeckHead(Project* project, int deck, QWidget* parent) : QWidget(parent), m_project(project), m_deck(deck)
{
    auto* lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(2);
    auto* grid = new QGridLayout;
    grid->setSpacing(2);
    lay->addLayout(grid);
    setFixedWidth(kHeadWidth);
    const auto button = [this](const QString& text, const char* kind, const QString& tip) {
        auto* b = new QToolButton(this);
        b->setText(text);
        b->setCheckable(true);
        b->setProperty("kind", QString::fromLatin1(kind));
        b->setFocusPolicy(Qt::NoFocus);
        b->setToolTip(tip);
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        return b;
    };
    const bool master = deck == WaveformView::kMaster;
    const QString letter = master ? tr("Master") : deck == 0 ? QStringLiteral("A") : QStringLiteral("B");
    m_name = button(letter, master ? "masterName" : "deckName", master ? tr("The mix of both decks: click to show its effects below") : tr("Deck %1: click to edit it and to show its effects below").arg(letter));
    m_mute = button(QStringLiteral("M"), "deckMute", tr("Mute: this deck is not heard and not exported"));
    m_solo = button(QStringLiteral("S"), "deckSolo", tr("Solo: only this deck is heard and exported"));
    m_tap = button(QString(), "deckTap", tr("What the meter of this deck shows. PRE: the level before the effects, POST: after them (of the blocks and of the deck). Click to switch."));
    m_fx = button(QStringLiteral("FX"), "deckFx", QString());
    m_fx->setCheckable(false);
    m_name->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_name->setFixedWidth(master ? kHeadWidth : 34);
    grid->setColumnStretch(1, 1);
    grid->addWidget(m_name, 0, 0, 1, master ? 2 : 1);
    if (!master)
        grid->addWidget(m_tap, 0, 1);
    m_mute->setVisible(!master);
    m_solo->setVisible(!master);
    if (master)
        m_tap->setToolTip(tr("What this meter shows. PRE: the mix as it reaches the master, POST: after the effects of the master. Click to switch."));
    auto* row = new QHBoxLayout;
    row->setSpacing(2);
    if (master) {
        row->addWidget(m_tap, 5);
        row->addWidget(m_fx, 3);
    } else {
        row->addWidget(m_mute, 1);
        row->addWidget(m_solo, 1);
        row->addWidget(m_fx, 1);
    }
    grid->addLayout(row, 1, 0, 1, 2);
    m_meter = new DeckMeter(this);
    m_meter->setFixedWidth(kHeadWidth);
    lay->addWidget(m_meter, 1);
    m_post = QSettings().value(QStringLiteral("deckMeter/post%1").arg(deck), true).toBool();
    showTap();
    connect(m_tap, &QToolButton::clicked, this, [this]() {
        m_post = !m_post;
        QSettings().setValue(QStringLiteral("deckMeter/post%1").arg(m_deck), m_post);
        showTap();
        m_meter->clear();
    });
    connect(m_name, &QToolButton::clicked, this, [this]() {
        emit chosen();
        refresh();
    });
    connect(m_fx, &QToolButton::clicked, this, [this]() {
        emit chosen();
        refresh();
    });
    connect(m_mute, &QToolButton::clicked, this, [this]() { toggle(&DeckState::mute, tr("Mute the deck")); });
    connect(m_solo, &QToolButton::clicked, this, [this]() { toggle(&DeckState::solo, tr("Solo the deck")); });
    connect(project, &Project::changed, this, &DeckHead::refresh);
    connect(project, &Project::fxPlaceChanged, this, &DeckHead::refresh);
    refresh();
}

void DeckHead::toggle(bool DeckState::*what, const QString& text)
{
    Sequence s = m_project->sequence();
    DeckState& d = s.decks[size_t(m_deck)];
    d.*what = !(d.*what);
    m_project->applySequence(text, std::move(s));
}

void DeckHead::showTap()
{
    m_tap->setText(m_post ? tr("POST") : tr("PRE"));
    m_tap->setChecked(!m_post);
}

void DeckHead::feed(const float (&peaks)[2][2]) { m_meter->feed(peaks[m_post ? 1 : 0]); }
void DeckHead::idle() { m_meter->feed(nullptr); }
double DeckHead::shownDb(int channel) const { return m_meter->peakDb(channel); }

void DeckHead::setBypass(bool on)
{
    m_bypass = on;
    refresh();
}

void DeckHead::refresh()
{
    const Sequence& s = m_project->sequence();
    const FxUse use = fxUse(*m_project, m_deck, m_bypass);
    if (m_fx->property("fx").toByteArray() != use.state())
        Theme::setStyleProperty(m_fx, "fx", QByteArray(use.state()));
    m_fx->setToolTip(use.tip() + QLatin1Char('\n') + tr("Click to show the settings below"));
    const bool master = m_project->fxPlace().target == Project::FxTarget::Master && s.dual;
    if (m_deck == WaveformView::kMaster) {
        m_name->setChecked(master);
        return;
    }
    m_name->setChecked(!master && s.active == m_deck);
    m_mute->setChecked(s.decks[size_t(m_deck)].mute);
    m_solo->setChecked(s.decks[size_t(m_deck)].solo);
}

// ---------------------------------------------------------------- whose effects

FxTargetBar::FxTargetBar(Project* project, QWidget* parent) : QWidget(parent), m_project(project)
{
    auto* lay = new QHBoxLayout(this);
    lay->setContentsMargins(4, 0, 4, 2);
    lay->setSpacing(4);
    lay->addWidget(Theme::makeLabel(tr("Effects of"), "muted", this));
    const auto button = [this, lay](const QString& text, const QString& tip) {
        auto* b = new QToolButton(this);
        b->setText(text);
        b->setCheckable(true);
        b->setProperty("kind", QStringLiteral("target"));
        b->setFocusPolicy(Qt::NoFocus);
        b->setToolTip(tip);
        lay->addWidget(b);
        return b;
    };
    m_block = button(QString(), tr("The effects of the chosen block alone. Click a block in the waveform or in the Blocks list."));
    m_deck[0] = button(tr("Deck A"), tr("The effects of everything on this deck"));
    m_deck[1] = button(tr("Deck B"), tr("The effects of everything on this deck"));
    m_master = button(tr("Master"), tr("The effects of the whole mix, the last before the output"));
    lay->addStretch(1);
    m_clear = new QToolButton(this);
    m_clear->setProperty("kind", QStringLiteral("target"));
    m_clear->setText(tr("Take off the block's effects"));
    m_clear->setFocusPolicy(Qt::NoFocus);
    lay->addWidget(m_clear);
    for (int k = 0; k < 2; ++k)
        connect(m_deck[k], &QToolButton::clicked, this, [this, k]() {
            emit deckChosen(k);
            refresh();
        });
    connect(m_master, &QToolButton::clicked, this, [this]() {
        m_project->setFxPlace({Project::FxTarget::Master, 0});
        refresh();
    });
    connect(m_block, &QToolButton::clicked, this, [this]() {
        const int id = m_project->fxBlock();
        if (id)
            m_project->setFxPlace({Project::FxTarget::Block, id});
        else
            emit message(tr("Choose a block first: click it in the waveform or in the Blocks list."));
        refresh();
    });
    connect(m_clear, &QToolButton::clicked, this, [this]() { m_project->clearBlockFx(); });
    connect(project, &Project::changed, this, &FxTargetBar::refresh);
    connect(project, &Project::fxPlaceChanged, this, &FxTargetBar::refresh);
    refresh();
}

void FxTargetBar::setBypass(bool on)
{
    m_bypass = on;
    refresh();
}

void FxTargetBar::refresh()
{
    const Sequence& s = m_project->sequence();
    // A dot on the buttons of those with effects
    const auto lamp = [](QToolButton* b, const QString& what, const FxUse& use) {
        const QByteArray state = use.state();
        if (b->property("fx").toByteArray() != state) {
            b->setProperty("fx", state);
            b->setIcon(state == "none" ? QIcon() : fxDot(state));
            b->setIconSize({12, 12});
            b->setToolButtonStyle(state == "none" ? Qt::ToolButtonTextOnly : Qt::ToolButtonTextBesideIcon);
        }
        b->setToolTip(what + QLatin1Char('\n') + use.tip());
    };
    for (int k = 0; k < 2; ++k)
        lamp(m_deck[k], tr("The effects of everything on this deck"), fxUse(*m_project, k, m_bypass));
    lamp(m_master, tr("The effects of the whole mix, the last before the output"), fxUse(*m_project, s.dual ? int(WaveformView::kMaster) : s.active, m_bypass));
    const auto place = m_project->fxPlace();
    for (int k = 0; k < 2; ++k) {
        m_deck[k]->setVisible(s.dual);
        m_deck[k]->setChecked(place.target == Project::FxTarget::Deck && s.active == k);
    }
    m_master->setChecked(place.target == Project::FxTarget::Master || (!s.dual && place.target == Project::FxTarget::Deck));
    const Block* b = m_project->blocks().find(m_project->fxBlock());
    const bool block = place.target == Project::FxTarget::Block;
    const int more = int(m_project->fxBlocks().size()) - 1;
    QString name = b ? fontMetrics().elidedText(b->name, Qt::ElideRight, 220) : tr("none chosen");
    name.replace(QLatin1Char('&'), QStringLiteral("&&"));
    m_block->setText(tr("Block: %1").arg(name) + (b && more > 0 ? tr(" and %1 more").arg(more) : QString()));
    m_block->setChecked(block);
    m_clear->setVisible(block);
    m_clear->setEnabled(b && b->fx);
}

} // namespace tc
