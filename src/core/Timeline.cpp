// SPDX-License-Identifier: GPL-3.0-only
#include "Timeline.h"

#include "../dsp/Automation.h"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace tc {

double fadeCurve(FadeShape shape, double x)
{
    x = std::clamp(x, 0.0, 1.0);
    switch (shape) {
    case FadeShape::Linear: return x;
    case FadeShape::EqualPower: return std::sin(x * std::numbers::pi / 2.0);
    case FadeShape::Fast: return 1.0 - (1.0 - x) * (1.0 - x);
    case FadeShape::Slow: return x * x;
    case FadeShape::SCurve: return 0.5 - 0.5 * std::cos(x * std::numbers::pi);
    }
    return x;
}

QString fadeShapeName(FadeShape shape)
{
    switch (shape) {
    case FadeShape::Linear: return QCoreApplication::translate("tc", "Linear");
    case FadeShape::EqualPower: return QCoreApplication::translate("tc", "Equal power");
    case FadeShape::Fast: return QCoreApplication::translate("tc", "Fast");
    case FadeShape::Slow: return QCoreApplication::translate("tc", "Slow");
    case FadeShape::SCurve: return QCoreApplication::translate("tc", "S-curve");
    }
    return {};
}

int64_t totalLength(const ClipList& clips)
{
    int64_t n = 0;
    for (const Clip& c : clips)
        n += c.length;
    return n;
}

int64_t clipStart(const ClipList& clips, int index)
{
    int64_t t = 0;
    for (int i = 0; i < index && i < int(clips.size()); ++i)
        t += clips[size_t(i)].length;
    return t;
}

int clipAt(const ClipList& clips, int64_t t)
{
    int64_t start = 0;
    for (int i = 0; i < int(clips.size()); ++i) {
        if (t < start + clips[size_t(i)].length)
            return i;
        start += clips[size_t(i)].length;
    }
    return int(clips.size());
}

namespace {

// Timeline position of `srcFrame` of `source` in `clips`, nearest `near`; -1 when it is not there.
int64_t locate(const ClipList& clips, int source, int64_t srcFrame, int64_t near)
{
    int64_t pos = 0, best = -1;
    for (const Clip& c : clips) {
        if (c.source == source && srcFrame >= c.srcStart && srcFrame < c.srcStart + c.length) {
            const int64_t p = pos + (srcFrame - c.srcStart);
            if (best < 0 || std::llabs(p - near) < std::llabs(best - near))
                best = p;
        }
        pos += c.length;
    }
    return best;
}

} // namespace

int64_t remapPosition(const ClipList& before, const ClipList& after, int64_t t)
{
    if (before == after)
        return t;
    const int64_t lenB = totalLength(before), lenA = totalLength(after);
    if (t <= 0)
        return 0;
    if (t >= lenB)
        return lenA;
    const int i = clipAt(before, t);
    const int64_t start = clipStart(before, i);
    const Clip& c = before[size_t(i)];
    if (c.source >= 0) {
        const int64_t p = locate(after, c.source, c.srcStart + (t - start), t);
        if (p >= 0)
            return p;
    }
    if (lenA == lenB) // replaced in place (made silent): the position stays
        return t;
    if (c.block == kGapBlock && start > 0) // as far after the sound before the gap as it was
        return std::min(remapPosition(before, after, start) + (t - start), lenA);
    // The sound at t is gone: just after the last sound before it that is still there
    // (an edit keeps the start of a clip when it removes only part of it).
    int64_t pos = start;
    for (int j = i; j >= 0; --j) {
        const Clip& b = before[size_t(j)];
        if (j < i)
            pos -= b.length;
        const int64_t limit = j == i ? t - start : b.length; // frames of b before t
        if (b.source < 0 || limit <= 0 || locate(after, b.source, b.srcStart, pos) < 0)
            continue;
        int64_t lo = 0, hi = limit; // frame lo is there; frame hi is not (or is t)
        while (hi - lo > 1) {
            const int64_t m = (lo + hi) / 2;
            (locate(after, b.source, b.srcStart + m, pos + m) >= 0 ? lo : hi) = m;
        }
        return locate(after, b.source, b.srcStart + lo, pos + lo) + 1;
    }
    return std::min(t, lenA);
}

