// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Settings of the processing chain. Plain values, copied to the audio thread as a whole.
// Order: channels (polarity, mono) -> noise reduction -> gate -> EQ -> compressor -> master gain -> limiter

#include "Automation.h"
#include "MeterScale.h"

#include <array>
#include <cmath>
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
    double trimLDb = 0.0, trimRDb = 0.0;   // trim of L and R, with the polarity (before the mono mix)
    // Polarity and level of L (0) or R (1) as one factor
    float channelGain(int c) const
    {
        const double db = c == 0 ? trimLDb : trimRDb;
        const float g = db == 0.0 ? 1.0f : float(std::pow(10.0, db / 20.0));
        return (c == 0 ? invertL : invertR) ? -g : g;
    }
    // Pan of L and of R, each on its own: -100 left .. 0 centre .. +100 right (2CH only: 1CH has no sides,
    // both are in the centre). Equal power: -3 dB on each side in the centre, unchanged at the ends.
    double panL = -100.0, panR = 100.0;
    // Linked: the knobs of L and R move together (the pan of R mirrors that of L), and one lane automates both
    bool linkLevel = true, linkPan = true, linkVolume = true;
    // Volume of the left and the right side, after the pan: on the scale of the level meter, up to +12 dB, silence at the bottom
    double volLDb = 0.0, volRDb = 0.0;
    float volumeGain(int c) const
    {
        const double db = c == 0 ? volLDb : volRDb;
        return db <= kMeterFloorDb ? 0.0f : db == 0.0 ? 1.0f : float(std::pow(10.0, db / 20.0));
    }
    // Polarity, trim, pan and volume together: left = ll * L + lr * R, right = rl * L + rr * R
    struct Matrix {
        float ll = 1, lr = 0, rl = 0, rr = 1;
        bool straight() const { return lr == 0 && rl == 0; }
        void apply(float& l, float& r) const
        {
            const float a = ll * l + lr * r, b = rl * l + rr * r;
            l = a;
            r = b;
        }
    };
    Matrix channelMatrix() const
    {
        const float gL = channelGain(0), gR = channelGain(1), vL = volumeGain(0), vR = volumeGain(1);
        if (outChannels == 1)
            return {gL * vL, 0, 0, gR * vR};
        const auto side = [](double pan, bool right) { // exact at the ends
            if (pan <= -100.0) return right ? 0.0f : 1.0f;
            if (pan >= 100.0) return right ? 1.0f : 0.0f;
            const double a = (pan + 100.0) / 200.0 * 1.5707963267948966;
            return float(right ? std::sin(a) : std::cos(a));
        };
        return {vL * gL * side(panL, false), vL * gR * side(panR, false), vR * gL * side(panL, true), vR * gR * side(panR, true)};
    }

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

    // What changes along the timeline (null: nothing). Not part of the settings that are edited and saved:
    // it is put in when playback and export are prepared.
    AutoLanesPtr autom;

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

// The settings of L and R that can be linked
struct LinkedPair {
    double ChainParams::*left, ChainParams::*right;
    bool ChainParams::*on;
    bool mirrored; // R is the opposite of L
    double other(double v) const { return mirrored ? -v : v; }
};
enum { kLinkTrim = 0, kLinkPan = 1, kLinkVolume = 2 };
inline constexpr LinkedPair kLinkedPairs[] = {{&ChainParams::trimLDb, &ChainParams::trimRDb, &ChainParams::linkLevel, false},
                                              {&ChainParams::panL, &ChainParams::panR, &ChainParams::linkPan, true},
                                              {&ChainParams::volLDb, &ChainParams::volRDb, &ChainParams::linkVolume, false}};

} // namespace tc
