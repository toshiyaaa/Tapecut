// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The processing chain applied to the whole program on playback and export.

#include "ChainParams.h"

#include <atomic>
#include <memory>

namespace tc {

class SpectrumTap;

class Chain {
public:
    explicit Chain(int rate);
    ~Chain();
    Chain(const Chain&) = delete;
    Chain& operator=(const Chain&) = delete;

    // Always the same for a rate, whatever is switched on, so playback position and export stay aligned.
    static int latencyFor(int rate);
    // Feeding should start at a multiple of this (keeps noise-reduction frames on the same grid,
    // so the parallel export gives the same result as one pass).
    static int frameGrid() { return 8192; }

    void setParams(const ChainParamsPtr& p);
    // In place on two buffers. Returns the number of output channels (1: result in L).
    int process(float* L, float* R, int n);
    // The same with the time on the timeline, for automation: the sound that comes in now was at `pos` when it
    // was `late` frames earlier in the chains before this one; `speed` frames of the timeline go by with each frame.
    int process(float* L, float* R, int n, int64_t pos, int late = 0, int speed = 1);
    void reset();
    void setTap(SpectrumTap* tap) { m_tap = tap; } // gets the sound right after the EQ (null: nobody listens)

    // Gain reduction in dB of the last block (0 = none), for the meters on the effect panels.
    float gateReductionDb() const { return m_gateGr.load(std::memory_order_relaxed); }
    float compReductionDb() const { return m_compGr.load(std::memory_order_relaxed); }
    float limReductionDb() const { return m_limGr.load(std::memory_order_relaxed); }
    float deEssReductionDb() const { return m_deGr.load(std::memory_order_relaxed); }
    // Dither removal made the last block (partly) digital silence.
    bool ditherSilenced() const { return m_drSilent.load(std::memory_order_relaxed); }

private:
    int part(float* L, float* R, int n);
    SpectrumTap* m_tap = nullptr;
    struct Impl;
    std::unique_ptr<Impl> d;
    std::atomic<float> m_gateGr{0}, m_compGr{0}, m_limGr{0};
    std::atomic<bool> m_drSilent{false};
    std::atomic<float> m_deGr{0};
};

// Magnitude response of the EQ in dB at `freq` (for the EQ graph).
double eqResponseDb(const ChainParams& p, int rate, double freq);
double eqBandResponseDb(const EqBand& b, int rate, double freq);
// Static curve of the compressor: output level for an input level (dB).
double compCurveDb(const ChainParams& p, double inDb);
double compAutoMakeupDb(const ChainParams& p);

} // namespace tc
