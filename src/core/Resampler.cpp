// SPDX-License-Identifier: GPL-3.0-only
#include "Resampler.h"

#include <samplerate.h>

#include <algorithm>

namespace tc {

Resampler::Resampler(int channels, int fromRate, int toRate, Quality q)
    : m_channels(channels), m_ratio(double(toRate) / double(fromRate))
{
    int err = 0;
    m_state = src_new(q == Quality::Best ? SRC_SINC_BEST_QUALITY : SRC_SINC_MEDIUM_QUALITY, channels, &err);
}

Resampler::~Resampler()
{
    if (m_state)
        src_delete(static_cast<SRC_STATE*>(m_state));
}

void Resampler::process(const float* in, int64_t frames, bool last, std::vector<float>& out)
{
    if (!m_state)
        return;
    SRC_DATA d{};
    d.src_ratio = m_ratio;
    const int64_t chunkOut = 16384;
    std::vector<float> tmp(size_t(chunkOut * m_channels));
    int64_t pos = 0;
    while (true) {
        const int64_t inNow = std::min<int64_t>(frames - pos, 65536);
        d.data_in = in ? in + pos * m_channels : nullptr;
        d.input_frames = long(inNow);
        d.data_out = tmp.data();
        d.output_frames = long(chunkOut);
        d.end_of_input = (last && pos + inNow >= frames) ? 1 : 0;
        if (src_process(static_cast<SRC_STATE*>(m_state), &d) != 0)
            return;
        out.insert(out.end(), tmp.begin(), tmp.begin() + d.output_frames_gen * m_channels);
        pos += d.input_frames_used;
        if (pos >= frames && (!d.end_of_input || d.output_frames_gen == 0))
            break;
        if (d.input_frames_used == 0 && d.output_frames_gen == 0 && !d.end_of_input)
            break;
    }
}

} // namespace tc
