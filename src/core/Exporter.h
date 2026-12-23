// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Fast export: the range is cut into segments that are processed on all CPU cores at once.
// Each segment starts a few seconds early so the effects have settled when its part begins;
// the result matches a single pass to far below the noise floor (see the self-test).
// One render can be written to several files (for example WAV and MP3) at the same time.

#include "../dsp/ChainParams.h"
#include "AudioFile.h"
#include "Timeline.h"

#include <QString>

#include <atomic>
#include <functional>
#include <vector>

namespace tc {

struct ExportTarget {
    QString path;
    WriteFormat format; // channels come from the chain; the rate may differ from the project (resampled)
    int only = -1;      // 0: write just the left channel, 1: just the right one, as a mono file
};

struct ExportJob {
    RenderPlanPtr plan;
    ChainParamsPtr params;
    int projectRate = 48000;
    int64_t from = 0, to = 0;
    std::vector<ExportTarget> targets;
    int threads = 0;        // 0: all cores
    bool singlePass = false; // one thread, no segments (for comparison)
};

struct ExportResult {
    bool ok = false;
    bool cancelled = false;
    QString error;
    double seconds = 0;     // time taken
    int64_t frames = 0;     // project frames rendered
    double peakDb = -240;   // highest sample of the processed output (before conversion)
};

ExportResult runExport(const ExportJob& job, const std::function<void(double)>& progress, std::atomic<bool>* cancel);

// Renders a range through the chain into memory (interleaved, the chain's channels). Used by tests.
std::vector<float> renderRange(const RenderPlan& plan, const ChainParamsPtr& params, int rate, int64_t from, int64_t to,
                               int64_t warmup, int* channels);

} // namespace tc
