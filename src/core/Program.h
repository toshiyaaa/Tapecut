// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// What is heard when there is more than one chain of effects:
//   blocks with effects of their own -> effects of the deck -> both decks together -> effects of the master
// Without a second deck and without block effects a plain RenderPlan and one Chain do it (no Program).

#include "../dsp/Chain.h"
#include "Timeline.h"

#include <functional>
#include <memory>
#include <vector>

namespace tc {

struct Program {
    struct BlockFx {
        int id = 0;
        int64_t from = 0, to = 0; // with the crossfades at its ends
        RenderPlanPtr plan;       // the sound of this block alone
        ChainParamsPtr params;
    };
    struct Deck {
        RenderPlanPtr plan; // without the blocks that have effects
        std::vector<BlockFx> blocks;
        ChainParamsPtr params;
        bool on = true; // not muted
    };
    std::vector<Deck> decks;  // one or two
    ChainParamsPtr master;    // null: a single deck, its effects are the last
    bool blockStage = false;
    RenderPlanPtr dry;        // everything together with the levels only (fast playback, scrubbing)
    int stages() const { return 1 + (master ? 1 : 0) + (blockStage ? 1 : 0); }
    const ChainParamsPtr& last() const { return master ? master : decks.front().params; }
    // The same with other settings; `fn` gets the settings and whether they are the last of the chain
    std::shared_ptr<const Program> with(const std::function<void(ChainParams&, bool)>& fn) const;
};
using ProgramPtr = std::shared_ptr<const Program>;

// Runs a Program. The output comes latency() frames late, like that of a Chain.
class ProgramRenderer {
public:
    ProgramRenderer(int rate, ProgramPtr program);
    ~ProgramRenderer();
    int latency() const;
    int stages() const;
    int decks() const;
    void setProgram(const ProgramPtr& p); // with the same number of stages
    // The timeline from `pos` on goes in (any place, also jumping), n <= 8192. Returns the output channels.
    int process(int64_t pos, float* L, float* R, int n);
    // Peaks of the decks before and after their effects (with those of their blocks), as late as the output:
    // The third is the master: the mix that reaches it, and what comes out.
    // [deck][0 before, 1 after][L, R] of the last process(). Only with a master.
    void setMetering(bool on);
    const float (&peaks() const)[3][2][2];
    // The same without any effects, for fast playback and scrubbing: "after" has the levels only
    static void dryPeaks(const Program::Deck& deck, int64_t pos, int n, float (&out)[2][2]);
    // For the meters on the effect panels: 0: the last chain, -1 / -2: deck A / B, else watchBlock()
    static int watchBlock(int deck, int id) { return deck * 1000000 + id; }
    const Chain* chain(int watch) const; // null: not running now
    void setTap(int watch, SpectrumTap* tap); // hears that chain after its EQ, from the next process() on

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace tc