int splitAt(ClipList& clips, int64_t t)
{
    int64_t start = 0;
    for (int i = 0; i < int(clips.size()); ++i) {
        Clip& c = clips[size_t(i)];
        if (t == start)
            return i;
        if (t < start + c.length) {
            const int64_t leftLen = t - start;
            Clip right = c;
            right.srcStart += leftLen;
            right.length -= leftLen;
            right.xfade = right.xTrimBefore = right.xTrim = 0;
            // The fade curves continue across the split.
            if (c.fadeIn > 0 && c.fadeInOffset + leftLen < c.fadeIn)
                right.fadeInOffset = c.fadeInOffset + leftLen;
            else
                right.fadeIn = right.fadeInOffset = 0;
            if (c.fadeOut > 0 && c.fadeOutOffset + right.length < c.fadeOut)
                c.fadeOutOffset += right.length;
            else
                c.fadeOut = c.fadeOutOffset = 0;
            c.length = leftLen;
            clips.insert(clips.begin() + i + 1, right);
            return i + 1;
        }
        start += c.length;
    }
    return int(clips.size());
}

ClipList extract(const ClipList& clips, int64_t a, int64_t b)
{
    ClipList tmp = clips;
    splitAt(tmp, a);
    splitAt(tmp, b);
    const int ia = splitAt(tmp, a);
    const int ib = splitAt(tmp, b);
    ClipList out(tmp.begin() + ia, tmp.begin() + std::max(ia, ib));
    if (!out.empty())
        out.front().xfade = out.front().xTrimBefore = out.front().xTrim = 0;
    return out;
}

void erase(ClipList& clips, int64_t a, int64_t b)
{
    if (b <= a)
        return;
    splitAt(clips, a);
    splitAt(clips, b);
    const int ia = splitAt(clips, a);
    const int ib = splitAt(clips, b);
    clips.erase(clips.begin() + ia, clips.begin() + ib);
    if (ia < int(clips.size())) // it has another clip before it now
        clips[size_t(ia)].xTrimBefore = clips[size_t(ia)].xTrim = 0;
}

void insert(ClipList& clips, int64_t t, const ClipList& piece)
{
    if (const int64_t end = totalLength(clips); t > end) { // after the end: empty space up to there
        Clip gap{-1, 0, t - end};
        gap.block = kGapBlock;
        clips.push_back(gap);
    }
    const int i = splitAt(clips, t);
    if (i < int(clips.size()))
        clips[size_t(i)].xTrimBefore = clips[size_t(i)].xTrim = 0;
    clips.insert(clips.begin() + i, piece.begin(), piece.end());
}

void mergeAdjacent(ClipList& clips)
{
    for (size_t i = 1; i < clips.size();) {
        Clip& a = clips[i - 1];
        const Clip& b = clips[i];
        const bool continues = a.source == b.source && (a.source < 0 || b.srcStart == a.srcStart + a.length);
        // A fade-in that runs past a's end must go on in b; otherwise b has none.
        const bool aFadeInGoesOn = a.fadeIn > 0 && a.fadeInOffset + a.length < a.fadeIn;
        const bool fadeInOk = aFadeInGoesOn
            ? (b.fadeIn == a.fadeIn && b.fadeInOffset == a.fadeInOffset + a.length && b.fadeInShape == a.fadeInShape)
            : b.fadeIn == 0;
        // A fade-out that starts before b must come from a; otherwise a has none.
        const bool bFadeOutFromBefore = b.fadeOut > 0 && b.fadeOutOffset + b.length < b.fadeOut;
        const bool fadeOutOk = bFadeOutFromBefore
            ? (a.fadeOut == b.fadeOut && a.fadeOutOffset == b.fadeOutOffset + b.length && a.fadeOutShape == b.fadeOutShape)
            : a.fadeOut == 0;
        const auto lanes = [](const Clip& c) { return c.follow.lanes && !c.follow.lanes->empty(); };
        const bool together = a.source < 0 || (!lanes(a) && !lanes(b)) || (a.follow.lanes == b.follow.lanes && a.follow.shift == b.follow.shift);
        if (continues && together && a.block == b.block && a.gainDb == b.gainDb && fadeInOk && fadeOutOk && b.xfade == 0) {
            a.length += b.length;
            a.fadeOut = b.fadeOut;
            a.fadeOutOffset = b.fadeOutOffset;
            a.fadeOutShape = b.fadeOutShape;
            clips.erase(clips.begin() + long(i));
        } else {
            ++i;
        }
    }
}

