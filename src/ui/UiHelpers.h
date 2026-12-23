// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Small helpers shared by the main window files.

#include "../core/AudioFormat.h"
#include "ProgressDialog.h"

#include <QCoreApplication>
#include <QString>

namespace tc {

namespace ui {

inline QString tr2(const char* s) { return QCoreApplication::translate("tc::MainWindow", s); }

inline int snapRate(int hz)
{
    if (isProjectRate(hz))
        return hz;
    if (hz % 11025 == 0)
        return hz > 44100 ? (hz > 96000 ? 192000 : 96000) : 44100;
    return hz <= 48000 ? 48000 : hz <= 96000 ? 96000 : 192000;
}

} // namespace

} // namespace tc
