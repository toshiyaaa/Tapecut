// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Momentary peaks: electric clicks, and knocks on the microphone or claps right in front of it.
//
// Clicks. Sound can be predicted from the samples around it (autoregressive model);
// an electric click cannot. Samples that both the prediction from before and the one from
// after miss by far are a click: they are replaced by the waveform that fits best between
// the sound on both sides (least-squares AR interpolation). Nothing else is touched.
//
// Hits (knocks, claps). They ring for some 10 to 300 ms, too long to redraw. Where the level jumps far above
// the sound of the seconds around it and is gone again at once, every frequency is brought down to
// what it has just before and after; what was already that quiet (a voice) stays.

#include "../core/Timeline.h"

#include <atomic>
#include <cstdint>
#include <map>
#include <vector>

namespace tc {

struct Click {
    enum class Kind { Needle, Hit };
    Kind kind = Kind::Needle;
    int source = 0;
    RepairPatch patch;     // channel, first frame and the new samples
    int64_t at = 0;        // timeline frame of its highest point
    double scoreDb = 0;    // how far it stands out of what the sound around it does
    double levelDb = -200; // height: of what is taken away (needle), of the peak (hit), dBFS
};

inline constexpr double kClickMaxMs = 10.0; // longer events are never treated as clicks

// Looks for clicks in the timeline range [a, b). Every candidate is returned, sorted by time;
// choose with clickScoreFor().
std::vector<Click> findClicks(const RenderPlan& plan, int rate, int64_t a, int64_t b,
                              std::atomic<int>* progress = nullptr, std::atomic<bool>* cancel = nullptr);

// The same for hits; the needles are out of the way when they are looked for.
std::vector<Click> findHits(const RenderPlan& plan, int rate, int64_t a, int64_t b, const std::vector<Click>& needles,
                            std::atomic<int>* progress = nullptr, std::atomic<bool>* cancel = nullptr);

// Places (L and R at the same moment are one) wanted at a sensitivity 1..10; needles only up to maxMs.
// Each entry: indices into `clicks`, sorted by time.
struct PeakChoice {
    int sensitivity = 5;
    bool needles = true, hits = true;
    double maxMs = 5.0;
};
std::vector<std::vector<size_t>> wantedPlaces(const std::vector<Click>& clicks, const PeakChoice& choice, int rate);
// The patches for them, by source. Where a needle lies in a hit, the hit's patch has it already.
std::map<int, std::vector<RepairPatch>> patchesFor(const std::vector<Click>& clicks);

// Score a click needs at a sensitivity of 1 (only the clearest) .. 10 (the faintest too).
double clickScoreFor(int sensitivity);
double hitScoreFor(int sensitivity);

} // namespace tc
