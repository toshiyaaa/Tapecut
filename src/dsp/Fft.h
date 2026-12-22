// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Small radix-2 FFT for the noise reduction and analysis (power-of-two sizes).

#include <complex>
#include <vector>

namespace tc {

class Fft {
public:
    explicit Fft(int n);
    int size() const { return m_n; }
    // In-place complex transform. inverse: unscaled (divide by n yourself).
    void transform(std::complex<double>* data, bool inverse) const;
    // Real input of n samples -> n/2+1 bins.
    void forwardReal(const double* in, std::complex<double>* bins);
    // n/2+1 bins -> n real samples (scaled, so forward then inverse gives the input back).
    void inverseReal(const std::complex<double>* bins, double* out);

private:
    int m_n;
    std::vector<int> m_rev;
    std::vector<std::complex<double>> m_twiddle;
    std::vector<std::complex<double>> m_work;
};

} // namespace tc
