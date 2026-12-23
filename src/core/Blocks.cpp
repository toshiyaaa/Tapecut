// SPDX-License-Identifier: GPL-3.0-only
#include "Blocks.h"

#include <QRegularExpression>

#include <algorithm>
#include <map>
#include <set>

namespace tc {

namespace {
bool has(const std::vector<int>& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); }

template <typename List>
auto findIn(List& list, int id) -> decltype(&list.front())
{
    for (auto& x : list)
        if (x.id == id)
            return &x;
    return nullptr;
}

template <typename List>
int nextId(const List& list)
{
    int id = 1;
    for (const auto& x : list)
        id = std::max(id, x.id + 1);
    return id;
}

// "name", "name (2)", "name (3)" ...
QString uniqueName(const BlockData& data, const QString& wanted)
{
    const auto taken = [&](const QString& n) {
        return std::any_of(data.blocks.begin(), data.blocks.end(), [&](const Block& b) { return b.name == n; });
    };
    if (!taken(wanted))
        return wanted;
    static const QRegularExpression number(QStringLiteral(" \\(\\d+\\)$"));
    QString base = wanted;
    base.remove(number);
    for (int n = 2;; ++n)
        if (const QString s = QStringLiteral("%1 (%2)").arg(base).arg(n); !taken(s))
            return s;
}
} // namespace

const Block* BlockData::find(int id) const { return findIn(blocks, id); }
Block* BlockData::find(int id) { return findIn(blocks, id); }
const BlockGroup* BlockData::group(int id) const { return findIn(groups, id); }
BlockGroup* BlockData::group(int id) { return findIn(groups, id); }

std::vector<BlockSpan> blockSpans(const ClipList& clips)
{
    std::vector<BlockSpan> out;
    int64_t t = 0;
    for (int i = 0; i < int(clips.size()); ++i) {
        const Clip& c = clips[size_t(i)];
        if (c.block == kGapBlock) {
            t += c.length;
            continue;
        }
        if (out.empty() || out.back().id != c.block || out.back().last != i)
            out.push_back({c.block, i, i, t, t});
        t += c.length;
        out.back().last = i + 1;
        out.back().to = t;
    }
    return out;
}

const BlockSpan* spanOf(const std::vector<BlockSpan>& spans, int id)
{
    for (const BlockSpan& s : spans)
        if (s.id == id)
            return &s;
    return nullptr;
}

int blockAt(const ClipList& clips, int64_t t)
{
    if (clips.empty())
        return 0;
    return std::max(0, clips[size_t(std::min(clipAt(clips, std::max<int64_t>(0, t)), int(clips.size()) - 1))].block);
}

bool gapAt(const ClipList& clips, int64_t t, int64_t* from, int64_t* to)
{
    int64_t pos = 0;
    for (size_t i = 0; i < clips.size();) {
        const int64_t start = pos;
        const bool gap = clips[i].block == kGapBlock;
        while (i < clips.size() && (clips[i].block == kGapBlock) == gap)
            pos += clips[i++].length;
        if (t >= start && t < pos) {
            *from = start;
            *to = pos;
            return gap;
        }
    }
    return false;
}

bool closeGaps(ClipList& clips, int64_t a, int64_t b)
{
    ClipList out;
    int64_t t = 0;
    for (const Clip& c : clips) {
        if (c.block != kGapBlock || t + c.length <= a || t >= b)
            out.push_back(c);
        t += c.length;
    }
    const bool any = out.size() != clips.size();
    clips = std::move(out);
    return any;
}

int addBlock(BlockData& data, const QString& name, int group, int color)
{
    Block b;
    b.id = nextId(data.blocks);
    b.name = uniqueName(data, name);
    b.color = color >= 0 ? color % kBlockColors : data.blocks.empty() ? 0 : (data.blocks.back().color + 1) % kBlockColors;
    b.group = group;
    data.blocks.push_back(b);
    return b.id;
}

