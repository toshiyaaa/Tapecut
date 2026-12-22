// SPDX-License-Identifier: GPL-3.0-only
#include "Fft.h"

#include <cmath>
#include <numbers>

namespace tc {

Fft::Fft(int n) : m_n(n), m_rev(size_t(n)), m_twiddle(size_t(n / 2)), m_work(size_t(n))
{
    int bits = 0;
    while ((1 << bits) < n)
        ++bits;
    for (int i = 0; i < n; ++i) {
        int r = 0;
        for (int b = 0; b < bits; ++b)
            if (i & (1 << b))
                r |= 1 << (bits - 1 - b);
        m_rev[size_t(i)] = r;
    }
    for (int i = 0; i < n / 2; ++i)
        m_twiddle[size_t(i)] = std::polar(1.0, -2.0 * std::numbers::pi * i / n);
}

void Fft::transform(std::complex<double>* a, bool inverse) const
{
    const int n = m_n;
    for (int i = 0; i < n; ++i)
        if (i < m_rev[size_t(i)])
            std::swap(a[i], a[m_rev[size_t(i)]]);
    for (int len = 2; len <= n; len <<= 1) {
        const int half = len / 2, step = n / len;
        for (int i = 0; i < n; i += len) {
            for (int k = 0; k < half; ++k) {
                std::complex<double> w = m_twiddle[size_t(k * step)];
                if (inverse)
                    w = std::conj(w);
                const std::complex<double> u = a[i + k], v = a[i + k + half] * w;
                a[i + k] = u + v;
                a[i + k + half] = u - v;
            }
        }
    }
}

void Fft::forwardReal(const double* in, std::complex<double>* bins)
{
    for (int i = 0; i < m_n; ++i)
        m_work[size_t(i)] = {in[i], 0.0};
    transform(m_work.data(), false);
    for (int i = 0; i <= m_n / 2; ++i)
        bins[i] = m_work[size_t(i)];
}

void Fft::inverseReal(const std::complex<double>* bins, double* out)
{
    const int n = m_n;
    for (int i = 0; i <= n / 2; ++i)
        m_work[size_t(i)] = bins[i];
    for (int i = n / 2 + 1; i < n; ++i)
        m_work[size_t(i)] = std::conj(bins[n - i]);
    transform(m_work.data(), true);
    const double scale = 1.0 / n;
    for (int i = 0; i < n; ++i)
        out[i] = m_work[size_t(i)].real() * scale;
}

} // namespace tc
