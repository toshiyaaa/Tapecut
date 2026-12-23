// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Min / max of the program per pixel column, for the waveform and the overview.

#include "../core/MasterSound.h"
#include "../core/Timeline.h"
#include "../dsp/ChainParams.h"

#include <vector>

namespace tc {

struct WaveColumns {
    int lanes = 2;                 // 1 for a 1CH project
    std::vector<float> mn[2], mx[2];
    std::vector<unsigned char> missing; // a clip whose file is missing covers the column
    std::vector<unsigned char> silent;  // nothing there (after the end or a silence clip)
};

// Columns start at frame `start`, each `fpp` frames wide. The display follows the channel
// stage of the chain (1CH mix / L / R and polarity), and the clip gains and fades.
WaveColumns computeColumns(const RenderPlan& plan, const ChainParams& params, double start, double fpp, int width);
// The master track: what reaches the master, through its channel stage
WaveColumns masterColumns(const MasterSound& sound, const RenderPlan& dry, const ChainParams& params, double start, double fpp, int width);

} // namespace tc
