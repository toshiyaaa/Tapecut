// SPDX-License-Identifier: GPL-3.0-only
#include "Repair.h"

#include <algorithm>
#include <cmath>

namespace tc {

size_t SourceRepairs::firstAfter(int c, int64_t f) const
{
    const auto& v = ch[c];
    return size_t(std::partition_point(v.begin(), v.end(), [f](const RepairPatch& p) { return p.end() <= f; }) - v.begin());
}

void readRepaired(const Source& s, const SourceRepairs* r, int channel, int64_t from, int64_t frames, float* out)
{
    const float* d = s.samples();
    const int ch = s.channels, c = channel < ch ? channel : 0;
    for (int64_t i = 0; i < frames; ++i) {
        const int64_t f = from + i;
        out[i] = f >= 0 && f < s.frames ? d[f * ch + c] : 0.0f;
    }
    if (!r)
        return;
    const auto& v = r->ch[c];
    for (size_t k = r->firstAfter(c, from); k < v.size() && v[k].start < from + frames; ++k)
        for (int64_t f = std::max(from, v[k].start), e = std::min({from + frames, v[k].end(), s.frames}); f < e; ++f)
            out[f - from] = v[k].samples[size_t(f - v[k].start)];
}

static void sortPatches(std::vector<RepairPatch>& v)
{
    std::sort(v.begin(), v.end(), [](const RepairPatch& a, const RepairPatch& b) { return a.start < b.start; });
}

// Recomputes the peak blocks touched by the source frames [a, b).
static void updatePeaks(SourceRepairs& r, const Source& s, int64_t a, int64_t b)
{
    std::vector<float> x;
    for (int c = 0; c < 2; ++c) {
        PeakLevel& l0 = r.peaks[0];
        for (int64_t k = a / l0.blockFrames; k <= (b - 1) / l0.blockFrames && k < l0.blocks(); ++k) {
            const int64_t from = k * l0.blockFrames, n = std::min<int64_t>(l0.blockFrames, s.frames - from);
            if (n <= 0)
                break;
            x.resize(size_t(n));
            readRepaired(s, &r, c, from, n, x.data());
            const auto [mn, mx] = std::minmax_element(x.begin(), x.end());
            l0.data[size_t(k * 4 + c * 2)] = int16_t(std::clamp(std::floor(*mn * 32767.0f), -32768.0f, 32767.0f));
            l0.data[size_t(k * 4 + c * 2 + 1)] = int16_t(std::clamp(std::ceil(*mx * 32767.0f), -32768.0f, 32767.0f));
        }
        PeakLevel& l1 = r.peaks[1];
        for (int64_t k = a / l1.blockFrames; k <= (b - 1) / l1.blockFrames && k < l1.blocks(); ++k) {
            int16_t mn = 32767, mx = -32768;
            for (int64_t j = k * 16; j < std::min(k * 16 + 16, l0.blocks()); ++j) {
                mn = std::min(mn, l0.data[size_t(j * 4 + c * 2)]);
                mx = std::max(mx, l0.data[size_t(j * 4 + c * 2 + 1)]);
            }
            l1.data[size_t(k * 4 + c * 2)] = mn;
            l1.data[size_t(k * 4 + c * 2 + 1)] = mx;
        }
    }
}

static void buildAllPeaks(SourceRepairs& r, const Source& s)
{
    r.peaks[0] = s.peaks[0];
    r.peaks[1] = s.peaks[1];
    for (const auto& v : r.ch)
        for (const RepairPatch& p : v)
            updatePeaks(r, s, p.start, p.end());
}

RepairsPtr addRepairs(const RepairsPtr& old, const SourceMap& sources, const std::map<int, std::vector<RepairPatch>>& patches)
{
    auto map = old ? std::make_shared<RepairMap>(*old) : std::make_shared<RepairMap>();
    for (const auto& [id, list] : patches) {
        auto it = map->find(id);
        auto r = it != map->end() ? std::make_shared<SourceRepairs>(*it->second) : std::make_shared<SourceRepairs>();
        for (int c = 0; c < 2; ++c) {
            std::vector<RepairPatch> add;
            for (const RepairPatch& p : list)
                if (p.channel == c && !p.samples.empty())
                    add.push_back(p);
            if (add.empty())
                continue;
            // Old ones first: where patches overlap, the joined patch takes the new samples.
            std::vector<std::pair<RepairPatch, bool>> all;
            for (RepairPatch& p : r->ch[c]) all.push_back({std::move(p), false});
            for (RepairPatch& p : add) all.push_back({std::move(p), true});
            std::stable_sort(all.begin(), all.end(), [](const auto& a, const auto& b) { return a.first.start < b.first.start; });
            std::vector<RepairPatch> out;
            std::vector<char> isNew; // per sample of the last joined patch
            for (auto& [p, fresh] : all) {
                if (out.empty() || p.start >= out.back().end()) {
                    isNew.assign(p.samples.size(), fresh);
                    out.push_back(std::move(p));
                    continue;
                }
                RepairPatch& q = out.back();
                const size_t off = size_t(p.start - q.start), need = off + p.samples.size();
                const size_t had = q.samples.size();
                if (need > had) {
                    q.samples.resize(need);
                    isNew.resize(need, 0);
                }
                for (size_t i = 0; i < p.samples.size(); ++i)
                    if (off + i >= had || fresh || !isNew[off + i]) {
                        q.samples[off + i] = p.samples[i];
                        isNew[off + i] = fresh;
                    }
            }
            r->ch[c] = std::move(out);
        }
        const auto src = sources.find(id);
        if (src != sources.end() && src->second) {
            if (r->peaks[0].data.empty())
                buildAllPeaks(*r, *src->second);
            else
                for (const RepairPatch& p : list)
                    if (!p.samples.empty())
                        updatePeaks(*r, *src->second, p.start, p.end());
        }
        (*map)[id] = r;
    }
    return map;
}

RepairsPtr removeRepairs(const RepairsPtr& old, const SourceMap& sources,
                         const std::map<int, std::vector<std::pair<int64_t, int64_t>>>& ranges, int64_t* removed)
{
    int64_t n = 0;
    auto map = old ? std::make_shared<RepairMap>(*old) : std::make_shared<RepairMap>();
    for (const auto& [id, list] : ranges) {
        const auto it = map->find(id);
        if (it == map->end())
            continue;
        auto r = std::make_shared<SourceRepairs>(*it->second);
        const int64_t before = r->count();
        for (auto& v : r->ch)
            std::erase_if(v, [&list](const RepairPatch& p) {
                return std::any_of(list.begin(), list.end(), [&p](const auto& x) { return p.start < x.second && p.end() > x.first; });
            });
        if (r->count() == before)
            continue;
        n += before - r->count();
        if (r->count() == 0) {
            map->erase(it);
            continue;
        }
        const auto src = sources.find(id);
        if (src != sources.end() && src->second)
            buildAllPeaks(*r, *src->second);
        it->second = r;
    }
    if (removed)
        *removed = n;
    return map->empty() ? nullptr : RepairsPtr(map);
}

RepairsPtr withPeaks(const RepairsPtr& r, const SourceMap& sources)
{
    if (!r)
        return r;
    auto map = std::make_shared<RepairMap>(*r);
    bool any = false;
    for (auto& [id, rep] : *map) {
        const auto src = sources.find(id);
        if (!rep->peaks[0].data.empty() || src == sources.end() || !src->second)
            continue;
        auto x = std::make_shared<SourceRepairs>(*rep);
        for (auto& v : x->ch)
            sortPatches(v);
        buildAllPeaks(*x, *src->second);
        rep = x;
        any = true;
    }
    return any ? RepairsPtr(map) : r;
}

} // namespace tc
