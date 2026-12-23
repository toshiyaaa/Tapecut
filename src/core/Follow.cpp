// SPDX-License-Identifier: GPL-3.0-only
#include "Follow.h"

#include <algorithm>
#include <set>

namespace tc {

void stampLanes(ClipList& clips, const AutoLanesPtr& lanes)
{
    static const AutoLanesPtr none = std::make_shared<AutoLanes>(); // known to be under no lane
    int64_t at = 0;
    for (Clip& c : clips) {
        c.follow = {lanes ? lanes : none, at - c.srcStart, c.block};
        at += c.length;
    }
}

namespace {
struct Run { // clips that lie as they lay before
    int64_t start = 0, length = 0, was = 0;
    const AutoLanes* lanes = nullptr; // null: new sound
    int blockWas = 0, block = 0;
};
} // namespace

void followClips(ClipList& clips, AutoLanesPtr& lanes, const ChainParams& params, const BlockData& blocks)
{
    std::vector<Run> runs;
    int64_t at = 0;
    bool any = lanes && !lanes->empty();
    for (const Clip& c : clips) {
        Run r{at, c.length, c.srcStart + c.follow.shift, c.follow.lanes.get(), c.follow.block, c.block};
        at += c.length;
        any = any || (r.lanes && !r.lanes->empty());
        if (!runs.empty()) {
            Run& b = runs.back();
            if (b.lanes == r.lanes && (!r.lanes || b.was + b.length == r.was) && b.blockWas == r.blockWas && b.block == r.block) {
                b.length += r.length;
                continue;
            }
        }
        runs.push_back(r);
    }
    const bool still = std::all_of(runs.begin(), runs.end(), [&](const Run& r) { return r.lanes == lanes.get() && r.was == r.start && r.blockWas == r.block; });
    if (!any || (still && lanes)) {
        if (!any)
            lanes = nullptr;
        stampLanes(clips, lanes);
        return;
    }
    // What there is: lanes of the deck, lanes of its blocks
    std::vector<std::pair<int, int>> keys; // block, param
    const auto want = [&](int block, int param) {
        if (std::find(keys.begin(), keys.end(), std::pair(block, param)) == keys.end())
            keys.push_back({block, param});
    };
    if (lanes)
        for (const AutoLane& l : *lanes)
            if (l.block == 0)
                want(0, l.param);
    for (const Run& r : runs)
        if (r.lanes)
            for (const AutoLane& l : *r.lanes) {
                if (l.block == 0)
                    want(0, l.param);
                else if (l.block == r.blockWas && r.block > 0)
                    want(r.block, l.param);
            }
    auto out = std::make_shared<AutoLanes>();
    for (const auto& [block, param] : keys) {
        const AutoParam& info = autoParams()[size_t(param)];
        const Block* b = block > 0 ? blocks.find(block) : nullptr;
        if (block > 0 && (!b || !b->fx))
            continue;
        const AutoLane* own = findLane(lanes.get(), block, param);
        AutoLane lane;
        lane.param = param;
        lane.block = block;
        bool known = own != nullptr;
        if (own)
            lane.on = own->on;
        std::vector<CutPoint> points;
        std::vector<Run> parts; // for the deck the blocks do not matter
        for (const Run& r : runs) {
            if (block > 0 && r.block != block)
                continue;
            if (!parts.empty() && r.lanes && parts.back().lanes == r.lanes && parts.back().start + parts.back().length == r.start &&
                parts.back().was + parts.back().length == r.was && (block == 0 || parts.back().blockWas == r.blockWas))
                parts.back().length += r.length;
            else
                parts.push_back(r);
        }
        for (const Run& r : parts) {
            if (!r.lanes)
                continue;
            const AutoLane* l = findLane(r.lanes, block > 0 ? r.blockWas : 0, param);
            if (l && !l->points.empty()) {
                if (!known)
                    lane.on = l->on;
                known = true;
                for (CutPoint p : cutLane(*l, r.was, r.was + r.length)) {
                    p.p.at += r.start - r.was;
                    points.push_back(p);
                }
            } else { // it was not automated there: the setting
                const double v = info.get(b ? *b->fx : params);
                const AutoCurve c = info.isSwitch ? AutoCurve::Step : AutoCurve::Line;
                points.push_back({{r.start, v, c, 0}, true});
                points.push_back({{r.start + r.length, v, c, 0}, true});
            }
        }
        lane.points = joinCuts(points, info);
        if (!lane.points.empty())
            out->push_back(std::move(lane));
    }
    if (out->empty())
        lanes = nullptr;
    else if (!lanes || *lanes != *out)
        lanes = out;
    stampLanes(clips, lanes);
}

} // namespace tc
