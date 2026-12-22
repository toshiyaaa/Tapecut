// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Settings of the processing chain. Plain values, copied to the audio thread as a whole.
// Order: channels (polarity, mono) -> noise reduction -> gate -> EQ -> compressor -> master gain -> limiter

#include <array>
#include <memory>
#include <vector>

namespace tc {

enum class MonoMode { Mix = 0, Left = 1, Right = 2 };

enum class EqType { HighPass = 0, LowShelf = 1, Peak = 2, HighShelf = 3, LowPass = 4 };

struct EqBand {
    bool on = false;
    EqType type = EqType::Peak;
    double freq = 1000.0;
    double gainDb = 0.0;
    double q = 0.707;
    int slope = 12; // high / low pass: 12 or 24 dB per octave

    bool operator==(const EqBand&) const = default;
};

inline constexpr int kEqBands = 6;

struct ChainParams {
    // Channels
    int outChannels = 2;            // 1: mono output, 2: stereo
    MonoMode monoMode = MonoMode::Mix;
    bool invertL = false, invertR = false; // before the mono mix (2CH)
    bool invertMono = false;               // 1CH

    // DC notch: removes a constant offset (0 Hz) before everything else
    bool dcOn = false;
    double dcHz = 5.0;              // corner of the notch

    // Noise reduction
    bool nrOn = false;
    double nrReductionDb = 12.0;    // how far noise is lowered
    double nrSensitivityDb = 6.0;   // how far above the noise profile is still treated as noise
    int nrFftSize = 0;              // of the profile
    std::vector<float> nrProfile;   // noise power per FFT bin (empty: not learned)

    // Gate
    bool gateOn = false;
    double gateThresholdDb = -50.0;
    double gateRangeDb = 40.0;      // attenuation when closed
    double gateAttackMs = 1.0;
    double gateHoldMs = 50.0;
    double gateReleaseMs = 150.0;

    // EQ
    bool eqOn = false;
    std::array<EqBand, kEqBands> eq = defaultEq();

    // De-esser: lowers only the high band ("s", "sh") when it gets loud
    bool deOn = false;
    double deFreqHz = 6000.0;       // the band starts here (high-pass)
    double deThresholdDb = -30.0;
    double deRangeDb = 8.0;         // the most it lowers
    bool deListen = false;          // hear only the band it works on (to find the frequency)

    // Compressor
    bool compOn = false;
    double compThresholdDb = -18.0;
    double compRatio = 3.0;
    double compAttackMs = 10.0;
    double compReleaseMs = 150.0;
    double compKneeDb = 6.0;
    double compMakeupDb = 0.0;
    bool compAutoMakeup = true;

    // Master
    double masterGainDb = 0.0;

    // Limiter
    bool limOn = false;
    double limCeilingDb = -1.0;
    double limReleaseMs = 60.0;

    // Dither removal: below the threshold the output becomes true digital silence (after the limiter)
    bool drOn = false;
    double drThresholdDb = -84.0;

    static std::array<EqBand, kEqBands> defaultEq()
    {
        std::array<EqBand, kEqBands> b{};
        b[0] = {false, EqType::HighPass, 80.0, 0.0, 0.707, 12};
        b[1] = {false, EqType::LowShelf, 120.0, 0.0, 0.707, 12};
        b[2] = {false, EqType::Peak, 400.0, 0.0, 1.0, 12};
        b[3] = {false, EqType::Peak, 2500.0, 0.0, 1.0, 12};
        b[4] = {false, EqType::HighShelf, 8000.0, 0.0, 0.707, 12};
        b[5] = {false, EqType::LowPass, 18000.0, 0.0, 0.707, 12};
        return b;
    }
};

using ChainParamsPtr = std::shared_ptr<const ChainParams>;

// FFT size used by the noise reduction at a project rate (about 43 ms).
inline int nrFftSizeFor(int rate) { return rate >= 176400 ? 8192 : rate >= 88200 ? 4096 : 2048; }

} // namespace tc