void tidyBlocks(ClipList& clips, BlockData& data, const SourceName& name)
{
    while (!clips.empty() && clips.back().block == kGapBlock) // the program ends with its last block
        clips.pop_back();
    if (clips.empty())
        return;
    if (std::all_of(clips.begin(), clips.end(), [](const Clip& c) { return c.block == 0; })) {
        int id = 0, source = -1;
        for (Clip& c : clips) {
            if (id == 0 || (c.source >= 0 && c.source != source)) {
                if (id == 0 || source >= 0)
                    id = addBlock(data, name(c.source));
                source = c.source;
            }
            c.block = id;
        }
        return;
    }
    std::set<int> done;
    int was = 0, now = 0; // the id of the clip before: as it came, as it is
    for (size_t i = 0; i < clips.size(); ++i) {
        Clip& c = clips[i];
        if (c.block == kGapBlock) {
            was = now = kGapBlock;
            c = Clip{-1, 0, c.length};
            c.block = kGapBlock;
            continue;
        }
        if (c.block == 0 && now != kGapBlock) { // goes with the one before it, at the very beginning with the one after
            if (i > 0) {
                c.block = now;
                continue;
            }
            for (const Clip& x : clips)
                if (x.block > 0) {
                    c.block = x.block;
                    break;
                }
        }
        const int id = c.block;
        if (i > 0 && id == was) {
            c.block = now;
            continue;
        }
        const Block* b = data.find(id);
        if (!b)
            now = addBlock(data, name(c.source));
        else if (done.count(id))
            now = [&, fx = b->fx, cut = b->cut]() {
                const int n = addBlock(data, QString(b->name), b->group, b->color);
                data.find(n)->fx = fx;
                data.find(n)->cut = cut; // it has the end now
                data.find(id)->cut = false;
                return n;
            }(); // the rest of a block, after what was put in
        else
            now = id;
        done.insert(id);
        done.insert(now);
        was = id;
        c.block = now;
    }
}

bool splitBlock(ClipList& clips, BlockData& data, int64_t t)
{
    if (t <= 0 || t >= totalLength(clips))
        return false;
    const int i = splitAt(clips, t);
    const int old = clips[size_t(i)].block;
    if (old == kGapBlock || clips[size_t(i - 1)].block != old)
        return false;
    const Block* b = data.find(old);
    const ChainParamsPtr fx = b ? b->fx : nullptr;
    const bool more = b && b->cut;
    const int id = addBlock(data, b ? QString(b->name) : QString(), b ? b->group : 0);
    data.find(id)->fx = fx;
    data.find(id)->cut = more;
    if (Block* before = data.find(old))
        before->cut = false;
    for (size_t k = size_t(i); k < clips.size() && clips[k].block == old; ++k)
        clips[k].block = id;
    return true;
}

int blockFromRange(ClipList& clips, BlockData& data, int64_t a, int64_t b)
{
    a = std::max<int64_t>(0, a);
    b = std::min(b, totalLength(clips));
    if (b <= a)
        return 0;
    splitAt(clips, a);
    splitAt(clips, b);
    const int ia = splitAt(clips, a), ib = splitAt(clips, b);
    const Block* from = data.find(clips[size_t(ia)].block);
    const int id = addBlock(data, from ? QString(from->name) : QString(), from ? from->group : 0);
    for (int i = ia; i < ib; ++i)
        clips[size_t(i)].block = id;
    return id;
}

bool joinBlocks(ClipList& clips, const std::vector<int>& ids)
{
    bool any = false;
    int target = 0;
    for (const BlockSpan& s : blockSpans(clips)) {
        if (!has(ids, s.id)) {
            target = 0;
            continue;
        }
        if (s.first > 0 && clips[size_t(s.first - 1)].block == kGapBlock)
            target = 0;
        if (target == 0) {
            target = s.id;
            continue;
        }
        for (int i = s.first; i < s.last; ++i)
            clips[size_t(i)].block = target;
        any = true;
    }
    return any;
}

void renewBlocks(ClipList& piece, BlockData& data, const ClipList& program)
{
    std::map<int, int> fresh;
    for (Clip& c : piece) {
        if (c.block == kGapBlock)
            continue;
        if (std::none_of(program.begin(), program.end(), [&](const Clip& x) { return x.block == c.block; }) && !fresh.count(c.block))
            continue;
        auto it = fresh.find(c.block);
        if (it == fresh.end()) {
            const Block* b = data.find(c.block);
            const ChainParamsPtr fx = b ? b->fx : nullptr;
            it = fresh.emplace(c.block, addBlock(data, b ? QString(b->name) : QString(), b ? b->group : 0)).first;
            data.find(it->second)->fx = fx;
        }
        c.block = it->second;
    }
}

