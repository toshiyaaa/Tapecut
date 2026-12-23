// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Repairs of the waveform (momentary peaks, DC offset). The decoded source is never changed: short
// pieces of replacement samples and the offset to take off are kept next to it and used when it is
// played, drawn or exported.

#include "Source.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace tc {

struct RepairPatch {
    int channel = 0;    // of the source
    int64_t start = 0;  // source frame
    std::vector<float> samples;
    int64_t end() const { return start + int64_t(samples.size()); }
};

struct SourceRepairs {
    std::vector<RepairPatch> ch[2]; // sorted by start, never overlapping; still with the offset in
    // DC offset: its value every dcStep source frames, straight lines between (one value: constant; none: no offset)
    std::vector<float> dc[2];
    int64_t dcStep = 0;
    bool hasDc() const { return !dc[0].empty() || !dc[1].empty(); }
    float dcAt(int c, int64_t f) const
    {
        const auto& v = dc[c];
        if (v.size() < 2 || dcStep <= 0)
            return v.empty() ? 0.0f : v[0];
        const int64_t k = std::clamp<int64_t>(f / dcStep, 0, int64_t(v.size()) - 2);
        const float u = std::clamp(float(f - k * dcStep) / float(dcStep), 0.0f, 1.0f);
        return v[size_t(k)] + (v[size_t(k + 1)] - v[size_t(k)]) * u;
    }
    PeakLevel peaks[2];             // the source's peaks with the repairs in (empty until the source is loaded)
    int64_t count() const { return int64_t(ch[0].size() + ch[1].size()); }
    // First patch of channel c that ends after frame f
    size_t firstAfter(int c, int64_t f) const;
};

using RepairMap = std::map<int, std::shared_ptr<const SourceRepairs>>; // by source id
using RepairsPtr = std::shared_ptr<const RepairMap>;                   // null: none
using SourceMap = std::map<int, SourcePtr>;

// Adds patches (a later one wins where they overlap); the peaks are brought up to date.
RepairsPtr addRepairs(const RepairsPtr& old, const SourceMap& sources, const std::map<int, std::vector<RepairPatch>>& patches);
// Takes away the patches that touch the given source ranges.
RepairsPtr removeRepairs(const RepairsPtr& old, const SourceMap& sources,
                         const std::map<int, std::vector<std::pair<int64_t, int64_t>>>& ranges, int64_t* removed);
// Measures the DC offset of whole sources and takes it off, following it where it drifts. Sources without
// an offset worth it, or done before, stay as they are. `offset`: the largest found for L and R (linear);
// `done`: number of sources changed.
RepairsPtr removeDcOffset(const RepairsPtr& old, const SourceMap& sources, double offset[2], int* done,
                          std::atomic<int>* progress = nullptr, std::atomic<bool>* cancel = nullptr);
RepairsPtr restoreDcOffset(const RepairsPtr& old, const SourceMap& sources, int* done);
// Makes the peaks of entries that have none yet (after a project was loaded).
RepairsPtr withPeaks(const RepairsPtr& r, const SourceMap& sources);
// Samples of one channel with the repairs in; frames outside the source are zero.
void readRepaired(const Source& s, const SourceRepairs* r, int channel, int64_t from, int64_t frames, float* out);

} // namespace tc
