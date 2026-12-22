// SPDX-License-Identifier: GPL-3.0-only
#include "AppSettings.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

namespace AppSettings {

static QSettings& s()
{
    static QSettings settings;
    return settings;
}

QString language() { return s().value("language", "auto").toString(); }
void setLanguage(const QString& l) { s().setValue("language", l); }
Theme::Mode theme() { return Theme::Mode(std::clamp(s().value("theme", 0).toInt(), 0, 2)); }
void setTheme(Theme::Mode m) { s().setValue("theme", int(m)); }
QString outputDevice() { return s().value("outputDevice").toString(); }
void setOutputDevice(const QString& id) { s().setValue("outputDevice", id); }

tc::JoinMode joinMode() { return tc::JoinMode(std::clamp(s().value("edit/joinMode", 1).toInt(), 0, 2)); }
void setJoinMode(tc::JoinMode m) { s().setValue("edit/joinMode", int(m)); }
double joinMs() { return std::clamp(s().value("edit/joinMs", 10.0).toDouble(), 0.0, 5000.0); }
void setJoinMs(double ms) { s().setValue("edit/joinMs", ms); }
tc::FadeShape fadeShape() { return tc::FadeShape(std::clamp(s().value("edit/fadeShape", 1).toInt(), 0, tc::kFadeShapeCount - 1)); }
void setFadeShape(tc::FadeShape v) { s().setValue("edit/fadeShape", int(v)); }
tc::FadeShape crossfadeShape() { return tc::FadeShape(std::clamp(s().value("edit/crossfadeShape", 1).toInt(), 0, tc::kFadeShapeCount - 1)); }
void setCrossfadeShape(tc::FadeShape v) { s().setValue("edit/crossfadeShape", int(v)); }
bool confirmSameFormat() { return s().value("import/confirmSame", true).toBool(); }
void setConfirmSameFormat(bool on) { s().setValue("import/confirmSame", on); }
double vuReferenceDb() { return std::clamp(s().value("view/vuRef", -18.0).toDouble(), -24.0, -8.0); }
void setVuReferenceDb(double db) { s().setValue("view/vuRef", db); }
bool followPlayhead() { return s().value("view/follow", true).toBool(); }
void setFollowPlayhead(bool on) { s().setValue("view/follow", on); }

QStringList recentProjects() { return s().value("recent").toStringList(); }
void addRecentProject(const QString& path)
{
    QStringList l = recentProjects();
    const QString p = QFileInfo(path).absoluteFilePath();
    l.removeAll(p);
    l.prepend(p);
    while (l.size() > 10)
        l.removeLast();
    s().setValue("recent", l);
}

QString lastFolder(const char* kind)
{
    const QString d = s().value(QStringLiteral("folders/%1").arg(QLatin1String(kind))).toString();
    if (!d.isEmpty() && QFileInfo(d).isDir())
        return d;
    const QString music = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    return music.isEmpty() ? QDir::homePath() : music;
}

void setLastFolder(const char* kind, const QString& dir)
{
    s().setValue(QStringLiteral("folders/%1").arg(QLatin1String(kind)), dir);
}

QString cacheDir()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation)).filePath(QStringLiteral("sources"));
}

int exportThreads() { return std::max(0, s().value("export/threads", 0).toInt()); }
void setExportThreads(int n) { s().setValue("export/threads", n); }

} // namespace AppSettings