int groupBlocks(const ClipList& clips, BlockData& data, const std::vector<int>& ids, const QString& baseName)
{
    std::vector<int> chosen, groups;
    bool loose = false;
    for (const BlockSpan& s : blockSpans(clips)) {
        const Block* b = data.find(s.id);
        if (!b || !has(ids, s.id))
            continue;
        chosen.push_back(s.id);
        if (b->group == 0)
            loose = true;
        else if (!has(groups, b->group))
            groups.push_back(b->group);
    }
    if (chosen.empty())
        return 0;
    int target = 0;
    if (groups.size() > 1 || (groups.size() == 1 && loose)) {
        target = groups.front();
        for (Block& b : data.blocks)
            if (b.group != 0 && has(groups, b.group))
                b.group = target;
    } else {
        if (groups.size() == 1) { // the whole of a group: it is one already
            const auto spans = blockSpans(clips);
            if (std::all_of(spans.begin(), spans.end(), [&](const BlockSpan& s) { const Block* b = data.find(s.id); return !b || b->group != groups.front() || has(chosen, s.id); }))
                return 0;
        }
        BlockGroup g;
        g.id = nextId(data.groups);
        g.color = data.find(chosen.front())->color;
        for (int n = 1; g.name.isEmpty(); ++n) {
            const QString s = QStringLiteral("%1 %2").arg(baseName).arg(n);
            const bool taken = std::any_of(data.groups.begin(), data.groups.end(), [&](const BlockGroup& x) {
                return x.name == s && std::any_of(data.blocks.begin(), data.blocks.end(), [&](const Block& b) { return b.group == x.id; });
            });
            if (!taken)
                g.name = s;
        }
        data.groups.push_back(g);
        target = g.id;
    }
    for (int id : chosen)
        data.find(id)->group = target;
    return target;
}

bool ungroupBlocks(BlockData& data, const std::vector<int>& ids)
{
    bool any = false;
    for (Block& b : data.blocks)
        if (b.group != 0 && has(ids, b.id)) {
            b.group = 0;
            any = true;
        }
    return any;
}

ClipList arrangeBlocks(ClipList clips, const std::vector<int>& order, bool lead)
{
    const auto spans = blockSpans(clips);
    for (size_t k = 1; k < spans.size(); ++k) {
        bool stays = false;
        for (size_t i = 1; i < order.size(); ++i)
            stays = stays || (order[i - 1] == spans[k - 1].id && order[i] == spans[k].id);
        if (!stays && spans[k - 1].last == spans[k].first)
            restoreJoin(clips, spans[k].first);
    }
    ClipList out;
    int before = -1; // place of the block put in last
    for (int id : order)
        if (const BlockSpan* s = spanOf(spans, id)) {
            const int k = int(s - spans.data());
            if (k == before + 1 && (before >= 0 || lead)) // with the gap between the two
                out.insert(out.end(), clips.begin() + (k > 0 ? spans[size_t(k - 1)].last : 0), clips.begin() + s->first);
            out.insert(out.end(), clips.begin() + s->first, clips.begin() + s->last);
            before = k;
        }
    if (!out.empty())
        out.front().xfade = out.front().xTrimBefore = out.front().xTrim = 0;
    return out;
}

std::vector<int> orderMoved(const ClipList& clips, const std::vector<int>& ids, int before)
{
    std::vector<int> rest, moved, out;
    for (const BlockSpan& s : blockSpans(clips))
        (has(ids, s.id) ? moved : rest).push_back(s.id);
    // Dropped on one of the moved blocks: before the next one that stays
    if (has(ids, before)) {
        bool past = false;
        before = 0;
        for (const BlockSpan& s : blockSpans(clips)) {
            past = past || s.id == moved.front();
            if (past && !has(ids, s.id)) {
                before = s.id;
                break;
            }
        }
    }
    for (int id : rest) {
        if (id == before)
            out.insert(out.end(), moved.begin(), moved.end());
        out.push_back(id);
    }
    if (!has(rest, before))
        out.insert(out.end(), moved.begin(), moved.end());
    return out;
}

