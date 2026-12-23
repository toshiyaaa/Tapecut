// SPDX-License-Identifier: GPL-3.0-only
#include "EffectsPanel.h"

#include "../app/Icons.h"
#include "../app/Theme.h"
#include "../dsp/Chain.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QMessageBox>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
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

QString hzText(double v)
{
    return v >= 1000 ? QStringLiteral("%1 kHz").arg(v / 1000.0, 0, 'f', 1) : QStringLiteral("%1 Hz").arg(v, 0, 'f', v < 10 ? 1 : 0);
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
    m_tabs->addTab(buildDeEsser(), tr("De-esser"));
    m_tabs->addTab(buildComp(), tr("Compressor"));
    m_tabs->addTab(buildOutput(), tr("Limiter / output"));
    for (int i = 0; i < m_tabs->count(); ++i)
        m_tabs->setTabToolTip(i, QStringLiteral("Alt+%1").arg(i + 1));
    m_tabs->setCornerWidget(buildPresetBar(), Qt::TopRightCorner);
    lay->addWidget(m_tabs);
    connect(project, &Project::changed, this, &EffectsPanel::refresh);
    refresh();
}

void EffectsPanel::showTab(int index) { m_tabs->setCurrentIndex(index); }

// ---------------------------------------------------------------- presets

namespace {

const QString kPresetExt = QStringLiteral(".tcpreset");

QString presetPath(const QString& name)
{
    return QDir(EffectsPanel::presetFolder()).filePath(name + kPresetExt);
}

bool validPresetName(const QString& name)
{
    static const QString bad = QStringLiteral("\\/:*?\"<>|");
    if (name.trimmed().isEmpty() || name.size() > 80 || name.endsWith(QLatin1Char('.')))
        return false;
    for (QChar c : name)
        if (bad.contains(c) || c.unicode() < 32)
            return false;
    return true;
}

bool writePreset(const QString& path, const QString& name, ChainParams p, bool withNoise, QString* error)
{
    if (!withNoise) {
        p.nrProfile.clear();
        p.nrFftSize = 0;
    }
    QJsonObject root;
    root[u"app"] = QStringLiteral("Tapecut");
    root[u"kind"] = QStringLiteral("effects preset");
    root[u"version"] = 1;
    root[u"name"] = name;
    root[u"effects"] = chainParamsToJson(p);
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        *error = f.errorString();
        return false;
    }
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!f.commit()) {
        *error = f.errorString();
        return false;
    }
    return true;
}

bool readPreset(const QString& path, ChainParams* p, QString* name)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    if (root.value(u"app").toString() != u"Tapecut" || !root.value(u"effects").isObject())
        return false;
    *p = chainParamsFromJson(root.value(u"effects").toObject());
    if (name)
        *name = root.value(u"name").toString(QFileInfo(path).completeBaseName());
    return true;
}

} // namespace

QString EffectsPanel::presetFolder()
{
    const QString dir = QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath(QStringLiteral("presets"));
    QDir().mkpath(dir);
    return dir;
}

QStringList EffectsPanel::presetNames()
{
    QStringList names;
    for (const QFileInfo& fi : QDir(presetFolder()).entryInfoList({QStringLiteral("*") + kPresetExt}, QDir::Files, QDir::Name | QDir::IgnoreCase))
        names << fi.completeBaseName();
    return names;
}

QWidget* EffectsPanel::buildPresetBar()
{
    auto* w = new QWidget(this);
    auto* l = new QHBoxLayout(w);
    l->setContentsMargins(4, 0, 2, 2);
    l->setSpacing(3);
    l->addWidget(Theme::makeLabel(tr("Preset"), "muted", w));
    m_preset = new QComboBox(w);
    m_preset->setMinimumWidth(170);
    m_preset->setToolTip(tr("Choose a preset to use its effect settings. The audio is not changed; "
                            "the settings apply to the whole program and can be undone (Ctrl+Z)."));
    l->addWidget(m_preset);
    auto* save = new QToolButton(w);
    save->setText(tr("Save…"));
    save->setToolTip(tr("Keep the current effect settings as a preset"));
    save->setFocusPolicy(Qt::NoFocus);
    l->addWidget(save);
    m_presetMore = new QToolButton(w);
    m_presetMore->setText(QStringLiteral("…"));
    m_presetMore->setToolTip(tr("Rename, delete, share presets"));
    m_presetMore->setFocusPolicy(Qt::NoFocus);
    l->addWidget(m_presetMore);
    l->addWidget(new HelpButton(QStringLiteral("presets"), w));
    rebuildPresetList();
    connect(m_preset, &QComboBox::activated, this, [this](int i) {
        if (i > 0)
            loadPreset(m_preset->itemText(i));
    });
    connect(save, &QToolButton::clicked, this, &EffectsPanel::savePresetDialog);
    connect(m_presetMore, &QToolButton::clicked, this, &EffectsPanel::presetMenu);
    return w;
}