void treatJoin(ClipList& clips, int64_t t, const JoinSettings& js)
{
    const int i = splitAt(clips, t);
    if (i <= 0 || i >= int(clips.size()))
        return;
    Clip& a = clips[size_t(i - 1)];
    Clip& b = clips[size_t(i)];
    if (a.block == kGapBlock || b.block == kGapBlock) // nothing to join with
        return;
    switch (js.mode) {
    case JoinMode::None:
        break;
    case JoinMode::Crossfade:
        b.xfade = js.frames;
        break;
    case JoinMode::Fades:
        a.fadeOut = std::min(js.frames, a.length);
        a.fadeOutOffset = 0;
        a.fadeOutShape = js.shape;
        b.fadeIn = std::min(js.frames, b.length);
        b.fadeInOffset = 0;
        b.fadeInShape = js.shape;
        break;
    }
}

void restoreJoin(ClipList& clips, int i)
{
    if (i <= 0 || i >= int(clips.size()))
        return;
    Clip& a = clips[size_t(i - 1)];
    Clip& b = clips[size_t(i)];
    a.length += b.xTrimBefore;
    b.srcStart -= b.xTrim;
    b.length += b.xTrim;
    b.xfade = b.xTrimBefore = b.xTrim = 0;
    b.xShape = -1;
}

int64_t setJoin(ClipList& clips, int i, int64_t frames, const SourceMap& sources)
{
    if (i <= 0 || i >= int(clips.size()) || clips[size_t(i)].block == kGapBlock || clips[size_t(i - 1)].block == kGapBlock)
        return 0;
    restoreJoin(clips, i);
    Clip& a = clips[size_t(i - 1)];
    Clip& b = clips[size_t(i)];
    const int64_t half = std::min({frames / 2, a.length / 3, b.length / 3});
    if (half < 1)
        return 0;
    const auto s = sources.find(a.source);
    const int64_t beyond = a.source >= 0 && s != sources.end() && s->second ? s->second->frames - (a.srcStart + a.length) : half;
    b.xTrimBefore = std::max<int64_t>(0, half - std::max<int64_t>(0, beyond));
    b.xTrim = b.source >= 0 ? std::max<int64_t>(0, half - b.srcStart) : 0;
    a.length -= b.xTrimBefore;
    b.srcStart += b.xTrim;
    b.length -= b.xTrim;
    b.xfade = half * 2;
    return b.xfade;
}

static void rangeIndices(ClipList& clips, int64_t a, int64_t b, int* ia, int* ib)
{
    splitAt(clips, a);
    splitAt(clips, b);
    *ia = splitAt(clips, a);
    *ib = splitAt(clips, b);
}

void fadeInRange(ClipList& clips, int64_t a, int64_t b, FadeShape shape)
{
    if (b <= a)
        return;
    int ia, ib;
    rangeIndices(clips, a, b, &ia, &ib);
    int64_t t = a;
    for (int i = ia; i < ib; ++i) {
        Clip& c = clips[size_t(i)];
        c.fadeIn = b - a;
        c.fadeInOffset = t - a;
        c.fadeInShape = shape;
        t += c.length;
    }
}

void fadeOutRange(ClipList& clips, int64_t a, int64_t b, FadeShape shape)
{
    if (b <= a)
        return;
    int ia, ib;
    rangeIndices(clips, a, b, &ia, &ib);
    int64_t t = a;
    for (int i = ia; i < ib; ++i) {
        Clip& c = clips[size_t(i)];
        t += c.length;
        c.fadeOut = b - a;
        c.fadeOutOffset = b - t;
        c.fadeOutShape = shape;
    }
}

void clearFades(ClipList& clips, int64_t a, int64_t b)
{
    int64_t t = 0;
    for (Clip& c : clips) {
        if (t < b && t + c.length > a) {
            c.fadeIn = c.fadeInOffset = c.fadeOut = c.fadeOutOffset = 0;
            c.xfade = 0; // what was laid over stays off: the length does not change
            c.xTrimBefore = c.xTrim = 0;
        }
        t += c.length;
    }
}

void gainRange(ClipList& clips, int64_t a, int64_t b, double addDb)
{
    if (b <= a)
        return;
    int ia, ib;
    rangeIndices(clips, a, b, &ia, &ib);
    for (int i = ia; i < ib; ++i)
        clips[size_t(i)].gainDb = std::clamp(clips[size_t(i)].gainDb + addDb, -96.0, 48.0);
}

// ---------------------------------------------------------------- RenderPlan