Edge blockEdge(const ClipList& clips, int id, bool start)
{
    const auto spans = blockSpans(clips);
    const BlockSpan* s = spanOf(spans, id);
    if (!s)
        return {};
    const int join = start ? s->first : s->last;
    if (join > 0 && join < int(clips.size()) && clips[size_t(join)].xfade > 0 && clips[size_t(join)].block != kGapBlock && clips[size_t(join - 1)].block != kGapBlock)
        return {EdgeMode::Crossfade, clips[size_t(join)].xfade, clips[size_t(join)].xShape};
    const Clip& c = clips[size_t(start ? s->first : s->last - 1)];
    if (start ? c.fadeIn > 0 && c.fadeInOffset == 0 : c.fadeOut > 0 && c.fadeOutOffset == 0)
        return {EdgeMode::Fade, start ? c.fadeIn : c.fadeOut, int(start ? c.fadeInShape : c.fadeOutShape)};
    return {};
}

static void clearEdgeFade(ClipList& clips, const BlockSpan& s, bool start)
{
    int64_t done = 0;
    if (start) {
        for (int i = s.first; i < s.last; ++i) {
            Clip& c = clips[size_t(i)];
            if (c.fadeIn <= 0 || c.fadeInOffset != done)
                break;
            done += c.length;
            c.fadeIn = c.fadeInOffset = 0;
            c.fadeInShape = FadeShape::EqualPower;
        }
    } else {
        for (int i = s.last - 1; i >= s.first; --i) {
            Clip& c = clips[size_t(i)];
            if (c.fadeOut <= 0 || c.fadeOutOffset != done)
                break;
            done += c.length;
            c.fadeOut = c.fadeOutOffset = 0;
            c.fadeOutShape = FadeShape::EqualPower;
        }
    }
}

void setBlockEdge(ClipList& clips, int id, bool start, const Edge& edge, FadeShape shape, const SourceMap& sources)
{
    const auto spans = blockSpans(clips);
    const BlockSpan* s = spanOf(spans, id);
    if (!s)
        return;
    const int join = start ? s->first : s->last;
    const bool joined = join > 0 && join < int(clips.size()) && clips[size_t(join)].block != kGapBlock && clips[size_t(join - 1)].block != kGapBlock;
    const int64_t was = totalLength(clips);
    if (edge.mode == EdgeMode::Crossfade && !joined)
        return;
    clearEdgeFade(clips, *s, start);
    if (joined)
        restoreJoin(clips, join);
    if (edge.mode == EdgeMode::Crossfade) {
        const BlockSpan* other = start ? s - 1 : s + 1;
        clearEdgeFade(clips, *other, !start);
        setJoin(clips, join, edge.frames, sources);
        clips[size_t(join)].xShape = edge.shape;
    } else if (edge.mode == EdgeMode::Fade) {
        const auto now = blockSpans(clips); // bringing sound back may have moved it
        const BlockSpan* n = spanOf(now, id);
        const int64_t len = std::min(edge.frames, n->to - n->from);
        const FadeShape curve = edge.shape >= 0 ? FadeShape(std::min(edge.shape, kFadeShapeCount - 1)) : shape;
        if (start)
            fadeInRange(clips, n->from, n->from + len, curve);
        else
            fadeOutRange(clips, n->to - len, n->to, curve);
    }
    // The next gap makes up for it
    const int64_t longer = totalLength(clips) - was;
    if (longer == 0)
        return;
    const auto now = blockSpans(clips);
    for (size_t i = size_t(spanOf(now, id)->last); i < clips.size(); ++i)
        if (Clip& c = clips[i]; c.block == kGapBlock) {
            c = Clip{-1, 0, std::max<int64_t>(0, c.length - longer)};
            c.block = kGapBlock;
            if (c.length == 0)
                clips.erase(clips.begin() + long(i));
            break;
        }
}

namespace {
struct Piece {
    ClipList clips;
    int64_t at = 0;
    int id = 0;
    int follows = 0; // its join with this block is as it was
    int shape = -1, shapeWith = 0; // curve of the crossfade it had, and with which block
    int64_t end() const { return at + totalLength(clips); }
};
} // namespace

std::vector<BlockSpan> fullSpans(const ClipList& clips, const std::vector<int>& ids)
{
    auto spans = blockSpans(clips);
    for (size_t k = 1; k < spans.size(); ++k)
        if (spans[k - 1].last == spans[k].first && has(ids, spans[k - 1].id) != has(ids, spans[k].id)) {
            const Clip& c = clips[size_t(spans[k].first)];
            spans[k - 1].to += c.xTrimBefore;
            spans[k].from -= c.xTrim;
        }
    return spans;
}