void EffectsPanel::rebuildPresetList(const QString& select)
{
    const QSignalBlocker block(m_preset);
    m_preset->clear();
    const QStringList names = presetNames();
    m_preset->addItem(names.isEmpty() ? tr("(no presets yet)") : tr("Choose a preset…"));
    m_preset->addItems(names);
    const int i = m_preset->findText(select);
    m_preset->setCurrentIndex(i > 0 ? i : 0);
}

bool EffectsPanel::loadPreset(const QString& name)
{
    ChainParams p;
    if (!readPreset(presetPath(name), &p, nullptr)) {
        QMessageBox::warning(this, tr("Preset"), tr("The preset “%1” could not be read.").arg(name));
        rebuildPresetList();
        return false;
    }
    // A learned noise is used only when the preset has one for this sample rate; otherwise the
    // project keeps its own.
    const ChainParams& cur = m_project->params();
    const int n = nrFftSizeFor(m_project->rate());
    const bool presetNoise = p.nrFftSize == n && int(p.nrProfile.size()) == n / 2 + 1;
    if (!presetNoise) {
        p.nrProfile = cur.nrProfile;
        p.nrFftSize = cur.nrFftSize;
    }
    m_project->applyParams(tr("Preset “%1”").arg(name), p);
    rebuildPresetList(name);
    QString note = tr("Preset “%1” is in use.").arg(name);
    if (p.nrOn && p.nrProfile.empty())
        note += QLatin1Char(' ') + tr("Noise reduction needs the noise of this recording: select a part with only noise and press “Learn from selection”.");
    emit message(note);
    return true;
}

void EffectsPanel::savePresetDialog()
{
    QDialog d(this);
    d.setWindowTitle(tr("Save preset"));
    auto* form = new QFormLayout(&d);
    auto* name = new QComboBox(&d);
    name->setEditable(true);
    name->addItems(presetNames());
    name->setCurrentText(m_preset->currentIndex() > 0 ? m_preset->currentText() : QString());
    name->setMinimumWidth(280);
    form->addRow(tr("Name"), name);
    const ChainParams& cur = m_project->params();
    auto* noise = new QCheckBox(tr("Include the learned noise (for recordings made in the same place with the same microphones)"), &d);
    noise->setEnabled(!cur.nrProfile.empty());
    form->addRow(QString(), noise);
    auto* note = Theme::makeLabel(tr("Everything on the effect tabs is kept: channels, noise reduction, gate, EQ, compressor, master gain and limiter."),
                                  "muted", &d);
    note->setWordWrap(true);
    form->addRow(note);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &d);
    form->addRow(box);
    connect(box, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    for (;;) {
        if (d.exec() != QDialog::Accepted)
            return;
        const QString n = name->currentText().trimmed();
        if (!validPresetName(n)) {
            QMessageBox::warning(this, tr("Save preset"), tr("Use a name without \\ / : * ? \" < > |."));
            continue;
        }
        if (QFileInfo::exists(presetPath(n)) &&
            QMessageBox::question(this, tr("Save preset"), tr("A preset “%1” is already there. Replace it?").arg(n)) != QMessageBox::Yes)
            continue;
        QString err;
        if (!writePreset(presetPath(n), n, cur, noise->isChecked(), &err)) {
            QMessageBox::warning(this, tr("Save preset"), tr("The preset could not be saved: %1").arg(err));
            return;
        }
        rebuildPresetList(n);
        emit message(tr("Saved the preset “%1”.").arg(n));
        return;
    }
}

