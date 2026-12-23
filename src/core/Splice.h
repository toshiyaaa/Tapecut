// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Changes the speed of speech by leaving out or repeating short pieces (4 to 25 ms, whole pitch periods in
// voiced sound), where the sound is alike on both sides. Everything between the joins is the recording,
// sample for sample. All channels are joined at the same places, so the stereo image cannot move.

#include <atomic>
#include <cstdint>
#include <functional>

namespace tc {

struct SpliceJob {
    std::function<void(int64_t pos, int frames, float* const* out)> read; // `channels` pointers
    int channels = 1; // 1 or 2
    int rate = 48000;
    int64_t from = 0, to = 0; // the part in the input
    int64_t before = 0, after = 0; // frames around it passed on as they are
    int64_t length = 0;       // the part in the output
};

// Writes before + length + after frames; channel c goes to out[frame * stride + c]. False: cancelled.
bool spliceSpeed(const SpliceJob& job, float* out, int stride, std::atomic<int64_t>* ready, std::atomic<bool>* cancel);

} // namespace tc
