// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// User preferences (stored with QSettings).

#include "../core/AudioFormat.h"
#include "../core/Timeline.h"
#include "Theme.h"

#include <QPoint>
#include <QString>
#include <QStringList>

namespace AppSettings {

QString language();             // "auto", "en" or "ja"
void setLanguage(const QString& l);
Theme::Mode theme();
void setTheme(Theme::Mode m);
QString outputDevice();         // empty: Windows default
void setOutputDevice(const QString& id);

tc::JoinMode joinMode();
void setJoinMode(tc::JoinMode m);
double joinMs();                // crossfade / fade length at cuts
void setJoinMs(double ms);
tc::FadeShape fadeShape();      // for fades made by commands and at cuts
void setFadeShape(tc::FadeShape s);
tc::FadeShape crossfadeShape();
void setCrossfadeShape(tc::FadeShape s);
bool confirmSameFormat();       // also show the import check when the file matches the project
void setConfirmSameFormat(bool on);
double vuReferenceDb();         // dBFS that reads 0 VU
void setVuReferenceDb(double db);
bool followPlayhead();
void setFollowPlayhead(bool on);

QStringList recentProjects();
void addRecentProject(const QString& path);
QString lastFolder(const char* kind);
void setLastFolder(const char* kind, const QString& dir);

QString cacheDir();
int exportThreads();            // 0: all cores
void setExportThreads(int n);
bool returnOnStop();            // playback stopped: the cursor stays where it started
void setReturnOnStop(bool on);
int toolPlace();                // ToolPalette::Place
void setToolPlace(int place);
bool toolsUpright();            // when floating
void setToolsUpright(bool on);
QPoint toolsAt();               // when floating; null: not placed yet
void setToolsAt(const QPoint& at);
bool exportFine();             // high-quality export chosen last
void setExportFine(bool on);

} // namespace AppSettings
