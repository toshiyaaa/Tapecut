// SPDX-License-Identifier: GPL-3.0-only
#include "Bounce.h"

#include "Follow.h"

#include <QCoreApplication>

#include <algorithm>

namespace tc {

static bool has(const std::vector<int>& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); }

std::vector<int> withGroups(const ClipList& clips, const BlockData& data, const std::vector<int>& ids)
{
    std::vector<int> groups, out;
    for (int id : ids)
        if (const Block* b = data.find(id); b && b->group)
            groups.push_back(b->group);
    for (const BlockSpan& s : blockSpans(clips))
        if (const Block* b = data.find(s.id); has(ids, s.id) || (b && b->group && has(groups, b->group)))
            out.push_back(s.id);
    return out;
}

BounceProblem cutBounce(const DeckState& deck, const std::vector<int>& wanted, const SourceMap& sources, bool withDeck, BouncePiece* out)
{
    const std::vector<int> ids = withGroups(deck.clips, deck.blocks, wanted);
    if (ids.empty())
        return BounceProblem::Nothing;
    const auto spans = blockSpans(deck.clips);
    bool inside = false;
    int left = int(ids.size());
    BouncePiece p;
    std::vector<int> groups;
    for (const BlockSpan& s : spans) {
        if (!has(ids, s.id)) {
            if (inside && left > 0)
                return BounceProblem::BlocksBetween;
            continue;
        }
        const Block* b = deck.blocks.find(s.id);
        if (!inside) {
            p.first = s.first;
            p.from = s.from;
            p.name = b ? b->name : QString();
            p.color = b ? b->color : 0;
        }
        inside = true;
        --left;
        p.last = s.last;
        p.length = s.to - p.from;
        if (b)
            p.deck.blocks.blocks.push_back(*b);
        const int group = b ? b->group : 0;
        if (!has(groups, group))
            groups.push_back(group);
    }
    for (int id : groups)
        if (const BlockGroup* g = deck.blocks.group(id)) {
            p.deck.blocks.groups.push_back(*g);
            if (groups.size() == 1)
                p.name = g->name, p.color = g->color;
        }
    p.deck.clips.assign(deck.clips.begin() + p.first, deck.clips.begin() + p.last);
    // A crossfade with a block that stays needs the sound on the other side of the cut too
    Clip& front = p.deck.clips.front();
    const Clip head = front;
    if (head.xfade > 0) {
        p.before = std::max(head.xfade / 2 + 1, head.xTrim);
        if (head.source >= 0)
            p.before = std::min(p.before, head.srcStart);
    }
    front.xfade = front.xTrimBefore = front.xTrim = 0;
    const auto extra = [](Clip c, int64_t srcStart, int64_t length, bool silent) {
        c.srcStart = srcStart;
        c.length = length;
        c.fadeIn = c.fadeInOffset = c.fadeOut = c.fadeOutOffset = 0;
        c.xfade = c.xTrimBefore = c.xTrim = 0;
        if (silent)
            c.source = -1, c.srcStart = 0;
        return c;
    };
    if (p.last < int(deck.clips.size()))
        if (const Clip& next = deck.clips[size_t(p.last)]; next.xfade > 0) {
            const Clip tail = p.deck.clips.back();
            int64_t after = std::max(next.xfade / 2 + 1, next.xTrimBefore);
            if (const auto s = sources.find(tail.source); s != sources.end() && s->second)
                after = std::clamp<int64_t>(s->second->frames - tail.srcStart - tail.length, 0, after);
            if (after > 0)
                p.deck.clips.push_back(extra(tail, tail.srcStart + tail.length, after, tail.source < 0 || tail.fadeOut > 0));
        }
    if (p.before > 0)
        p.deck.clips.insert(p.deck.clips.begin(), extra(head, head.srcStart - p.before, p.before, head.source < 0 || head.fadeIn > 0));
    if (deck.autom) {
        auto lanes = std::make_shared<AutoLanes>();
        for (AutoLane l : *deck.autom)
            if (l.block > 0 ? has(ids, l.block) : withDeck) {
                for (AutoPoint& x : l.points)
                    x.at -= p.from - p.before;
                lanes->push_back(std::move(l));
            }
        if (!lanes->empty())
            p.deck.autom = lanes;
    }
    p.deck.params = withDeck ? deck.params : ChainParams{};
    if (!withDeck)
        p.deck.params.outChannels = 2;
    stampLanes(p.deck.clips, p.deck.autom);
    *out = std::move(p);
    return BounceProblem::None;
}

ExportResult writeBounce(const BouncePiece& piece, const SourceMap& sources, const RepairsPtr& repairs, FadeShape shape, int rate, int threads,
                       const QString& path, const std::function<void(double)>& progress, std::atomic<bool>* cancel)
{
    Sequence one;
    one.decks[0] = piece.deck;
    ExportJob job;
    job.plan = std::make_shared<RenderPlan>(piece.deck.clips, sources, shape, repairs);
    auto params = std::make_shared<ChainParams>(piece.deck.params);
    params->autom = lanesAtWork(piece.deck.autom, 0, piece.deck.params);
    job.params = params;
    job.program = makeProgram(one, sources, shape, repairs);
    job.projectRate = rate;
    job.to = job.plan->length();
    ExportTarget t;
    t.path = path;
    t.format.sampleRate = rate;
    t.format.sampleFormat = SampleFormat::Float32;
    t.format.channels = piece.deck.params.outChannels == 1 ? 1 : 2;
    job.targets = {t};
    job.threads = threads;
    return runExport(job, progress, cancel);
}

int placeBounce(ClipList& clips, BlockData& data, const AutoLanesPtr& lanes, const BouncePiece& piece, int source)
{
    static const AutoLanesPtr none = std::make_shared<AutoLanes>();
    const Clip head = clips[size_t(piece.first)];
    Clip c;
    c.source = source;
    c.srcStart = piece.before;
    c.length = piece.length;
    c.xfade = head.xfade;
    c.xShape = head.xShape;
    c.xTrimBefore = head.xTrimBefore;
    c.xTrim = head.xTrim;
    c.block = addBlock(data, QCoreApplication::translate("tc::Bounce", "Bounce: %1").arg(piece.name), 0, piece.color);
    c.follow = {lanes ? lanes : none, piece.from - piece.before, 0}; // the automation of the deck stays over it
    clips.erase(clips.begin() + piece.first, clips.begin() + piece.last);
    clips.insert(clips.begin() + piece.first, c);
    return c.block;
}

bool resetDeck(DeckState& deck)
{
    ChainParams fresh;
    fresh.outChannels = deck.params.outChannels;
    const bool was = hasDeckEffects(deck);
    deck.params = fresh;
    if (deck.autom) {
        auto left = std::make_shared<AutoLanes>(*deck.autom);
        std::erase_if(*left, [&](const AutoLane& l) { // also those of blocks that are gone
            return l.block == 0 || std::none_of(deck.clips.begin(), deck.clips.end(), [&](const Clip& c) { return c.block == l.block; });
        });
        deck.autom = left->empty() ? nullptr : AutoLanesPtr(left);
    }
    stampLanes(deck.clips, deck.autom);
    return was;
}

bool hasDeckEffects(const DeckState& deck)
{
    ChainParams fresh;
    fresh.outChannels = deck.params.outChannels;
    return chainParamsToJson(deck.params) != chainParamsToJson(fresh) ||
           (deck.autom && std::any_of(deck.autom->begin(), deck.autom->end(), [](const AutoLane& l) { return l.block == 0; }));
}

} // namespace tc
