// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Streaming sample-rate conversion (libsamplerate, best quality sinc).

#include <cstdint>
#include <vector>

namespace tc {

class Resampler {
public:
    enum class Quality { Best, Medium };
    Resampler(int channels, int fromRate, int toRate, Quality q = Quality::Best);
    ~Resampler();
    Resampler(const Resampler&) = delete;
    Resampler& operator=(const Resampler&) = delete;

    bool ok() const { return m_state != nullptr; }
    double ratio() const { return m_ratio; }
    // Converts interleaved input; output is appended to `out`. `last` flushes the converter.
    void process(const float* in, int64_t frames, bool last, std::vector<float>& out);

private:
    void* m_state = nullptr;
    int m_channels;
    double m_ratio;
};

} // namespace tc