// The blocks as pieces of their own, in time. Where `apart(k)` says so, the join between block k - 1 and k is
// undone and both get all of their sound back.
static std::vector<Piece> takeApart(const ClipList& clips, const std::function<bool(size_t)>& apart)
{
    const auto spans = blockSpans(clips);
    ClipList work = clips;
    std::vector<Piece> pieces(spans.size());
    for (size_t k = 0; k < spans.size(); ++k) {
        const BlockSpan& s = spans[k];
        Piece& p = pieces[k];
        p.at = s.from;
        p.id = s.id;
        if (k == 0 || spans[k - 1].last != s.first)
            continue;
        if (!apart(k)) {
            p.follows = spans[k - 1].id;
            continue;
        }
        const Clip& c = clips[size_t(s.first)];
        p.at -= c.xTrim;
        p.shape = c.xShape;
        p.shapeWith = spans[k - 1].id;
        restoreJoin(work, s.first);
    }
    for (size_t k = 0; k < spans.size(); ++k)
        pieces[k].clips.assign(work.begin() + spans[k].first, work.begin() + spans[k].last);
    return pieces;
}

// Back into one program: gaps between them, crossfades where they overlap.
static ClipList putTogether(std::vector<Piece> pieces)
{
    std::stable_sort(pieces.begin(), pieces.end(), [](const Piece& a, const Piece& b) { return a.at < b.at; });

    ClipList out;
    int before = 0;      // block put down last ...
    size_t beforeAt = 0; // ... and its first clip
    for (Piece& p : pieces) {
        const int64_t end = totalLength(out);
        Clip& first = p.clips.front();
        if (!(p.follows && p.follows == before && end == p.at)) {
            first.xfade = first.xTrimBefore = first.xTrim = 0;
            first.xShape = -1;
            if (p.at > end) {
                Clip gap{-1, 0, p.at - end};
                gap.block = kGapBlock;
                out.push_back(gap);
            } else if (p.at < end) {
                int64_t d = end - p.at;
                while (out.size() > beforeAt + 1 && d > out.back().length - out.back().xfade / 2 && d >= out.back().length) {
                    d -= out.back().length;
                    out.pop_back();
                }
                int64_t fade = std::min(d, first.length);
                if (d > out.back().length - out.back().xfade / 2)
                    fade = 0; // it would reach into the crossfade before
                fade -= fade % 2;
                if (d > fade)
                    erase(out, totalLength(out) - (d - fade), totalLength(out));
                if (fade > 0) {
                    BlockSpan tail{before, int(beforeAt), int(out.size()), 0, 0}, head{p.id, 0, int(p.clips.size()), 0, 0};
                    clearEdgeFade(out, tail, false);
                    clearEdgeFade(p.clips, head, true);
                    const int64_t half = fade / 2;
                    out.back().length -= half;
                    first.srcStart += first.source >= 0 ? half : 0;
                    first.length -= half;
                    first.xfade = fade;
                    first.xTrimBefore = first.xTrim = half;
                    first.xShape = p.shapeWith == before ? p.shape : -1;
                }
            }
        }
        before = p.id;
        beforeAt = out.size();
        out.insert(out.end(), p.clips.begin(), p.clips.end());
    }
    return out;
}

// `moved` over `rest`: crossfaded where they meet, what is under a longer one is split or gone
static ClipList layOver(std::vector<Piece> rest, std::vector<Piece> moved, int64_t join, std::vector<int>* covered)
{
    for (const Piece& m : moved) {
        std::vector<Piece> left;
        for (Piece& s : rest) {
            const int64_t a = s.at, b = s.end(), from = m.at, to = m.end();
            if (a >= from && b <= to) {
                if (covered)
                    covered->push_back(s.id);
            } else if (a < from && b > to) {
                const int64_t d = std::max<int64_t>(0, std::min({join, (from - a) / 2, (b - to) / 2, (to - from) / 3}));
                Piece s1 = s, s2 = s;
                s1.clips = extract(s.clips, 0, from - a + d);
                s2.clips = extract(s.clips, to - a - d, b - a);
                s2.at = to - d;
                s2.follows = 0;
                left.push_back(std::move(s1));
                left.push_back(std::move(s2));
            } else {
                left.push_back(std::move(s));
            }
        }
        rest = std::move(left);
    }
    rest.insert(rest.end(), std::make_move_iterator(moved.begin()), std::make_move_iterator(moved.end()));
    return putTogether(std::move(rest));
}

