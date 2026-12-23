// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Click removal. Sound can be predicted from the samples around it (autoregressive model);
// an electric click cannot. Samples that both the prediction from before and the one from
// after miss by far are a click: they are replaced by the waveform that fits best between
// the sound on both sides (least-squares AR interpolation). Nothing else is touched.

#include "../core/Timeline.h"

#include <atomic>
#include <cstdint>
#include <vector>

namespace tc {

struct Click {
    int source = 0;
    RepairPatch patch;     // channel, first frame and the new samples
    int64_t at = 0;        // timeline frame of its highest point
    double scoreDb = 0;    // how far it stands out of what the sound around it does
    double levelDb = -200; // height of what is taken away, dBFS
};

inline constexpr double kClickMaxMs = 10.0; // longer events are never treated as clicks

// Looks for clicks in the timeline range [a, b). Every candidate is returned, sorted by time;
// choose with clickScoreFor().
std::vector<Click> findClicks(const RenderPlan& plan, int rate, int64_t a, int64_t b,
                              std::atomic<int>* progress = nullptr, std::atomic<bool>* cancel = nullptr);

// Score a click needs at a sensitivity of 1 (only the clearest) .. 10 (the faintest too).
double clickScoreFor(int sensitivity);

} // namespace tc
