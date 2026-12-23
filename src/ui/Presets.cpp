// SPDX-License-Identifier: GPL-3.0-only
#include "Presets.h"

#include "../app/Theme.h"
#include "Hardware.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QRadioButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace tc {

namespace {

bool validName(const QString& name)
{
    static const QString bad = QStringLiteral("\\/:*?\"<>|");
    if (name.trimmed().isEmpty() || name.size() > 80 || name.endsWith(QLatin1Char('.')))
        return false;
    for (QChar c : name)
        if (bad.contains(c) || c.unicode() < 32)
            return false;
    return true;
}

QString pathOf(const PresetKind& kind, const QString& name) { return QDir(presetFolder(kind)).filePath(name + kind.extension); }

bool writeFile(const PresetKind& kind, const QString& path, const QString& name, const QJsonObject& settings, QString* error)
{
    QJsonObject root;
    root[u"app"] = QStringLiteral("Tapecut");
    root[u"kind"] = kind.key + QStringLiteral(" preset");
    root[u"version"] = 1;
    root[u"name"] = name;
    root[kind.key] = settings;
    QSaveFile f(path);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        if (f.commit())
            return true;
    }
    if (error)
        *error = f.errorString();
    return false;
}

QJsonObject readFile(const PresetKind& kind, const QString& path, QString* name = nullptr)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    if (root.value(u"app").toString() != u"Tapecut")
        return {};
    if (name)
        *name = root.value(u"name").toString(QFileInfo(path).completeBaseName());
    return root.value(kind.key).toObject();
}

} // namespace

const PresetKind& effectPresets()
{
    static const PresetKind k{QStringLiteral("effects"), QStringLiteral("presets"), QStringLiteral(".tcpreset")};
    return k;
}

const PresetKind& restorePresets()
{
    static const PresetKind k{QStringLiteral("restore"), QStringLiteral("restore-presets"), QStringLiteral(".tcrestore")};
    return k;
}

QString presetFolder(const PresetKind& kind)
{
    const QString dir = QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath(kind.folder);
    QDir().mkpath(dir);
    return dir;
}

QStringList presetNames(const PresetKind& kind, PresetPlace place, const Project* project)
{
    if (place == PresetPlace::Project)
        return project ? project->presets(kind.key).keys() : QStringList();
    QStringList names;
    for (const QFileInfo& fi : QDir(presetFolder(kind)).entryInfoList({QStringLiteral("*") + kind.extension}, QDir::Files, QDir::Name | QDir::IgnoreCase))
        names << fi.completeBaseName();
    return names;
}

QJsonObject readPreset(const PresetKind& kind, PresetPlace place, Project* project, const QString& name)
{
    if (place == PresetPlace::Project)
        return project ? project->presets(kind.key).value(name).toObject() : QJsonObject();
    return readFile(kind, pathOf(kind, name));
}

bool writePreset(const PresetKind& kind, PresetPlace place, Project* project, const QString& name, const QJsonObject& settings, QString* error)
{
    if (place == PresetPlace::App)
        return writeFile(kind, pathOf(kind, name), name, settings, error);
    if (!project)
        return false;
    QJsonObject all = project->presets(kind.key);
    all[name] = settings;
    project->setPresets(kind.key, all);
    return true;
}

bool removePreset(const PresetKind& kind, PresetPlace place, Project* project, const QString& name)
{
    if (place == PresetPlace::App)
        return QFile::remove(pathOf(kind, name));
    if (!project)
        return false;
    QJsonObject all = project->presets(kind.key);
    all.remove(name);
    project->setPresets(kind.key, all);
    return true;
}

// ---------------------------------------------------------------- the bar

PresetBar::PresetBar(const PresetKind& kind, Project* project, QWidget* parent) : QWidget(parent), m_kind(kind), m_project(project)
{
    auto* l = new QHBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(3);
    l->addWidget(Theme::makeLabel(tr("Preset"), "muted", this));
    m_list = new QComboBox(this);
    m_list->setMinimumWidth(138);
    m_list->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon); // room for the tabs beside it
    m_list->setMinimumContentsLength(10);
    l->addWidget(m_list, 1);
    auto* save = new QToolButton(this);
    save->setText(tr("Save"));
    save->setToolTip(tr("Keep the current settings as a preset"));
    m_more = new QToolButton(this);
    m_more->setText(tr("Manage"));
    m_more->setToolTip(tr("Rename, delete, copy and share presets"));
    for (QToolButton* b : {save, m_more}) {
        b->setFocusPolicy(Qt::NoFocus);
        l->addWidget(b);
    }
    l->addWidget(new HelpButton(QStringLiteral("presets"), this));
    connect(m_list, &QComboBox::activated, this, [this](int i) {
        if (const QString name = m_list->itemData(i).toString(); !name.isEmpty())
            load(name, PresetPlace(m_list->itemData(i, Qt::UserRole + 1).toInt()));
    });
    connect(save, &QToolButton::clicked, this, &PresetBar::saveDialog);
    connect(m_more, &QToolButton::clicked, this, &PresetBar::manage);
    connect(project, &Project::extrasChanged, this, [this]() {
        rebuild(m_list->currentData().toString(), PresetPlace(m_list->currentData(Qt::UserRole + 1).toInt()));
    });
    rebuild();
}

