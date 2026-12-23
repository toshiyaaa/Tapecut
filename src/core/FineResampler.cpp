// SPDX-License-Identifier: GPL-3.0-only
#include "FineResampler.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <numeric>

namespace tc {

namespace {
double bessel0(double x)
{
    double sum = 1, term = 1;
    for (int k = 1; k < 200 && term > sum * 1e-18; ++k) {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
    }
    return sum;
}
double sinc(double x) { return std::abs(x) < 1e-12 ? 1.0 : std::sin(std::numbers::pi * x) / (std::numbers::pi * x); }
} // namespace

FineResampler::FineResampler(int channels, int fromRate, int toRate) : m_ch(channels)
{
    const int g = std::gcd(fromRate, toRate);
    m_up = toRate / g;
    m_down = fromRate / g;
    const double stop = std::min(fromRate, toRate) / 2.0, pass = stop * 0.907;
    constexpr double kDown = 180.0;
    const double beta = 0.1102 * (kDown - 8.7), width = 2.0 * std::numbers::pi * (stop - pass) / fromRate;
    m_half = int(std::ceil((kDown - 8.0) / (2.285 * width) / 2.0)) + 1;
    const double cut = (stop + pass) / fromRate, norm = bessel0(beta); // of the input's band
    m_taps.resize(size_t(m_up) * size_t(2 * m_half));
    for (int p = 0; p < m_up; ++p) {
        double sum = 0;
        double* t = &m_taps[size_t(p) * size_t(2 * m_half)];
        for (int k = 0; k < 2 * m_half; ++k) {
            const double x = double(k - m_half + 1) - double(p) / m_up, w = x / m_half;
            t[k] = std::abs(w) >= 1.0 ? 0.0 : cut * sinc(cut * x) * bessel0(beta * std::sqrt(1.0 - w * w)) / norm;
            sum += t[k];
        }
        for (int k = 0; k < 2 * m_half; ++k)
            t[k] /= sum;
    }
    m_bufStart = -m_half;
    m_buf.assign(size_t(m_half) * size_t(channels), 0.0f); // silence before the beginning
}

void FineResampler::process(const float* in, int64_t frames, bool last, std::vector<float>& out)
{
    if (frames > 0)
        m_buf.insert(m_buf.end(), in, in + frames * m_ch);
    m_in += frames;
    if (last)
        m_buf.insert(m_buf.end(), size_t(m_half + 1) * size_t(m_ch), 0.0f);
    const int64_t end = m_bufStart + int64_t(m_buf.size()) / m_ch;
    while (true) {
        const int64_t at = m_out * m_down, i = at / m_up; // position in the input
        if (last ? i >= m_in : i + m_half >= end)
            break;
        const double* t = &m_taps[size_t(at % m_up) * size_t(2 * m_half)];
        const float* x = &m_buf[size_t(i - m_half + 1 - m_bufStart) * size_t(m_ch)];
        for (int c = 0; c < m_ch; ++c) {
            double s0 = 0, s1 = 0;
            for (int k = 0; k < 2 * m_half; k += 2) {
                s0 += t[k] * double(x[k * m_ch + c]);
                s1 += t[k + 1] * double(x[(k + 1) * m_ch + c]);
            }
            out.push_back(float(s0 + s1));
        }
        ++m_out;
    }
    const int64_t keep = std::min(m_out * m_down / m_up - m_half, end); // everything before is done with
    if (keep > m_bufStart) {
        m_buf.erase(m_buf.begin(), m_buf.begin() + long((keep - m_bufStart) * m_ch));
        m_bufStart = keep;
    }
}

void TruePeak::add(const float* in, int64_t frames)
{
    static const auto taps = []() {
        std::array<std::array<float, kTaps>, 8> t{};
        const double norm = bessel0(8.0);
        for (int p = 0; p < 8; ++p)
            for (int k = 0; k < kTaps; ++k) {
                const double x = double(k - kTaps / 2 + 1) - p / 8.0, w = x / (kTaps / 2.0);
                t[size_t(p)][size_t(k)] = std::abs(w) >= 1.0 ? 0.0f : float(sinc(x) * bessel0(8.0 * std::sqrt(1.0 - w * w)) / norm);
            }
        return t;
    }();
    std::vector<float> line(size_t(kTaps + frames));
    for (int c = 0; c < m_ch; ++c) {
        std::copy_n(&m_hist[size_t(c) * kTaps], kTaps, line.begin());
        for (int64_t i = 0; i < frames; ++i)
            line[size_t(kTaps + i)] = in[i * m_ch + c];
        for (int64_t i = 0; i < frames; ++i) {
            const float* x = &line[size_t(i + 1)];
            float near = 0;
            for (int k = kTaps / 2 - 4; k < kTaps / 2 + 4; ++k)
                near = std::max(near, std::abs(x[k]));
            m_peak = std::max(m_peak, double(near));
            if (double(near) * 2.0 < m_peak) // cannot come near the highest one
                continue;
            for (int p = 1; p < 8; ++p) {
                float s = 0;
                for (int k = 0; k < kTaps; ++k)
                    s += taps[size_t(p)][size_t(k)] * x[k];
                m_peak = std::max(m_peak, double(std::abs(s)));
            }
        }
        std::copy_n(&line[size_t(frames)], kTaps, &m_hist[size_t(c) * kTaps]);
    }
}

} // namespace tc
