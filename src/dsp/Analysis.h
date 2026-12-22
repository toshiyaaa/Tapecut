// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Level metering (peak, RMS, loudness, phase correlation) and the noise profile.

#include "../core/Timeline.h"
#include "ChainParams.h"

#include <QMutex>

#include <atomic>
#include <cstdint>
#include <vector>

namespace tc {

struct MeterSnapshot {
    int channels = 2;
    float peak[2] = {0, 0};      // linear, since the last read
    float rms[2] = {0, 0};       // linear, 300 ms window
    float vu[2] = {0, 0};        // linear, VU ballistics (300 ms to 99 %, ~1.4 % overshoot), a sine reads its RMS
    float correlation = 0;       // -1..+1 (2CH)
    double momentaryLufs = -200; // 400 ms
    double shortTermLufs = -200; // 3 s
    double integratedLufs = -200;
    bool clipped[2] = {false, false};
    std::vector<float> scope;    // L, R pairs for the goniometer
};

// Fed from the audio thread (playback) with the processed output.
class LevelAnalyzer {
public:
    explicit LevelAnalyzer(int rate);
    void process(const float* L, const float* R, int n, int channels);
    // Takes the values gathered since the last call (GUI thread).
    MeterSnapshot take();
    void resetIntegrated();

private:
    int m_rate;
    QMutex m_lock;
    // Peaks since the last take
    float m_peak[2] = {0, 0};
    bool m_clip[2] = {false, false};
    int m_channels = 2;
    // RMS: exponential, 300 ms
    double m_ms[2] = {0, 0}, m_rmsCoef = 0;
    // VU: second-order movement on the rectified signal (damping 0.8, natural frequency 13.19 rad/s)
    double m_vuPos[2] = {0, 0}, m_vuVel[2] = {0, 0};
    // Correlation: exponential sums
    double m_lr = 0, m_ll = 0, m_rr = 0, m_corrCoef = 0;
    // Loudness (ITU-R BS.1770): K-weighting and 100 ms blocks
    struct Biquad { double b0, b1, b2, a1, a2; double x1 = 0, x2 = 0, y1 = 0, y2 = 0; double run(double x); };
    Biquad m_k[2][2];
    double m_blockSum = 0;
    int64_t m_blockFill = 0, m_blockLen = 0;
    std::vector<double> m_blocks; // mean square of each 100 ms block
    std::vector<double> m_gatedBlocks; // 400 ms mean squares for the integrated value
    // Goniometer
    std::vector<float> m_scope;
    int m_scopeStep = 1, m_scopeCount = 0;
};

// Learns the noise profile (power per FFT bin) from a range of the program, after the
// channel stage. With a == b the quietest parts of the whole program are used.
std::vector<float> learnNoiseProfile(const RenderPlan& plan, const ChainParams& channelParams, int rate,
                                     int64_t a, int64_t b, std::atomic<bool>* cancel = nullptr);

// Levels of a range before the effects, after the channel stage (1CH / 2CH): for normalizing
// to an average level and for the DC offset.
struct RangeLevels {
    double lufs = -200;   // integrated loudness (ITU-R BS.1770, gated)
    double rmsDb = -200;  // RMS of all samples, dBFS
    double peakDb = -200; // sample peak, dBFS
    double dc[2] = {0, 0}; // mean of L and R (linear), before the channel stage
    int channels = 2;
};
RangeLevels measureRange(const RenderPlan& plan, const ChainParams& params, int rate, int64_t a, int64_t b,
                         std::atomic<int>* progress = nullptr, std::atomic<bool>* cancel = nullptr);

// Peak and mean square of 10 ms blocks of the sound as it reaches the compressor
// (channels, noise reduction, gate, EQ and de-esser applied).
struct BlockLevels {
    int blockFrames = 480;
    int64_t start = 0;
    std::vector<float> peak;     // linear
    std::vector<float> ms;       // mean square
    std::vector<int64_t> peakAt; // timeline frame of the peak
};
BlockLevels scanBlocks(const RenderPlan& plan, const ChainParams& params, int rate, int64_t a, int64_t b,
                       std::atomic<int>* progress = nullptr, std::atomic<bool>* cancel = nullptr);

// Momentary peaks: blocks whose peak stands out of the level around them by `standOutDb`.
struct PeakFind {
    std::vector<int64_t> at;   // timeline frames
    std::vector<float> db;     // their level, dBFS
    double thresholdDb = 0;    // a threshold just above the rest of the sound
    double loudestDb = -200;
    double typicalDb = -200;   // median RMS of the sound (10 ms blocks above -60 dBFS)
};
PeakFind findPeaks(const BlockLevels& blocks, double standOutDb);

} // namespace tc
