// SPDX-License-Identifier: GPL-3.0-only
#include "Spectrum.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace tc {

void SpectrumTap::write(const float* L, const float* R, int n, int channels)
{
    int64_t at = m_count.load(std::memory_order_relaxed);
    for (int i = 0; i < n; ++i, ++at) {
        const size_t k = size_t(at & (kSize - 1));
        m_ring[0][k].store(L[i], std::memory_order_relaxed);
        m_ring[1][k].store(R[i], std::memory_order_relaxed);
    }
    m_channels.store(channels, std::memory_order_relaxed);
    m_count.store(at, std::memory_order_release);
}

void SpectrumTap::clear()
{
    for (auto& ring : m_ring)
        for (auto& v : ring)
            v.store(0.f, std::memory_order_relaxed);
    m_count = 0;
}

void SpectrumTap::latest(int n, double* L, double* R) const
{
    const int64_t end = count();
    for (int i = 0; i < n; ++i) {
        const int64_t at = end - n + i;
        const size_t k = size_t(at & (kSize - 1));
        L[i] = at < 0 ? 0.0 : double(m_ring[0][k].load(std::memory_order_relaxed));
        R[i] = at < 0 ? 0.0 : double(m_ring[1][k].load(std::memory_order_relaxed));
    }
}

bool Spectrum::update(const SpectrumTap* tap, int rate, double seconds)
{
    seconds = std::clamp(seconds, 0.0, 1.0);
    const int size = rate > 96000 ? 32768 : rate > 48000 ? 16384 : 8192; // about 6 Hz a bin
    if (rate != m_rate) {
        m_rate = rate;
        m_fft = std::make_unique<Fft>(size);
        m_window.resize(size_t(size));
        for (int i = 0; i < size; ++i)
            m_window[size_t(i)] = 0.5 - 0.5 * std::cos(2 * std::numbers::pi * i / size);
        for (auto& in : m_in)
            in.resize(size_t(size));
        m_bins.resize(size_t(size / 2 + 1));
        m_sum.resize(size_t(size / 2 + 2));
    }
    const int64_t count = tap ? tap->count() : 0;
    if (!tap) {
        m_quiet = 1;
        m_seen = -1;
    } else if (count == m_seen || count == 0) {
        m_quiet += seconds;
    } else {
        m_quiet = 0;
        m_seen = count;
        m_channels = tap->channels();
        tap->latest(size, m_in[0].data(), m_in[1].data());
        const double binHz = double(rate) / size, top = fMax(rate);
        const double full = std::pow(size / 4.0, 2) * 1.5; // a full-scale sine, all of its bins together
        for (int c = 0; c < 2; ++c) {
            for (int i = 0; i < size; ++i)
                m_in[c][size_t(i)] *= m_window[size_t(i)];
            m_fft->forwardReal(m_in[c].data(), m_bins.data());
            m_sum[0] = 0;
            for (size_t k = 0; k < m_bins.size(); ++k)
                m_sum[k + 1] = m_sum[k] + std::norm(m_bins[k]);
            const auto upTo = [&](double bin) { // bin k reaches from k - 0.5 to k + 0.5
                const double x = std::clamp(bin + 0.5, 0.0, double(m_bins.size()));
                const size_t k = std::min(size_t(x), m_bins.size() - 1);
                return m_sum[k] + (m_sum[k + 1] - m_sum[k]) * (x - double(k));
            };
            for (int i = 0; i < kPoints; ++i) { // the power in 1/12 octave, at least the width of a sine
                const double bin = 20.0 * std::pow(top / 20.0, double(i) / (kPoints - 1)) / binHz;
                const double half = std::max(2.0, bin * 0.0293);
                const double power = std::max(0.0, upTo(bin + half) - upTo(bin - half)) / full;
                m_now[c][size_t(i)] = power > 1e-12 ? float(10.0 * std::log10(power)) : kFloorDb;
            }
        }
    }
    const bool playing = m_quiet < 0.15;
    if (!playing && m_empty)
        return false;
    // Up quickly, down slowly enough to read
    const float up = float(1 - std::exp(-seconds / 0.025)), down = float(1 - std::exp(-seconds / 0.18));
    m_empty = true;
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < kPoints; ++i) {
            float& v = m_level[c][size_t(i)];
            const float to = playing ? m_now[c][size_t(i)] : kFloorDb;
            v += (to - v) * (to > v ? up : down);
            if (!playing && v < -95.0f)
                v = kFloorDb;
            m_empty = m_empty && v <= -100.0f;
        }
    if (playing)
        m_empty = false;
    return true;
}

} // namespace tc