RenderPlan::RenderPlan(const ClipList& clips, const SourceMap& sources, FadeShape crossfadeShape, const RepairsPtr& repairs)
    : m_xShape(crossfadeShape)
{
    int64_t t = 0;
    for (const Clip& c : clips) {
        if (c.length <= 0)
            continue;
        Item it;
        auto found = sources.find(c.source);
        if (c.source >= 0 && found != sources.end())
            it.src = found->second;
        if (it.src && repairs)
            if (const auto rep = repairs->find(c.source); rep != repairs->end())
                it.repairs = rep->second;
        it.sourceId = c.source;
        it.block = c.block;
        it.missing = c.source >= 0 && !it.src;
        it.start = t;
        it.srcStart = c.srcStart;
        it.length = c.length;
        if (it.src) // never read past the source (a project opened with a shorter file)
            it.length = std::max<int64_t>(0, std::min(it.length, it.src->frames - it.srcStart));
        it.fadeIn = c.fadeIn;
        it.fadeInOffset = std::clamp<int64_t>(c.fadeInOffset, 0, c.fadeIn);
        it.fadeOut = c.fadeOut;
        it.fadeOutOffset = std::clamp<int64_t>(c.fadeOutOffset, 0, c.fadeOut);
        it.fadeInShape = c.fadeInShape;
        it.fadeOutShape = c.fadeOutShape;
        it.gain = std::pow(10.0, c.gainDb / 20.0);
        // Crossfade with the previous item, using material beyond the cut points.
        if (!m_items.empty() && c.xfade > 1) {
            Item& p = m_items.back();
            constexpr int64_t kInf = std::numeric_limits<int64_t>::max() / 4;
            const int64_t afterPrev = p.src ? p.src->frames - (p.srcStart + p.length) : kInf;
            const int64_t beforeThis = it.src ? it.srcStart : kInf;
            // Blocks laid over each other may fade over all they have in common
            const bool laid = c.xTrimBefore > 0 && c.xTrim > 0;
            const int64_t h = std::min({c.xfade / 2, afterPrev, beforeThis, laid ? p.length - p.pre : p.length / 2, laid ? c.length : c.length / 2});
            if (h > 0) {
                p.post = h;
                it.pre = h;
                // The same sound on both sides: the two gains have to add up to one
                const bool runsOn = it.src && p.src == it.src && it.srcStart == p.srcStart + p.length;
                p.postShape = it.preShape = runsOn ? FadeShape::Linear : c.xShape >= 0 ? FadeShape(std::min(c.xShape, kFadeShapeCount - 1)) : m_xShape;
            }
        }
        m_items.push_back(it);
        t += c.length; // the timeline keeps the clip's length even if the source is short
    }
    m_length = t;
    findEnds();
}

void RenderPlan::findEnds()
{
    m_ends.clear();
    m_ends.reserve(m_items.size());
    for (const Item& it : m_items) // overlaps: the furthest so far, so that they stay sorted
        m_ends.push_back(std::max(m_ends.empty() ? 0 : m_ends.back(), it.start + it.length + it.post));
}

RenderPlan RenderPlan::subset(const std::function<bool(const Item&)>& keep) const
{
    RenderPlan p = *this;
    std::erase_if(p.m_items, [&](const Item& it) { return !keep(it); });
    p.findEnds();
    return p;
}

RenderPlan RenderPlan::together(const std::vector<std::shared_ptr<const RenderPlan>>& plans, const std::function<double(int, const Item&)>& gain)
{
    RenderPlan p;
    for (size_t k = 0; k < plans.size(); ++k) {
        for (Item it : plans[k]->m_items) {
            it.gain *= gain(int(k), it);
            if (it.gain != 0)
                p.m_items.push_back(std::move(it));
        }
        p.m_length = std::max(p.m_length, plans[k]->m_length);
        p.m_xShape = plans[k]->m_xShape;
    }
    std::stable_sort(p.m_items.begin(), p.m_items.end(), [](const Item& a, const Item& b) { return a.start - a.pre < b.start - b.pre; });
    p.findEnds();
    return p;
}

RenderPlan RenderPlan::withRepairs(const RepairsPtr& repairs) const
{
    RenderPlan p = *this;
    for (Item& it : p.m_items) {
        it.repairs = nullptr;
        if (it.src && repairs)
            if (const auto rep = repairs->find(it.sourceId); rep != repairs->end())
                it.repairs = rep->second;
    }
    return p;
}