std::vector<int> transferBlocks(ClipList& from, const BlockData& fromData, ClipList& to, BlockData& toData, const std::vector<int>& ids, int64_t delta,
                                int64_t join, std::vector<int>* covered)
{
    const auto spans = blockSpans(from);
    auto pieces = takeApart(from, [&](size_t k) { return has(ids, spans[k - 1].id) != has(ids, spans[k].id); });
    std::vector<Piece> rest, moved;
    std::vector<int> fresh;
    int last = 0, lastNew = 0; // blocks side by side stay joined
    for (Piece& p : pieces) {
        if (!has(ids, p.id)) {
            rest.push_back(std::move(p));
            continue;
        }
        if (moved.empty())
            delta = std::max(delta, -p.at);
        const Block* b = fromData.find(p.id);
        const int id = addBlock(toData, b ? QString(b->name) : QString(), 0, b ? b->color : -1);
        if (b)
            toData.find(id)->fx = b->fx;
        for (Clip& c : p.clips)
            c.block = id;
        p.follows = p.follows != 0 && p.follows == last ? lastNew : 0;
        last = p.id;
        lastNew = p.id = id;
        p.at += delta;
        p.shapeWith = 0;
        fresh.push_back(id);
        moved.push_back(std::move(p));
    }
    if (moved.empty())
        return {};
    from = putTogether(std::move(rest));
    to = layOver(takeApart(to, [](size_t) { return false; }), std::move(moved), join, covered);
    return fresh;
}

bool moveBlocks(ClipList& clips, const std::vector<int>& ids, int64_t delta, int64_t join, std::vector<int>* covered)
{
    const auto spans = blockSpans(clips);
    auto pieces = takeApart(clips, [&](size_t k) { return has(ids, spans[k - 1].id) != has(ids, spans[k].id); });
    const auto first = std::find_if(pieces.begin(), pieces.end(), [&](const Piece& p) { return has(ids, p.id); });
    if (first == pieces.end())
        return false;
    delta = std::max(delta, -first->at);
    if (delta == 0)
        return false;
    std::vector<Piece> rest, moved;
    for (Piece& p : pieces) {
        const bool m = has(ids, p.id);
        p.at += m ? delta : 0;
        (m ? moved : rest).push_back(std::move(p));
    }
    clips = layOver(std::move(rest), std::move(moved), join, covered);
    return true;
}

bool trimBlock(ClipList& clips, int id, bool start, int64_t delta, bool ripple, const SourceMap& sources)
{
    const auto spans = blockSpans(clips);
    const BlockSpan* s = spanOf(spans, id);
    if (!s || delta == 0)
        return false;
    const size_t k = size_t(s - spans.data()), cut = start ? k : k + 1;
    auto pieces = takeApart(clips, [&](size_t j) { return j == cut; });
    Piece& p = pieces[k];
    const int64_t len = totalLength(p.clips), least = std::min<int64_t>(len, 480);
    int64_t grow = std::max(start ? -delta : delta, least - len);
    if (grow > 0) { // as far as the recording goes, and never over the whole of the next block
        const Clip& c = start ? p.clips.front() : p.clips.back();
        if (c.source >= 0) {
            const auto src = sources.find(c.source);
            grow = std::min(grow, start ? c.srcStart : src != sources.end() && src->second ? src->second->frames - c.srcStart - c.length : 0);
        }
        if (!ripple && start)
            grow = std::min(grow, k > 0 ? p.at - pieces[k - 1].at - std::min<int64_t>(480, totalLength(pieces[k - 1].clips)) : p.at);
        else if (!ripple && k + 1 < pieces.size())
            grow = std::min(grow, pieces[k + 1].end() - std::min<int64_t>(480, totalLength(pieces[k + 1].clips)) - p.end());
        grow = std::max<int64_t>(0, grow);
    }
    if (grow == 0)
        return false;
    const Edge fade = blockEdge(p.clips, id, start);
    clearEdgeFade(p.clips, BlockSpan{id, 0, int(p.clips.size()), 0, len}, start);
    if (grow < 0) {
        erase(p.clips, start ? 0 : len + grow, start ? -grow : len);
    } else {
        Clip& c = start ? p.clips.front() : p.clips.back();
        c.length += grow;
        if (start && c.source >= 0)
            c.srcStart -= grow;
    }
    if (fade.mode == EdgeMode::Fade) { // stays at the end of the block
        const int64_t now = len + grow, f = std::min(fade.frames, now);
        if (start)
            fadeInRange(p.clips, 0, f, FadeShape(std::max(0, fade.shape)));
        else
            fadeOutRange(p.clips, now - f, now, FadeShape(std::max(0, fade.shape)));
    }
    if (start && !ripple)
        p.at -= grow;
    if (ripple)
        for (size_t j = k + 1; j < pieces.size(); ++j)
            pieces[j].at += grow;
    clips = putTogether(std::move(pieces));
    return true;
}