void EffectsPanel::presetMenu()
{
    QMenu menu(this);
    const QString current = m_preset->currentIndex() > 0 ? m_preset->currentText() : QString();
    const bool has = !current.isEmpty();
    QAction* ren = menu.addAction(has ? tr("Rename “%1”…").arg(current) : tr("Rename the preset…"));
    QAction* del = menu.addAction(has ? tr("Delete “%1”…").arg(current) : tr("Delete the preset…"));
    QAction* exp = menu.addAction(has ? tr("Save “%1” as a file…").arg(current) : tr("Save the preset as a file…"));
    for (QAction* a : {ren, del, exp})
        a->setEnabled(has);
    menu.addSeparator();
    QAction* imp = menu.addAction(tr("Add a preset from a file…"));
    QAction* folder = menu.addAction(tr("Open the presets folder"));
    QAction* chosen = menu.exec(m_presetMore->mapToGlobal(QPoint(0, m_presetMore->height())));
    if (!chosen)
        return;
    const QString filter = tr("Tapecut presets (*%1)").arg(kPresetExt);
    if (chosen == ren) {
        bool ok = false;
        const QString n = QInputDialog::getText(this, tr("Rename preset"), tr("New name:"), QLineEdit::Normal, current, &ok).trimmed();
        if (!ok || n == current)
            return;
        if (!validPresetName(n) || QFileInfo::exists(presetPath(n))) {
            QMessageBox::warning(this, tr("Rename preset"), tr("This name cannot be used, or a preset with this name is already there."));
            return;
        }
        ChainParams p;
        QString err;
        if (readPreset(presetPath(current), &p, nullptr) && writePreset(presetPath(n), n, p, !p.nrProfile.empty(), &err))
            QFile::remove(presetPath(current));
        rebuildPresetList(n);
    } else if (chosen == del) {
        if (QMessageBox::question(this, tr("Delete preset"), tr("Delete the preset “%1”?").arg(current)) == QMessageBox::Yes)
            QFile::remove(presetPath(current));
        rebuildPresetList();
    } else if (chosen == exp) {
        const QString to = QFileDialog::getSaveFileName(this, tr("Save preset as a file"),
                                                        QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).filePath(current + kPresetExt),
                                                        filter);
        if (to.isEmpty())
            return;
        QFile::remove(to);
        if (!QFile::copy(presetPath(current), to))
            QMessageBox::warning(this, tr("Preset"), tr("The file could not be written."));
    } else if (chosen == imp) {
        const QString from = QFileDialog::getOpenFileName(this, tr("Add a preset from a file"), QString(), filter);
        if (from.isEmpty())
            return;
        ChainParams p;
        QString n;
        if (!readPreset(from, &p, &n)) {
            QMessageBox::warning(this, tr("Preset"), tr("This is not a Tapecut preset."));
            return;
        }
        if (!validPresetName(n))
            n = QFileInfo(from).completeBaseName();
        if (QFileInfo::exists(presetPath(n)) &&
            QMessageBox::question(this, tr("Preset"), tr("A preset “%1” is already there. Replace it?").arg(n)) != QMessageBox::Yes)
            return;
        QString err;
        if (!writePreset(presetPath(n), n, p, !p.nrProfile.empty(), &err))
            QMessageBox::warning(this, tr("Preset"), tr("The preset could not be saved: %1").arg(err));
        rebuildPresetList(n);
    } else if (chosen == folder) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(presetFolder()));
    }
}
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
                                : tr("2CH: L and R are each heard where their pan points (usually L left, R right). The buttons turn a channel's polarity around."));
    const bool learned = p.nrFftSize == nrFftSizeFor(m_project->rate()) && !p.nrProfile.empty();
    m_nrState->setText(learned ? tr("Noise profile: learned")
                               : tr("Noise profile: not learned yet. Select a part with only noise and press “Learn from selection”, or use “Find automatically”."));
    Theme::setStyleProperty(m_nrState, "role", learned ? QStringLiteral("muted") : QStringLiteral("warn"));
    m_nrOn->setEnabled(learned);
    m_refreshing = false;
}

void EffectsPanel::setDcState(const QString& text) { m_dcState->setText(text); }