void PresetBar::setOption(const QString& text, const std::function<bool()>& available, const std::function<QJsonObject(QJsonObject)>& without)
{
    m_option = text;
    m_optionAvailable = available;
    m_without = without;
}

void PresetBar::setListTip(const QString& tip) { m_list->setToolTip(tip); }

void PresetBar::rebuild(const QString& select, PresetPlace place)
{
    const QSignalBlocker block(m_list);
    m_list->clear();
    m_list->addItem(QString());
    int chosen = 0;
    for (PresetPlace p : {PresetPlace::App, PresetPlace::Project}) {
        const QStringList names = presetNames(m_kind, p, m_project);
        if (names.isEmpty())
            continue;
        m_list->addItem(p == PresetPlace::App ? tr("— Application —") : tr("— This project —"));
        static_cast<QStandardItemModel*>(m_list->model())->item(m_list->count() - 1)->setEnabled(false);
        for (const QString& n : names) {
            m_list->addItem(n, n);
            m_list->setItemData(m_list->count() - 1, int(p), Qt::UserRole + 1);
            if (n == select && p == place)
                chosen = m_list->count() - 1;
        }
    }
    m_list->setItemText(0, m_list->count() == 1 ? tr("(no presets yet)") : tr("Choose a preset"));
    m_list->setCurrentIndex(chosen);
    int widest = 0; // whole names in the open list
    for (int i = 0; i < m_list->count(); ++i)
        widest = std::max(widest, m_list->fontMetrics().horizontalAdvance(m_list->itemText(i)));
    m_list->view()->setMinimumWidth(widest + 40);
}

bool PresetBar::load(const QString& name, PresetPlace place)
{
    const QJsonObject settings = readPreset(m_kind, place, m_project, name);
    if (settings.isEmpty()) {
        QMessageBox::warning(this, tr("Preset"), tr("The preset “%1” could not be read.").arg(name));
        rebuild();
        return false;
    }
    use(name, settings);
    rebuild(name, place);
    return true;
}

void PresetBar::fillMenu(QMenu* menu)
{
    menu->clear();
    for (PresetPlace p : {PresetPlace::App, PresetPlace::Project}) {
        const QStringList names = presetNames(m_kind, p, m_project);
        if (names.isEmpty())
            continue;
        menu->addAction(p == PresetPlace::App ? tr("— Application —") : tr("— This project —"))->setEnabled(false);
        for (const QString& n : names)
            connect(menu->addAction(n), &QAction::triggered, this, [this, n, p]() { load(n, p); });
    }
    if (menu->isEmpty())
        menu->addAction(tr("(no presets yet)"))->setEnabled(false);
}

void PresetBar::saveDialog()
{
    QDialog d(this);
    d.setObjectName(QStringLiteral("savePreset"));
    d.setWindowTitle(tr("Save preset"));
    auto* form = new QFormLayout(&d);
    form->setVerticalSpacing(10);
    auto* name = new QComboBox(&d);
    name->setEditable(true);
    QStringList known = presetNames(m_kind, PresetPlace::App, m_project) + presetNames(m_kind, PresetPlace::Project, m_project);
    known.removeDuplicates();
    name->addItems(known);
    name->setCurrentText(m_list->currentData().toString());
    name->setMinimumWidth(320);
    form->addRow(tr("Name"), name);
    auto* places = new QVBoxLayout;
    auto* app = new QRadioButton(tr("In the application (for every project)"), &d);
    auto* project = new QRadioButton(tr("In this project (kept in the project file)"), &d);
    (m_list->currentData(Qt::UserRole + 1).toInt() == int(PresetPlace::Project) ? project : app)->setChecked(true);
    places->addWidget(app);
    places->addWidget(project);
    form->addRow(tr("Save it"), places);
    QCheckBox* option = nullptr;
    if (!m_option.isEmpty()) {
        option = new QCheckBox(m_option, &d);
        option->setEnabled(m_optionAvailable());
        form->addRow(QString(), option);
    }
    auto* note = Theme::makeLabel(m_note, "muted", &d);
    note->setWordWrap(true);
    form->addRow(note);
    auto* box = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &d);
    form->addRow(box);
    connect(box, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    while (d.exec() == QDialog::Accepted) {
        const QString n = name->currentText().trimmed();
        const PresetPlace place = project->isChecked() ? PresetPlace::Project : PresetPlace::App;
        if (!validName(n)) {
            QMessageBox::warning(this, tr("Save preset"), tr("Use a name without \\ / : * ? \" < > |."));
            continue;
        }
        if (presetNames(m_kind, place, m_project).contains(n, place == PresetPlace::App ? Qt::CaseInsensitive : Qt::CaseSensitive) &&
            QMessageBox::question(this, tr("Save preset"), tr("A preset “%1” is already there. Replace it?").arg(n)) != QMessageBox::Yes)
            continue;
        QJsonObject settings = current();
        if (option && !option->isChecked())
            settings = m_without(settings);
        QString err;
        if (!writePreset(m_kind, place, m_project, n, settings, &err)) {
            QMessageBox::warning(this, tr("Save preset"), tr("The preset could not be saved: %1").arg(err));
            return;
        }
        rebuild(n, place);
        emit message(place == PresetPlace::App ? tr("Saved the preset “%1”.").arg(n)
                                               : tr("The preset “%1” is in this project now. It is written when you save the project.").arg(n));
        return;
    }
}

