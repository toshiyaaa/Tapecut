// SPDX-License-Identifier: GPL-3.0-only
#include "WaveData.h"

#include <algorithm>
#include <cmath>

namespace tc {

namespace {

// Min / max of source channel c over source frames [s0, s1).
void sourceRange(const Source& s, const SourceRepairs* rep, int64_t s0, int64_t s1, float out[2][2])
{
    s0 = std::max<int64_t>(0, s0);
    s1 = std::min<int64_t>(s.frames, s1);
    for (int c = 0; c < 2; ++c) {
        out[c][0] = 0;
        out[c][1] = 0;
    }
    if (s1 <= s0)
        return;
    const int64_t n = s1 - s0;
    const PeakLevel* peaks = rep && !rep->peaks[0].data.empty() ? rep->peaks : s.peaks;
    const PeakLevel* lv = n >= 4096 * 2 ? &peaks[1] : n >= 256 * 2 ? &peaks[0] : nullptr;
    if (lv && lv->blocks() > 0) {
        const int64_t b0 = s0 / lv->blockFrames, b1 = std::min<int64_t>(lv->blocks(), (s1 + lv->blockFrames - 1) / lv->blockFrames);
        for (int c = 0; c < 2; ++c) {
            int mn = 32767, mx = -32768;
            for (int64_t b = b0; b < b1; ++b) {
                mn = std::min<int>(mn, lv->data[size_t(b * 4 + c * 2)]);
                mx = std::max<int>(mx, lv->data[size_t(b * 4 + c * 2 + 1)]);
            }
            out[c][0] = float(mn) / 32767.0f;
            out[c][1] = float(mx) / 32767.0f;
        }
        return;
    }
    const float* d = s.samples();
    const int ch = s.channels;
    for (int c = 0; c < 2; ++c) {
        const int cc = c < ch ? c : 0;
        if (rep) {
            static thread_local std::vector<float> x;
            x.resize(size_t(n));
            readRepaired(s, rep, cc, s0, n, x.data());
            const auto [lo, hi] = std::minmax_element(x.begin(), x.end());
            out[c][0] = *lo;
            out[c][1] = *hi;
            continue;
        }
        float mn = d[s0 * ch + cc], mx = mn;
        for (int64_t f = s0 + 1; f < s1; ++f) {
            const float v = d[f * ch + cc];
            mn = std::min(mn, v);
            mx = std::max(mx, v);
        }
        out[c][0] = mn;
        out[c][1] = mx;
    }
}

// Channel stage: polarity, level and pan, then 1CH. Where L and R are mixed the sum of their
// ranges is shown (the highest it can be).
void throughChannels(const ChainParams& p, const ChainParams::Matrix& stage, float (&mn)[2], float (&mx)[2])
{
    const float inMn[2] = {mn[0], mn[1]}, inMx[2] = {mx[0], mx[1]};
    const float g[2][2] = {{stage.ll, stage.lr}, {stage.rl, stage.rr}};
    for (int c = 0; c < 2; ++c) {
        mn[c] = mx[c] = 0;
        for (int k = 0; k < 2; ++k) {
            mn[c] += std::min(inMn[k] * g[c][k], inMx[k] * g[c][k]);
            mx[c] += std::max(inMn[k] * g[c][k], inMx[k] * g[c][k]);
        }
    }
    if (p.outChannels == 1) {
        float a, b;
        switch (p.monoMode) {
        case MonoMode::Mix: a = 0.5f * (mn[0] + mn[1]); b = 0.5f * (mx[0] + mx[1]); break;
        case MonoMode::Left: a = mn[0]; b = mx[0]; break;
        default: a = mn[1]; b = mx[1]; break;
        }
        if (p.invertMono) { const float t = a; a = -b; b = -t; }
        mn[0] = a;
        mx[0] = b;
    }
}

} // namespace

WaveColumns computeColumns(const RenderPlan& plan, const ChainParams& p, double start, double fpp, int width)
{
    WaveColumns w;
    w.lanes = p.outChannels == 1 ? 1 : 2;
    width = std::max(0, width);
    for (int c = 0; c < 2; ++c) {
        w.mn[c].assign(size_t(width), 0.0f);
        w.mx[c].assign(size_t(width), 0.0f);
    }
    w.missing.assign(size_t(width), 0);
    w.silent.assign(size_t(width), 1);
    const auto& items = plan.items();
    if (items.empty() || fpp <= 0)
        return w;
    const ChainParams::Matrix stage = p.channelMatrix();
    size_t first = 0;
    for (int x = 0; x < width; ++x) {
        const int64_t t0 = int64_t(std::floor(start + x * fpp));
        int64_t t1 = int64_t(std::floor(start + (x + 1) * fpp));
        if (t1 <= t0)
            t1 = t0 + 1;
        if (t0 >= plan.length() || t1 <= 0)
            continue;
        while (first < items.size() && items[first].start + items[first].length + items[first].post <= t0)
            ++first;
        float mn[2] = {0, 0}, mx[2] = {0, 0};
        bool any = false;
        for (size_t i = first; i < items.size(); ++i) {
            const auto& it = items[i];
            const int64_t from = std::max(t0, it.start - it.pre), to = std::min(t1, it.start + it.length + it.post);
            if (it.start - it.pre >= t1)
                break;
            if (from >= to)
                continue;
            if (!it.src) {
                if (it.missing)
                    w.missing[size_t(x)] = 1;
                continue;
            }
            float r[2][2];
            sourceRange(*it.src, it.repairs.get(), it.srcStart + (from - it.start), it.srcStart + (to - it.start), r);
            const float g = float(plan.gainAt(int(i), (from + to) / 2));
            for (int c = 0; c < 2; ++c) {
                const float a = r[c][0] * g, b = r[c][1] * g;
                if (!any) {
                    mn[c] = a;
                    mx[c] = b;
                } else {
                    mn[c] = std::min(mn[c], a);
                    mx[c] = std::max(mx[c], b);
                }
            }
            any = true;
        }
        if (!any)
            continue;
        w.silent[size_t(x)] = 0;
        throughChannels(p, stage, mn, mx);
        for (int c = 0; c < w.lanes; ++c) {
            w.mn[c][size_t(x)] = mn[c];
            w.mx[c][size_t(x)] = mx[c];
        }
    }
    return w;
}

WaveColumns masterColumns(const MasterSound& sound, const RenderPlan& dry, const ChainParams& p, double start, double fpp, int width)
{
    WaveColumns w = computeColumns(dry, p, start, fpp, width); // until the sound is worked out
    const ChainParams::Matrix stage = p.channelMatrix();
    for (int x = 0; x < width; ++x) {
        const int64_t t0 = int64_t(std::floor(start + x * fpp)), t1 = std::max(t0 + 1, int64_t(std::floor(start + (x + 1) * fpp)));
        float mn[2] = {0, 0}, mx[2] = {0, 0};
        if (!sound.range(t0, t1, mn, mx))
            continue;
        w.silent[size_t(x)] = mn[0] == 0 && mn[1] == 0 && mx[0] == 0 && mx[1] == 0;
        throughChannels(p, stage, mn, mx);
        for (int c = 0; c < w.lanes; ++c) {
            w.mn[c][size_t(x)] = mn[c];
            w.mx[c][size_t(x)] = mx[c];
        }
    }
    return w;
}

} // namespace tc
