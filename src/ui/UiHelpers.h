// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Small helpers shared by the main window files.

#include "../core/AudioFormat.h"

#include <QCoreApplication>
#include <QProgressDialog>
#include <QString>

#include <atomic>
#include <chrono>
#include <functional>
#include <thread>

namespace tc {


namespace ui {

inline QString tr2(const char* s) { return QCoreApplication::translate("tc::MainWindow", s); }

// Runs `work` on a thread while a progress dialog is shown. `progress` is 0..1000.
template <class F>
void runWithProgress(QWidget* parent, const QString& label, std::atomic<int>& progress, std::atomic<bool>& cancel, F&& work,
                     const std::function<QString()>& labelNow = {})
{
    QProgressDialog dlg(label, tr2("Cancel"), 0, 1000, parent);
    dlg.setWindowModality(Qt::WindowModal);
    dlg.setMinimumDuration(400);
    dlg.setAutoReset(false);
    dlg.setAutoClose(false);
    dlg.setMinimumWidth(420);
    std::atomic<bool> done{false};
    std::thread t([&]() {
        work();
        done = true;
    });
    while (!done) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
        dlg.setValue(progress.load());
        if (labelNow)
            dlg.setLabelText(labelNow());
        if (dlg.wasCanceled())
            cancel = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    t.join();
}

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