bool isCut(const ClipList& clips, int join)
{
    if (join <= 0 || join >= int(clips.size()))
        return false;
    const Clip &a = clips[size_t(join - 1)], &b = clips[size_t(join)];
    if (a.block != b.block || a.block == kGapBlock || (a.source < 0 && b.source < 0))
        return false;
    return a.source != b.source || a.srcStart + a.length != b.srcStart;
}

int64_t healsAt(const ClipList& clips, int join, bool later)
{
    if (!isCut(clips, join))
        return 0;
    const Clip &a = clips[size_t(join - 1)], &b = clips[size_t(join)];
    const int64_t missing = b.srcStart - a.srcStart - a.length;
    return a.source == b.source && missing > 0 ? (later ? -missing : missing) : 0;
}

bool trimCut(ClipList& clips, int join, bool later, int64_t delta, const SourceMap& sources, bool* healed)
{
    if (healed)
        *healed = false;
    if (!isCut(clips, join) || delta == 0)
        return false;
    Clip& c = clips[size_t(later ? join : join - 1)];
    int64_t grow = std::max(later ? -delta : delta, std::min<int64_t>(c.length, 480) - c.length);
    if (grow > 0 && c.source >= 0) {
        const auto s = sources.find(c.source);
        grow = std::min(grow, later ? c.srcStart : s != sources.end() && s->second ? s->second->frames - c.srcStart - c.length : 0);
    }
    if (grow == 0)
        return false;
    c.length += grow;
    if (later && c.source >= 0)
        c.srcStart -= grow;
    // A fade that began before the cut goes on from where it is now; one of this end stays at the end
    int64_t &fade = later ? c.fadeIn : c.fadeOut, &offset = later ? c.fadeInOffset : c.fadeOutOffset;
    if (offset > 0)
        offset = std::clamp<int64_t>(offset - grow, 0, fade);
    else
        fade = std::min(fade, c.length);
    Clip& b = clips[size_t(join)];
    b.xTrimBefore = b.xTrim = 0;
    const Clip& a = clips[size_t(join - 1)];
    if (a.source == b.source && a.source >= 0 && a.srcStart + a.length == b.srcStart) { // the recording runs on
        b.xfade = 0;
        b.xShape = -1;
        Clip& before = clips[size_t(join - 1)];
        if (before.fadeOutOffset == 0)
            before.fadeOut = 0;
        if (b.fadeInOffset == 0)
            b.fadeIn = 0;
        if (healed)
            *healed = true;
    }
    return true;
}

void setCrossfade(ClipList& clips, int join, int64_t frames, int shape, const SourceMap& sources)
{
    if (join <= 0 || join >= int(clips.size()) || clips[size_t(join)].block == kGapBlock || clips[size_t(join - 1)].block == kGapBlock)
        return;
    Clip& b = clips[size_t(join)];
    if (frames <= 0) {
        b.xfade = b.xTrimBefore = b.xTrim = 0; // what was laid over stays off: nothing moves
        b.xShape = -1;
    } else if (frames == b.xfade) {
        b.xShape = shape;
    } else if (b.block != clips[size_t(join - 1)].block) {
        setBlockEdge(clips, b.block, true, {EdgeMode::Crossfade, frames, shape}, FadeShape::EqualPower, sources);
    } else {
        setJoin(clips, join, frames, sources);
        clips[size_t(join)].xShape = shape;
    }
}