void EffectsPanel::setGainReduction(float gateDb, float compDb, float limDb, bool playing, float deEssDb, bool ditherSilent)
{
    const ChainParams& p = m_project->params();
    const bool gate = playing && p.gateOn;
    m_gateOpen->setLit(gate && gateDb < 1.0f);
    m_gateClosed->setLit(gate && gateDb >= 1.0f);
    m_gateAtten->setValue(gate ? gateDb : 0.0);
    m_compGr->setReduction(playing && p.compOn ? compDb : 0.0);
    m_limGr->setValue(playing && p.limOn ? limDb : 0.0);
    m_deGr->setReduction(playing && p.deOn ? deEssDb : 0.0);
    m_drLamp->setLit(playing && p.drOn && ditherSilent);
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

    // Level of each channel, to even out L and R
    plate->body()->addWidget(plateDivider(plate));
    auto* trimL = knob(plate, tr("L level"), -12, 12, 0, Knob::Scale::Linear, 1, QStringLiteral("dB"), tr("Level of L"), 160, &ChainParams::trimLDb);
    auto* trimR = knob(plate, tr("R level"), -12, 12, 0, Knob::Scale::Linear, 1, QStringLiteral("dB"), tr("Level of R"), 161, &ChainParams::trimRDb);
    for (Knob* k : {trimL, trimR}) {
        k->setBipolar(true);
        k->setToolTip(tr("Raises or lowers this channel alone, to even out L and R (Shift: fine, double-click: 0 dB)"));
    }
    // Pan of each, under its level: not linked
    auto* panL = knob(plate, tr("L pan"), -100, 100, -100, Knob::Scale::Linear, 0, QString(), tr("Pan of L"), 162, &ChainParams::panL);
    auto* panR = knob(plate, tr("R pan"), -100, 100, 100, Knob::Scale::Linear, 0, QString(), tr("Pan of R"), 163, &ChainParams::panR);
    for (Knob* k : {panL, panR}) {
        k->setBipolar(true);
        k->setFormat([](double v) {
            const int n = int(std::lround(v));
            return n == 0 ? QStringLiteral("C") : n < 0 ? QStringLiteral("L%1").arg(-n) : QStringLiteral("R%1").arg(n);
        });
        k->setToolTip(tr("Where this channel is heard, on its own: L100 left, C centre, R100 right. "
                         "Double-click: back to its own side. Right-click: type −100 to 100. In 1CH both are in the centre."));
    }
    auto* levels = new QGridLayout;
    levels->setSpacing(4);
    levels->addWidget(trimL, 0, 0);
    levels->addWidget(trimR, 0, 1);
    levels->addWidget(panL, 1, 0);
    levels->addWidget(panR, 1, 1);
    plate->body()->addLayout(levels);
    m_refreshers.push_back([this, panL, panR]() { // the 2CH settings are kept and come back with 2CH
        const bool stereo = m_project->params().outChannels == 2;
        for (Knob* k : {panL, panR}) {
            k->setEnabled(stereo);
            if (!stereo)
                k->setValue(0);
        }
    });

    // DC notch: first in the chain, before the channel stage
    auto* dc = new Faceplate(tr("DC notch"), w);
    dc->header()->addWidget(power(dc, tr("ON"), tr("DC notch on/off"), &ChainParams::dcOn));
    dc->header()->addWidget(new HelpButton(QStringLiteral("channels"), dc));
    auto* dcFreq = knob(dc, tr("Frequency"), 1, 20, 5, Knob::Scale::Log, 1, QStringLiteral("Hz"), tr("DC notch frequency"), 150, &ChainParams::dcHz);
    dcFreq->setFormat(hzText);
    dc->body()->addWidget(dcFreq);
    dc->body()->addWidget(plateDivider(dc));
    auto* dcCol = new QVBoxLayout;
    dcCol->setSpacing(6);
    auto* measure = new QPushButton(tr("Measure the DC offset"), dc);
    measure->setToolTip(tr("Measures the offset of the selection (or of the whole program) before the effects."));
    dcCol->addWidget(measure, 0, Qt::AlignLeft);
    m_dcState = Theme::makeLabel(QString(), "muted", dc);
    m_dcState->setWordWrap(true);
    m_dcState->setMinimumWidth(190);
    dcCol->addWidget(m_dcState);
    dcCol->addStretch();
    dc->body()->addLayout(dcCol, 1);
    connect(measure, &QPushButton::clicked, this, &EffectsPanel::dcMeasureRequested);

    auto* plates = new QHBoxLayout;
    plates->setSpacing(8);
    plates->addWidget(plate, 3);
    plates->addWidget(dc, 2);
    lay->addLayout(plates);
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

QWidget* EffectsPanel::buildDeEsser()
{
    QWidget* w;
    QVBoxLayout* lay;
    QWidget* pg = page(this, &w, &lay);
    auto* plate = new Faceplate(tr("De-esser"), w);
    plate->header()->addWidget(power(plate, tr("ON"), tr("De-esser on/off"), &ChainParams::deOn));
    auto* listen = power(plate, tr("LISTEN"), tr("De-esser: listen to the band"), &ChainParams::deListen);
    listen->setLampColor(QColor(0xFF, 0xB0, 0x20));
    listen->setToolTip(tr("Hear only the band the de-esser works on, to find the frequency of the “s” sounds"));
    plate->header()->addWidget(listen);
    plate->header()->addWidget(new HelpButton(QStringLiteral("deesser"), plate));
    auto* b = plate->body();
    auto* freq = knob(plate, tr("Frequency"), 2000, 12000, 6000, Knob::Scale::Log, 0, QStringLiteral("Hz"), tr("De-esser frequency"), 160, &ChainParams::deFreqHz);
    freq->setFormat(hzText);
    b->addWidget(freq);
    b->addWidget(knob(plate, tr("Threshold"), -60, 0, -30, Knob::Scale::Linear, 1, QStringLiteral("dB"), tr("De-esser threshold"), 161, &ChainParams::deThresholdDb));
    b->addWidget(knob(plate, tr("RANGE"), 0, 24, 8, Knob::Scale::Linear, 1, QStringLiteral("dB"), tr("De-esser range"), 162, &ChainParams::deRangeDb));
    b->addWidget(plateDivider(plate));
    m_deGr = new NeedleMeter(NeedleMeter::Kind::GainReduction, QString(), plate);
    m_deGr->setMinimumSize(200, 116);
    m_deGr->setMaximumWidth(260);
    b->addWidget(m_deGr, 1);
    b->addStretch();
    lay->addWidget(plate);
    lay->addWidget(note(tr("Lowers only the high band (from the frequency up) while the “s”, “sh” and “ts” sounds are loud; "
                           "the rest of the voice stays as it is. Turn on LISTEN to hear the band and find the frequency "
                           "(about 5–8 kHz for most voices), then lower the threshold until the “s” sounds soften."), w));
    lay->addStretch();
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

    // Dither removal: last in the chain
    auto* dr = new Faceplate(tr("Dither removal"), w);
    dr->header()->addWidget(power(dr, tr("ON"), tr("Dither removal on/off"), &ChainParams::drOn));
    dr->header()->addWidget(new HelpButton(QStringLiteral("limiter"), dr));
    dr->body()->addWidget(knob(dr, tr("Threshold"), -120, -50, -84, Knob::Scale::Linear, 0, QStringLiteral("dBFS"),
                               tr("Dither removal threshold"), 170, &ChainParams::drThresholdDb));
    dr->body()->addWidget(plateDivider(dr));
    auto* drCol = new QVBoxLayout;
    drCol->addStretch();
    m_drLamp = new Lamp(tr("SILENCE"), QColor(0x4A, 0xB0, 0xFF), dr);
    m_drLamp->setToolTip(tr("Lit while the output is made true digital silence"));
    drCol->addWidget(m_drLamp, 0, Qt::AlignHCenter);
    drCol->addStretch();
    dr->body()->addLayout(drCol);
    dr->body()->addStretch();

    auto* plates = new QHBoxLayout;
    plates->setSpacing(8);
    plates->addWidget(plate, 3);
    plates->addWidget(dr, 2);
    lay->addLayout(plates);
    lay->addWidget(note(tr("The limiter looks 1.5 ms ahead, so peaks never go above the ceiling. The master gain is applied before it. "
                           "Dither removal comes last: where only dither or the last bits of noise remain, the output becomes true digital "
                           "silence (and export adds no dither there)."), w));
    lay->addStretch();
    return pg;
}

} // namespace tc
