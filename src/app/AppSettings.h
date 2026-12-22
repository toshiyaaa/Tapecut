// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// User preferences (stored with QSettings).

#include "../core/AudioFormat.h"
#include "../core/Timeline.h"
#include "Theme.h"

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

} // namespace AppSettings