void PresetBar::manage()
{
    QMenu menu(this);
    const QString now = m_list->currentData().toString();
    const PresetPlace place = PresetPlace(m_list->currentData(Qt::UserRole + 1).toInt());
    const PresetPlace other = place == PresetPlace::App ? PresetPlace::Project : PresetPlace::App;
    const bool has = !now.isEmpty();
    QAction* ren = menu.addAction(has ? tr("Rename “%1”…").arg(now) : tr("Rename the preset…"));
    QAction* del = menu.addAction(has ? tr("Delete “%1”…").arg(now) : tr("Delete the preset…"));
    QAction* copy = menu.addAction(place == PresetPlace::App ? tr("Copy into this project") : tr("Copy into the application (for every project)"));
    QAction* exp = menu.addAction(has ? tr("Save “%1” as a file…").arg(now) : tr("Save the preset as a file…"));
    for (QAction* a : {ren, del, copy, exp})
        a->setEnabled(has);
    menu.addSeparator();
    QAction* imp = menu.addAction(tr("Add a preset from a file…"));
    QAction* folder = menu.addAction(tr("Open the presets folder"));
    QAction* chosen = menu.exec(m_more->mapToGlobal(QPoint(0, m_more->height())));
    if (!chosen)
        return;
    const auto there = [this](const QString& n, PresetPlace p) { return presetNames(m_kind, p, m_project).contains(n, p == PresetPlace::App ? Qt::CaseInsensitive : Qt::CaseSensitive); };
    const auto replaces = [&](const QString& n, PresetPlace p) {
        return !there(n, p) || QMessageBox::question(this, tr("Preset"), tr("A preset “%1” is already there. Replace it?").arg(n)) == QMessageBox::Yes;
    };
    const auto write = [&](const QString& n, PresetPlace p, const QJsonObject& settings) {
        QString err;
        if (writePreset(m_kind, p, m_project, n, settings, &err))
            return true;
        QMessageBox::warning(this, tr("Preset"), tr("The preset could not be saved: %1").arg(err));
        return false;
    };
    const QString filter = tr("Tapecut presets (*%1)").arg(m_kind.extension);
    if (chosen == ren) {
        bool ok = false;
        const QString n = QInputDialog::getText(this, tr("Rename preset"), tr("New name:"), QLineEdit::Normal, now, &ok).trimmed();
        if (!ok || n == now)
            return;
        if (!validName(n) || there(n, place)) {
            QMessageBox::warning(this, tr("Rename preset"), tr("This name cannot be used, or a preset with this name is already there."));
            return;
        }
        const QJsonObject settings = readPreset(m_kind, place, m_project, now);
        if (!settings.isEmpty() && write(n, place, settings))
            removePreset(m_kind, place, m_project, now);
        rebuild(n, place);
    } else if (chosen == del) {
        if (QMessageBox::question(this, tr("Delete preset"), tr("Delete the preset “%1”?").arg(now)) != QMessageBox::Yes)
            return;
        removePreset(m_kind, place, m_project, now);
        rebuild();
    } else if (chosen == copy) {
        const QJsonObject settings = readPreset(m_kind, place, m_project, now);
        if (settings.isEmpty() || !replaces(now, other) || !write(now, other, settings))
            return;
        rebuild(now, other);
        emit message(other == PresetPlace::App ? tr("Saved the preset “%1”.").arg(now)
                                               : tr("The preset “%1” is in this project now. It is written when you save the project.").arg(now));
    } else if (chosen == exp) {
        const QString to = QFileDialog::getSaveFileName(this, tr("Save preset as a file"),
                                                        QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).filePath(now + m_kind.extension), filter);
        if (!to.isEmpty() && !writeFile(m_kind, to, now, readPreset(m_kind, place, m_project, now), nullptr))
            QMessageBox::warning(this, tr("Preset"), tr("The file could not be written."));
    } else if (chosen == imp) {
        const QString from = QFileDialog::getOpenFileName(this, tr("Add a preset from a file"), QString(), filter);
        if (from.isEmpty())
            return;
        QString n;
        const QJsonObject settings = readFile(m_kind, from, &n);
        if (settings.isEmpty()) {
            QMessageBox::warning(this, tr("Preset"), tr("This is not a Tapecut preset."));
            return;
        }
        if (!validName(n))
            n = QFileInfo(from).completeBaseName();
        if (replaces(n, PresetPlace::App) && write(n, PresetPlace::App, settings))
            rebuild(n, PresetPlace::App);
    } else if (chosen == folder) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(presetFolder(m_kind)));
    }
}

} // namespace tc
