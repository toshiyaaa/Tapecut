// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The spectrum that is drawn behind the EQ curve: the audio thread leaves the sound in a SpectrumTap,
// the GUI thread works out the levels by frequency from it.

#include "Fft.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace tc {

// The last moments of a sound, left and right. One thread writes (without waiting), another reads.
class SpectrumTap {
public:
    static constexpr int kSize = 1 << 16;
    void write(const float* L, const float* R, int n, int channels);
    void clear(); // while nobody writes
    int64_t count() const { return m_count.load(std::memory_order_acquire); }
    int channels() const { return m_channels.load(std::memory_order_relaxed); }
    void latest(int n, double* L, double* R) const;

private:
    std::vector<std::atomic<float>> m_ring[2] = {std::vector<std::atomic<float>>(kSize), std::vector<std::atomic<float>>(kSize)};
    std::atomic<int64_t> m_count{0};
    std::atomic<int> m_channels{2};
};

class Spectrum {
public:
    static constexpr int kPoints = 256;        // evenly on a logarithmic scale, 20 Hz to fMax(rate)
    static constexpr float kFloorDb = -120.0f; // nothing
    static double fMax(int rate) { return rate * 0.49 < 20000.0 ? rate * 0.49 : 20000.0; }
    // `seconds` since the last time; tap null: nothing plays, it falls. False: nothing has changed.
    bool update(const SpectrumTap* tap, int rate, double seconds);
    const std::vector<float>& level(int channel) const { return m_level[channel]; } // dBFS: a full-scale sine reads 0
    int channels() const { return m_channels; }
    bool empty() const { return m_empty; }

private:
    int m_rate = 0, m_channels = 2;
    int64_t m_seen = -1;
    double m_quiet = 0; // seconds without new sound
    bool m_empty = true;
    std::unique_ptr<Fft> m_fft;
    std::vector<double> m_window, m_in[2], m_sum;
    std::vector<std::complex<double>> m_bins;
    std::vector<float> m_level[2] = {std::vector<float>(kPoints, kFloorDb), std::vector<float>(kPoints, kFloorDb)};
    std::vector<float> m_now[2] = {std::vector<float>(kPoints, kFloorDb), std::vector<float>(kPoints, kFloorDb)};
};

} // namespace tc
