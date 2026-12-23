// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Settings kept under a name: in the application, for every project, or in one project, saved in its file.

#include "../core/Project.h"

#include <QWidget>

#include <functional>

class QComboBox;
class QMenu;
class QToolButton;

namespace tc {

enum class PresetPlace { App, Project };

struct PresetKind {
    QString key;       // the name of the settings in the file and in the project
    QString folder;    // in the application's data folder
    QString extension; // ".tcpreset"
};
const PresetKind& effectPresets();
const PresetKind& restorePresets();

QString presetFolder(const PresetKind& kind);
QStringList presetNames(const PresetKind& kind, PresetPlace place, const Project* project);
// Empty: not there, or not a preset
QJsonObject readPreset(const PresetKind& kind, PresetPlace place, Project* project, const QString& name);
bool writePreset(const PresetKind& kind, PresetPlace place, Project* project, const QString& name, const QJsonObject& settings, QString* error);
bool removePreset(const PresetKind& kind, PresetPlace place, Project* project, const QString& name);

// List, Save and Manage
class PresetBar : public QWidget {
    Q_OBJECT
public:
    PresetBar(const PresetKind& kind, Project* project, QWidget* parent = nullptr);
    std::function<QJsonObject()> current;                                      // the settings as they are now
    std::function<void(const QString& name, const QJsonObject& settings)> use; // a preset was chosen
    // One more choice when saving; returns the settings without it
    void setOption(const QString& text, const std::function<bool()>& available, const std::function<QJsonObject(QJsonObject)>& without);
    void setNote(const QString& note) { m_note = note; } // what is kept, shown when saving
    void setListTip(const QString& tip);

    bool load(const QString& name, PresetPlace place);
    void saveDialog();
    void fillMenu(QMenu* menu); // to choose one
    void rebuild(const QString& select = QString(), PresetPlace place = PresetPlace::App);

signals:
    void message(const QString& text);

private:
    void manage();

    PresetKind m_kind;
    Project* m_project;
    QComboBox* m_list;
    QToolButton* m_more;
    QString m_option, m_note;
    std::function<bool()> m_optionAvailable;
    std::function<QJsonObject(QJsonObject)> m_without;
};

} // namespace tc