double RenderPlan::gainAt(int i, int64_t t) const
{
    const Item& it = m_items[size_t(i)];
    double g = it.gain;
    const int64_t rel = t - it.start;
    if (it.fadeIn > 0 && rel + it.fadeInOffset < it.fadeIn)
        g *= fadeCurve(it.fadeInShape, double(rel + it.fadeInOffset) / double(it.fadeIn));
    const int64_t toEnd = it.start + it.length - t; // 1 at the last frame
    if (it.fadeOut > 0 && toEnd + it.fadeOutOffset <= it.fadeOut)
        g *= fadeCurve(it.fadeOutShape, double(toEnd + it.fadeOutOffset - 1) / double(it.fadeOut));
    if (it.pre > 0 && rel < it.pre) {
        const double u = double(rel + it.pre) / double(2 * it.pre);
        g *= fadeCurve(it.preShape, u);
    }
    if (it.post > 0 && toEnd <= it.post) {
        const double u = double(it.post - toEnd) / double(2 * it.post);
        g *= fadeCurve(it.postShape, 1.0 - u);
    }
    return g;
}

void RenderPlan::render(int64_t pos, int frames, float* L, float* R) const
{
    std::fill(L, L + frames, 0.0f);
    std::fill(R, R + frames, 0.0f);
    if (m_items.empty() || frames <= 0)
        return;
    const int64_t endPos = pos + frames;
    size_t i = size_t(std::upper_bound(m_ends.begin(), m_ends.end(), pos) - m_ends.begin());
    for (; i < m_items.size(); ++i) {
        const Item& it = m_items[i];
        const int64_t from = std::max(pos, it.start - it.pre);
        const int64_t to = std::min(endPos, it.start + it.length + it.post);
        if (it.start - it.pre >= endPos)
            break;
        if (from >= to || !it.src)
            continue;
        const Source& s = *it.src;
        const float* d = s.samples();
        const int ch = s.channels;
        // Frames with a constant gain (no fade or crossfade) are copied without the curve.
        const int64_t plainFrom = it.start + std::max(it.fadeIn > 0 ? it.fadeIn - it.fadeInOffset : 0, it.pre);
        const int64_t plainTo = it.start + it.length - std::max(it.fadeOut > 0 ? it.fadeOut - it.fadeOutOffset : 0, it.post);
        const float gain = float(it.gain);
        for (int64_t t = from; t < to; ++t) {
            const int64_t sf = it.srcStart + (t - it.start);
            if (sf < 0 || sf >= s.frames)
                continue;
            const float g = (t >= plainFrom && t < plainTo) ? gain : float(gainAt(int(i), t));
            const size_t o = size_t(t - pos);
            if (ch == 2) {
                L[o] += d[sf * 2] * g;
                R[o] += d[sf * 2 + 1] * g;
            } else {
                const float v = d[sf] * g;
                L[o] += v;
                R[o] += v;
            }
        }
        // Repaired samples: the difference to the source is added
        for (int c = 0; it.repairs && c < ch; ++c) {
            const auto& list = it.repairs->ch[c];
            const int64_t s0 = it.srcStart + (from - it.start), s1 = std::min(s.frames, it.srcStart + (to - it.start));
            for (size_t k = it.repairs->firstAfter(c, s0); k < list.size() && list[k].start < s1; ++k)
                for (int64_t sf = std::max<int64_t>({0, s0, list[k].start}); sf < std::min(s1, list[k].end()); ++sf) {
                    const int64_t t = it.start + (sf - it.srcStart);
                    const float g = (t >= plainFrom && t < plainTo) ? gain : float(gainAt(int(i), t));
                    const float v = (list[k].samples[size_t(sf - list[k].start)] - d[sf * ch + c]) * g;
                    const size_t o = size_t(t - pos);
                    if (c == 0) L[o] += v;
                    if (c == 1 || ch == 1) R[o] += v;
                }
            if (it.repairs->dc[c].empty())
                continue;
            for (int64_t sf = std::max<int64_t>(0, s0); sf < s1; ++sf) { // DC offset
                const int64_t t = it.start + (sf - it.srcStart);
                const float g = (t >= plainFrom && t < plainTo) ? gain : float(gainAt(int(i), t));
                const float v = it.repairs->dcAt(c, sf) * g;
                const size_t o = size_t(t - pos);
                if (c == 0) L[o] -= v;
                if (c == 1 || ch == 1) R[o] -= v;
            }
        }
    }
}

} // namespace tc