Fitted fitInto(ClipList& clips, BlockData& data, int64_t a, int64_t b, ClipList piece)
{
    Fitted f;
    const int64_t room = b - a, len = totalLength(piece);
    if (room <= 0 || len <= 0)
        return f;
    if (len > room) {
        f.left = len - room;
        piece = extract(piece, 0, room);
        if (Block* last = data.find(piece.back().block))
            last->cut = true;
    } else {
        f.empty = room - len;
    }
    if (a < totalLength(clips)) {
        erase(clips, a, b);
        if (f.empty > 0) {
            Clip gap{-1, 0, f.empty};
            gap.block = kGapBlock;
            piece.push_back(gap);
        }
    }
    insert(clips, a, piece);
    return f;
}

bool eraseBlock(ClipList& clips, int id, bool close)
{
    const auto spans = blockSpans(clips);
    const BlockSpan* s = spanOf(spans, id);
    if (!s)
        return false;
    const size_t k = size_t(s - spans.data());
    auto pieces = takeApart(clips, [&](size_t j) { return j == k || j == k + 1; });
    if (close && k + 1 < pieces.size()) {
        const int64_t from = std::max(pieces[k].at, k > 0 ? pieces[k - 1].end() : 0), to = std::min(pieces[k].end(), pieces[k + 1].at);
        for (size_t j = k + 1; j < pieces.size(); ++j)
            pieces[j].at -= std::max<int64_t>(0, to - from);
    }
    pieces.erase(pieces.begin() + long(k));
    clips = putTogether(std::move(pieces));
    return true;
}

bool besideGap(const ClipList& clips, int64_t a, int64_t b, int* left, int* right)
{
    int64_t from = 0, to = 0;
    if (b <= a || !gapAt(clips, a, &from, &to) || from != a || to != b)
        return false;
    *left = *right = 0;
    for (const BlockSpan& s : blockSpans(clips)) {
        if (s.to == a)
            *left = s.id;
        if (s.from == b)
            *right = s.id;
    }
    return true;
}

double blockGain(const ClipList& clips, int id)
{
    for (const Clip& c : clips)
        if (c.block == id && c.source >= 0)
            return c.gainDb;
    return 0;
}

void setBlockGain(ClipList& clips, int id, double db)
{
    const double add = db - blockGain(clips, id);
    for (Clip& c : clips)
        if (c.block == id && c.source >= 0)
            c.gainDb = std::clamp(c.gainDb + add, -96.0, 48.0);
}

ClipList withoutBlocks(ClipList clips)
{
    for (Clip& c : clips)
        c.block = 0;
    return clips;
}

void stampBlocks(ClipList& clips, const ClipList& from, const std::function<int64_t(int64_t)>& place, int64_t tolerance)
{
    const int64_t len = totalLength(clips);
    std::vector<BlockSpan> all; // the gaps too
    int64_t pos = 0;
    for (const Clip& c : from) {
        if (all.empty() || all.back().id != c.block)
            all.push_back({c.block, 0, 0, pos, pos});
        pos += c.length;
    }
    for (const BlockSpan& s : all) {
        int64_t at = std::clamp<int64_t>(place(s.from), 0, len), t = 0, best = tolerance + 1, near = at;
        for (const Clip& c : clips) { // rounding must not leave a splinter beside a cut
            if (std::llabs(t - at) < best) {
                best = std::llabs(t - at);
                near = t;
            }
            t += c.length;
        }
        for (size_t i = size_t(splitAt(clips, near)); i < clips.size(); ++i)
            clips[i].block = s.id;
    }
}

std::vector<BlockUnit> blockUnits(const ClipList& clips, const BlockData& data)
{
    std::vector<BlockUnit> out;
    for (const BlockSpan& s : blockSpans(clips)) {
        const Block* b = data.find(s.id);
        const BlockGroup* g = b ? data.group(b->group) : nullptr;
        BlockUnit* u = nullptr;
        for (BlockUnit& x : out)
            if (g && x.group == g->id)
                u = &x;
        if (!u) {
            out.push_back({g ? g->name : b ? b->name : QString(), g ? g->id : 0, {}, 0});
            u = &out.back();
        }
        u->ids.push_back(s.id);
    }
    for (BlockUnit& u : out)
        u.length = totalLength(arrangeBlocks(clips, u.ids));
    return out;
}

} // namespace tc
