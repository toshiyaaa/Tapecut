// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Sample-rate conversion for the high-quality export: a linear-phase filter in 64 bit. Flat up to 20 kHz
// (or 0.907 of the band), everything that would fold back is more than 170 dB down.

#include <cstdint>
#include <vector>

namespace tc {

class FineResampler {
public:
    FineResampler(int channels, int fromRate, int toRate);
    // Interleaved; the result is added to `out`. The output starts with the first input frame (no delay).
    void process(const float* in, int64_t frames, bool last, std::vector<float>& out);

private:
    int m_ch, m_up, m_down, m_half; // half: taps on either side
    std::vector<double> m_taps;     // [phase][2 * half]
    std::vector<float> m_buf;       // input still needed
    int64_t m_bufStart, m_in = 0, m_out = 0;
};

// Highest level between the samples too (true peak), 8 times oversampled.
class TruePeak {
public:
    explicit TruePeak(int channels) : m_ch(channels), m_hist(size_t(channels) * kTaps, 0.0f) {}
    void add(const float* in, int64_t frames);
    double peak() const { return m_peak; }

private:
    static constexpr int kTaps = 32;
    int m_ch;
    std::vector<float> m_hist;
    double m_peak = 0;
};

} // namespace tc
