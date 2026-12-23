// SPDX-License-Identifier: GPL-3.0-only
#include "Project.h"

#include "Follow.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUndoCommand>

#include <cmath>
#include <cstring>

namespace tc {

class StateCommand : public QUndoCommand {
public:
    StateCommand(Project* p, const QString& text, EditState before, EditState after, int mergeKey)
        : QUndoCommand(text), m_project(p), m_before(std::move(before)), m_after(std::move(after)), m_key(mergeKey) {}
    void undo() override { m_project->setState(m_before); }
    void redo() override { m_project->setState(m_after); }
    int id() const override { return m_key; }
    bool mergeWith(const QUndoCommand* other) override
    {
        if (other->id() != m_key || m_key < 0)
            return false;
        m_after = static_cast<const StateCommand*>(other)->m_after;
        return true;
    }

private:
    Project* m_project;
    EditState m_before, m_after;
    int m_key;
};

Project::Project(QObject* parent) : QObject(parent)
{
    connect(&m_undo, &QUndoStack::cleanChanged, this, &Project::modifiedChanged);
    rebuild();
}

void Project::setFormat(int rate, SampleFormat f, int channels)
{
    m_rate = rate;
    m_format = f;
    for (DeckState& deck : m_state.seq().decks)
        deck.params.outChannels = channels == 1 ? 1 : 2;
    m_state.seq().master.outChannels = channels == 1 ? 1 : 2;
    rebuild();
    emit formatChanged();
    emit changed();
}

void Project::reset(int rate, SampleFormat f, int channels)
{
    m_undo.clear();
    m_sources.clear();
    m_shifts.clear();
    m_tones.clear();
    m_nextId = 1;
    m_state = EditState{};
    m_state.seq().name = tr("Sequence %1").arg(1);
    for (DeckState& deck : m_state.seq().decks)
        deck.params.outChannels = channels == 1 ? 1 : 2;
    m_state.seq().master.outChannels = channels == 1 ? 1 : 2;
    m_rate = rate;
    m_format = f;
    m_path.clear();
    m_memo.clear();
    m_presets = {};
    m_forcedModified = false;
    m_undo.setClean();
    rebuild();
    emit formatChanged();
    emit changed();
    emit extrasChanged();
    emit modifiedChanged();
}

void Project::setSampleFormat(SampleFormat f)
{
    if (f == m_format)
        return;
    m_format = f;
    m_forcedModified = true;
    emit formatChanged();
    emit modifiedChanged();
}

int Project::addSource(SourcePtr s)
{
    const int id = m_nextId++;
    auto copy = std::const_pointer_cast<Source>(s);
    copy->id = id;
    m_sources[id] = s;
    if (s->shift)
        m_shifts[id] = s->shift;
    if (s->tone)
        m_tones[id] = s->tone;
    return id;
}

void Project::replaceSources(const SourceMap& s)
{
    m_sources = s;
    for (const auto& [id, src] : m_sources)
        m_nextId = std::max(m_nextId, id + 1);
    // Repairs from a project file fit only the same audio
    if (m_state.repairs && !m_repairFrames.empty()) {
        auto map = std::make_shared<RepairMap>(*m_state.repairs);
        for (const auto& [id, frames] : m_repairFrames)
            if (const SourcePtr src = source(id); src && src->frames != frames)
                m_repairsDropped = map->erase(id) > 0 || m_repairsDropped;
        m_state.repairs = map->empty() ? nullptr : RepairsPtr(map);
        m_repairFrames.clear();
    }
    m_state.repairs = withPeaks(m_state.repairs, m_sources);
    if (m_hadNotch) { // up to 1.3.0 the offset was an effect: now it is taken off the waveform
        double offset[2];
        int done = 0;
        m_state.repairs = removeDcOffset(m_state.repairs, m_sources, offset, &done);
        m_hadNotch = false;
    }
    rebuild();
    emit changed();
}

SourcePtr Project::source(int id) const
{
    auto it = m_sources.find(id);
    return it == m_sources.end() ? nullptr : it->second;
}

static void sortMarkers(MarkerList& m)
{
    std::stable_sort(m.begin(), m.end(), [](const Marker& a, const Marker& b) { return a.at < b.at; });
}

void Project::apply(const QString& text, const ClipList& clips, const ChainParams& params, int mergeKey)
{
    EditState after = m_state;
    after.deck().clips = clips;
    after.deck().params = params;
    push(text, std::move(after), mergeKey);
}

void Project::applyBlocks(const QString& text, const ClipList& clips, const BlockData& blocks, int mergeKey)
{
    EditState after = m_state;
    after.deck().clips = clips;
    after.deck().blocks = blocks;
    push(text, std::move(after), mergeKey);
}

void Project::tidy(EditState& s) const
{
    Sequence& q = s.seq();
    int64_t longest = 0;
    for (DeckState& deck : q.decks) {
        tidyBlocks(deck.clips, deck.blocks, [this](int id) {
            SourcePtr src = source(id);
            if (src && src->shift && !src->shift->clips.empty()) // named after what it was made from
                src = source(src->shift->clips.front().source);
            return src ? QFileInfo(src->path).completeBaseName() : tr("Block");
        });
        followClips(deck.clips, deck.autom, deck.params, deck.blocks);
        longest = std::max(longest, totalLength(deck.clips));
    }
    if (!q.dual)
        return;
    // Both decks are as long as the longer one, so every place in time exists on both
    for (DeckState& deck : q.decks)
        if (const int64_t len = totalLength(deck.clips); len < longest) {
            Clip gap{-1, 0, longest - len};
            gap.block = kGapBlock;
            deck.clips.push_back(gap);
            stampLanes(deck.clips, deck.autom);
        }
}

void Project::push(const QString& text, EditState after, int mergeKey)
{
    if (after.deck().clips != m_state.deck().clips) {
        const ClipList& clips = after.deck().clips;
        if (!after.seq().dual) { // with two decks the markers stay in time
            for (Marker& m : after.seq().markers)
                m.at = remapPosition(m_state.deck().clips, clips, m.at);
            sortMarkers(after.seq().markers);
        }
        tidy(after);
    }
    m_undo.push(new StateCommand(this, text, m_state, std::move(after), mergeKey));
}

void Project::applyClips(const QString& text, const ClipList& clips)
{
    apply(text, clips, m_state.deck().params);
}

void Project::applyTimeShift(const QString& text, const ClipList& clips, const std::function<int64_t(int64_t)>& place)
{
    EditState after = m_state;
    after.deck().clips = clips;
    if (!after.seq().dual) {
        for (Marker& m : after.seq().markers)
            m.at = place(m.at);
        sortMarkers(after.seq().markers);
    }
    if (after.deck().autom) {
        auto lanes = std::make_shared<AutoLanes>(*after.deck().autom);
        for (AutoLane& l : *lanes)
            for (AutoPoint& p : l.points)
                p.at = place(p.at);
        after.deck().autom = lanes;
    }
    stampLanes(after.deck().clips, after.deck().autom);
    tidy(after);
    m_undo.push(new StateCommand(this, text, m_state, std::move(after), -1));
}

void Project::applyParams(const QString& text, const ChainParams& params, int mergeKey)
{
    apply(text, m_state.deck().clips, params, mergeKey);
}

void Project::applyMarkers(const QString& text, MarkerList markers, int mergeKey)
{
    const int64_t len = length();
    for (Marker& m : markers)
        m.at = std::clamp<int64_t>(m.at, 0, len);
    sortMarkers(markers);
    if (markers == m_state.seq().markers)
        return;
    EditState after = m_state;
    after.seq().markers = std::move(markers);
    m_undo.push(new StateCommand(this, text, m_state, std::move(after), mergeKey));
}

void Project::applyRepairs(const QString& text, const RepairsPtr& repairs)
{
    EditState after = m_state;
    after.repairs = repairs;
    m_undo.push(new StateCommand(this, text, m_state, std::move(after), -1));
}

void Project::setState(const EditState& s)
{
    const int before = channels();
    m_state = s;
    rebuild();
    if (channels() != before)
        emit formatChanged();
    emit changed();
}

void Project::setCrossfadeShape(FadeShape s)
{
    if (s == m_xShape)
        return;
    m_xShape = s;
    rebuild();
    emit changed();
}

// Settings with what changes along the timeline
static ChainParamsPtr readyParams(const ChainParams& params, const AutoLanesPtr& lanes, int block = 0)
{
    auto p = std::make_shared<ChainParams>(params);
    p->autom = lanesAtWork(lanes, block, params);
    return p;
}

void Project::rebuild()
{
    const Sequence& q = m_state.seq();
    if ((m_fxPlace.target == FxTarget::Block && !spanOf(blockSpans(clips()), m_fxPlace.block)) || (m_fxPlace.target == FxTarget::Master && !q.dual))
        m_fxPlace = {};
    for (size_t k = 0; k < 2; ++k)
        m_deckPlans[k] = std::make_shared<RenderPlan>(q.decks[k].clips, m_sources, m_xShape, m_state.repairs);
    m_plan = m_deckPlans[size_t(q.active)];
    m_paramsPtr = readyParams(m_state.deck().params, m_state.deck().autom);
    m_program = makeProgram(q, m_sources, m_xShape, m_state.repairs);
}

ProgramPtr makeProgram(const Sequence& s, const SourceMap& sources, FadeShape shape, const RepairsPtr& repairs)
{
    const auto hasFx = [&](const DeckState& deck) {
        return std::any_of(deck.clips.begin(), deck.clips.end(), [&](const Clip& c) {
            const Block* b = c.block > 0 ? deck.blocks.find(c.block) : nullptr;
            return b && b->fx;
        });
    };
    if (!s.dual && !hasFx(s.decks[0]))
        return nullptr;
    auto p = std::make_shared<Program>();
    p->blockStage = hasFx(s.decks[0]) || (s.dual && hasFx(s.decks[1]));
    const bool solo = s.decks[0].solo || s.decks[1].solo;
    std::vector<RenderPlanPtr> whole;
    for (int k = 0; k < (s.dual ? 2 : 1); ++k) {
        const DeckState& deck = s.decks[size_t(k)];
        Program::Deck out;
        out.on = !s.dual || (!deck.mute && (!solo || deck.solo));
        out.params = readyParams(deck.params, deck.autom);
        const auto plan = std::make_shared<RenderPlan>(deck.clips, sources, shape, repairs);
        whole.push_back(plan);
        out.plan = plan;
        if (p->blockStage) {
            const auto fxOf = [&](int id) {
                const Block* b = id > 0 ? deck.blocks.find(id) : nullptr;
                return b ? b->fx : nullptr;
            };
            for (const BlockSpan& span : blockSpans(deck.clips))
                if (const ChainParamsPtr fx = fxOf(span.id)) {
                    Program::BlockFx b;
                    b.id = span.id;
                    b.params = readyParams(*fx, deck.autom, span.id);
                    b.plan = std::make_shared<RenderPlan>(plan->subset([&](const RenderPlan::Item& it) { return it.block == span.id; }));
                    b.from = span.from;
                    b.to = span.to;
                    for (const RenderPlan::Item& it : b.plan->items()) {
                        b.from = std::max<int64_t>(0, std::min(b.from, it.start - it.pre));
                        b.to = std::max(b.to, it.start + it.length + it.post);
                    }
                    out.blocks.push_back(std::move(b));
                }
            out.plan = std::make_shared<RenderPlan>(plan->subset([&](const RenderPlan::Item& it) { return !fxOf(it.block); }));
        }
        p->decks.push_back(std::move(out));
    }
    if (s.dual)
        p->master = readyParams(s.master, s.masterAutom);
    const auto level = [](const ChainParams& c) { return std::pow(10.0, c.masterGainDb / 20.0); };
    p->dry = std::make_shared<RenderPlan>(RenderPlan::together(whole, [&](int k, const RenderPlan::Item& it) {
        const DeckState& deck = s.decks[size_t(k)];
        double g = !p->decks[size_t(k)].on ? 0.0 : s.dual ? level(deck.params) : 1.0;
        const Block* b = p->blockStage && it.block > 0 ? deck.blocks.find(it.block) : nullptr;
        return b && b->fx ? g * level(*b->fx) : g;
    }));
    return p;
}

bool Project::isEmpty() const
{
    return std::all_of(m_state.sequences.begin(), m_state.sequences.end(), [](const Sequence& s) { return s.decks[0].clips.empty() && s.decks[1].clips.empty(); });
}

void Project::setCurrentSequence(int index)
{
    if (index < 0 || index >= int(m_state.sequences.size()) || index == m_state.current)
        return;
    m_fxBlocks.clear();
    m_fxPlace = {};
    EditState s = m_state;
    s.current = index;
    setState(s);
}

void Project::setActiveDeck(int deck)
{
    if (deck == m_state.seq().active || deck < 0 || deck > (m_state.seq().dual ? 1 : 0))
        return;
    m_state.seq().active = deck;
    m_plan = m_deckPlans[size_t(deck)];
    m_paramsPtr = readyParams(m_state.deck().params, m_state.deck().autom);
    m_fxBlocks.clear();
    m_fxPlace = {};
    emit changed();
    emit fxPlaceChanged();
}

void Project::addSequence(const QString& name, bool copy)
{
    EditState after = m_state;
    Sequence s;
    if (copy)
        s = after.seq();
    else { // the same channels, so that the project stays 1CH or 2CH
        for (DeckState& d : s.decks)
            d.params.outChannels = channels();
        s.master.outChannels = channels();
    }
    s.name = name;
    s.id = 1;
    for (const Sequence& q : after.sequences)
        s.id = std::max(s.id, q.id + 1);
    after.sequences.insert(after.sequences.begin() + after.current + 1, std::move(s));
    ++after.current;
    m_undo.push(new StateCommand(this, copy ? tr("Copy the sequence") : tr("New sequence"), m_state, std::move(after), -1));
}

void Project::removeSequence(int index)
{
    if (m_state.sequences.size() < 2 || index < 0 || index >= int(m_state.sequences.size()))
        return;
    EditState after = m_state;
    after.sequences.erase(after.sequences.begin() + index);
    if (after.current > index || after.current >= int(after.sequences.size()))
        --after.current;
    m_undo.push(new StateCommand(this, tr("Delete the sequence"), m_state, std::move(after), -1));
}

void Project::renameSequence(int index, const QString& name)
{
    if (index < 0 || index >= int(m_state.sequences.size()) || name.isEmpty() || m_state.sequences[size_t(index)].name == name)
        return;
    EditState after = m_state;
    after.sequences[size_t(index)].name = name;
    m_undo.push(new StateCommand(this, tr("Rename the sequence"), m_state, std::move(after), -1));
}

void Project::moveSequence(int from, int to)
{
    const int n = int(m_state.sequences.size());
    if (from == to || from < 0 || to < 0 || from >= n || to >= n)
        return;
    EditState after = m_state;
    const int shown = after.seq().id;
    Sequence s = std::move(after.sequences[size_t(from)]);
    after.sequences.erase(after.sequences.begin() + from);
    after.sequences.insert(after.sequences.begin() + to, std::move(s));
    for (int i = 0; i < n; ++i)
        if (after.sequences[size_t(i)].id == shown)
            after.current = i;
    m_undo.push(new StateCommand(this, tr("Move the sequence"), m_state, std::move(after), -1));
}

void Project::applySequence(const QString& text, Sequence s, int mergeKey)
{
    EditState after = m_state;
    after.seq() = std::move(s);
    if (!after.seq().dual)
        after.seq().active = 0;
    tidy(after);
    m_undo.push(new StateCommand(this, text, m_state, std::move(after), mergeKey));
}

void Project::setFxPlace(const FxPlace& p)
{
    if (p == m_fxPlace)
        return;
    m_fxPlace = p;
    emit fxPlaceChanged();
}

void Project::setFxBlocks(const std::vector<int>& ids)
{
    if (ids == m_fxBlocks)
        return;
    m_fxBlocks = ids;
    if (m_fxPlace.target == FxTarget::Block)
        m_fxPlace = ids.empty() ? FxPlace{} : FxPlace{FxTarget::Block, ids.front()};
    emit fxPlaceChanged();
}

// Puts a lane in, in place of the one there was; without points it only goes
static void putLane(EditState& s, const Project::FxPlace& p, const AutoLane& lane)
{
    Sequence& q = s.seq();
    const bool master = p.target == Project::FxTarget::Master && q.dual;
    AutoLanesPtr& all = master ? q.masterAutom : s.deck().autom;
    auto list = all ? std::make_shared<AutoLanes>(*all) : std::make_shared<AutoLanes>();
    std::erase_if(*list, [&](const AutoLane& l) { return l.block == lane.block && l.param == lane.param; });
    if (!lane.points.empty())
        list->push_back(lane);
    all = list->empty() ? nullptr : AutoLanesPtr(list);
    if (!master)
        stampLanes(s.deck().clips, all);
}

// What differs between two states of the settings, done to `target` as well
static QJsonValue changeAlso(const QJsonValue& target, const QJsonValue& before, const QJsonValue& after)
{
    if (before == after)
        return target;
    if (target.isObject() && before.isObject() && after.isObject()) {
        QJsonObject o = target.toObject();
        const QJsonObject a = before.toObject(), b = after.toObject();
        for (const QString& k : a.keys())
            if (!b.contains(k))
                o.remove(k);
        for (auto it = b.begin(); it != b.end(); ++it)
            if (a.value(it.key()) != it.value())
                o[it.key()] = o.contains(it.key()) && a.contains(it.key()) ? changeAlso(o.value(it.key()), a.value(it.key()), it.value()) : QJsonValue(it.value());
        return o;
    }
    if (target.isArray() && before.isArray() && after.isArray()) {
        QJsonArray t = target.toArray();
        const QJsonArray a = before.toArray(), b = after.toArray();
        if (t.size() == a.size() && a.size() == b.size() && t.size() < 64) {
            for (int i = 0; i < t.size(); ++i)
                t[i] = changeAlso(t[i], a[i], b[i]);
            return t;
        }
    }
    return after;
}

static void putParams(EditState& after, const Project::FxPlace& p, const ChainParams& params, const std::vector<int>& ids)
{
    if (p.target == Project::FxTarget::Master && after.seq().dual) {
        after.seq().master = params;
    } else if (p.target == Project::FxTarget::Block) {
        const auto fx = std::make_shared<ChainParams>(params);
        const Block* shown = after.deck().blocks.find(p.block);
        const ChainParams none;
        const QJsonObject before = chainParamsToJson(shown && shown->fx ? *shown->fx : none), now = chainParamsToJson(params);
        for (Block& b : after.deck().blocks.blocks)
            if (b.id == p.block)
                b.fx = fx;
            else if (std::find(ids.begin(), ids.end(), b.id) != ids.end()) // only what was changed: each keeps the rest of its own
                b.fx = std::make_shared<ChainParams>(chainParamsFromJson(changeAlso(chainParamsToJson(b.fx ? *b.fx : none), before, now).toObject()));
    } else {
        after.deck().params = params;
    }
}

void Project::applyFx(const QString& text, const ChainParams& params, int mergeKey)
{
    if (mergeKey >= 0) { // the same knob of another place is a step of its own
        const int place = m_fxPlace.target == FxTarget::Master ? 0 : m_fxPlace.target == FxTarget::Deck ? 1 + sequence().active : 3 + m_fxPlace.block;
        mergeKey += 1000000 + (place % 1000) * 100000;
    }
    const ChainParams still = fxParams(), shown = fxShown();
    ChainParams p = params;
    p.autom = nullptr;
    // Linked: what was done to one side is done to the other
    for (const LinkedPair& k : kLinkedPairs)
        if (p.*k.on && p.*k.right != k.other(p.*k.left)) {
            if (p.*k.right != shown.*k.right && p.*k.left == shown.*k.left)
                p.*k.left = k.other(p.*k.right);
            else
                p.*k.right = k.other(p.*k.left);
        }
    EditState after = m_state;
    bool lanes = false;
    if (const AutoLanesPtr work = fxLanes()) {
        for (const AutoLane& w : *work) {
            const AutoParam& info = autoParams()[size_t(w.param)];
            const double v = info.get(p), stay = info.get(still);
            const bool differs = std::abs(info.toUnit(v) - info.toUnit(info.get(shown))) > 1e-9;
            info.set(p, stay);
            const AutoLane* own = lane(m_fxPlace, w.param);
            if (!differs || m_fxMoving || !own || linkedParam(w.param, p) != w.param)
                continue;
            AutoLane l = *own;
            l.points[size_t(addLanePoint(l, m_fxTime, stay))].value = v;
            putLane(after, m_fxPlace, l);
            lanes = true;
        }
    }
    putParams(after, m_fxPlace, p, m_fxBlocks);
    if (!lanes && m_fxMoving && fxAutomated() && chainParamsToJson(p) == chainParamsToJson(still))
        return; // only what the lanes are moving now
    m_undo.push(new StateCommand(this, text, m_state, std::move(after), mergeKey));
}

const AutoLanes* Project::lanesAt(const FxPlace& p, int deck) const
{
    const Sequence& s = m_state.seq();
    if (p.target == FxTarget::Master && s.dual)
        return s.masterAutom.get();
    return s.decks[size_t(deck < 0 ? s.active : deck)].autom.get();
}

AutoLanesPtr Project::fxLanes() const
{
    const Sequence& s = m_state.seq();
    const bool master = m_fxPlace.target == FxTarget::Master && s.dual;
    return lanesAtWork(master ? s.masterAutom : s.decks[size_t(s.active)].autom, m_fxPlace.target == FxTarget::Block ? m_fxPlace.block : 0, fxParams());
}

ChainParams Project::fxShown() const
{
    ChainParams p = fxParams();
    if (const AutoLanesPtr lanes = fxLanes())
        for (const AutoLane& l : *lanes)
            autoParams()[size_t(l.param)].set(p, laneValue(l, double(m_fxTime)));
    return p;
}

void Project::setFxTime(int64_t t, bool moving)
{
    m_fxTime = t;
    m_fxMoving = moving;
}

void Project::applyLane(const FxPlace& p, const QString& text, AutoLane lane, int mergeKey)
{
    EditState after = m_state;
    lane.block = p.target == FxTarget::Block ? p.block : 0;
    if (lane.block > 0)
        if (Block* b = after.deck().blocks.find(lane.block); b && !b->fx)
            b->fx = std::make_shared<ChainParams>();
    putLane(after, p, lane);
    m_undo.push(new StateCommand(this, text, m_state, std::move(after), mergeKey));
}

void Project::setLinked(int pair, bool on)
{
    ChainParams p = fxParams();
    const LinkedPair& k = kLinkedPairs[pair];
    if (p.*k.on == on)
        return;
    p.*k.on = on;
    const int left = autoParam(k.left), right = autoParam(k.right);
    EditState after = m_state;
    // R goes along with L from now on, or on its own from where it is
    AutoLane r;
    if (const AutoLane* l = lane(m_fxPlace, left); l && !on) {
        r = *l;
        for (AutoPoint& x : r.points)
            x.value = k.other(x.value);
    }
    r.param = right;
    r.block = m_fxPlace.target == FxTarget::Block ? m_fxPlace.block : 0;
    putLane(after, m_fxPlace, r);
    if (on)
        p.*k.right = k.other(p.*k.left);
    putParams(after, m_fxPlace, p, m_fxBlocks);
    m_undo.push(new StateCommand(this, on ? tr("Link L and R") : tr("L and R on their own"), m_state, std::move(after), -1));
}

void Project::clearBlockFx()
{
    EditState after = m_state;
    bool any = false;
    for (Block& b : after.deck().blocks.blocks)
        if (b.fx && std::find(m_fxBlocks.begin(), m_fxBlocks.end(), b.id) != m_fxBlocks.end()) {
            b.fx = nullptr;
            any = true;
        }
    if (any && after.deck().autom) {
        auto list = std::make_shared<AutoLanes>(*after.deck().autom);
        std::erase_if(*list, [&](const AutoLane& l) { return l.block > 0 && std::find(m_fxBlocks.begin(), m_fxBlocks.end(), l.block) != m_fxBlocks.end(); });
        after.deck().autom = list->empty() ? nullptr : AutoLanesPtr(list);
        stampLanes(after.deck().clips, after.deck().autom);
    }
    if (any)
        m_undo.push(new StateCommand(this, tr("Take off the block's effects"), m_state, std::move(after), -1));
}

const ChainParams& Project::paramsAt(const FxPlace& p) const
{
    static const ChainParams none;
    if (p.target == FxTarget::Master && sequence().dual)
        return sequence().master;
    if (p.target == FxTarget::Block) {
        const Block* b = blocks().find(p.block);
        return b && b->fx ? *b->fx : none;
    }
    return params();
}

void Project::applyParamsAt(const FxPlace& p, const QString& text, const ChainParams& params, int mergeKey, const std::vector<int>& ids)
{
    EditState after = m_state;
    ChainParams plain = params;
    plain.autom = nullptr;
    putParams(after, p, plain, ids);
    m_undo.push(new StateCommand(this, text, m_state, std::move(after), mergeKey));
}

// ---------------------------------------------------------------- JSON

QJsonObject chainParamsToJson(const ChainParams& p)
{
    QJsonObject o;
    o[u"outChannels"] = p.outChannels;
    o[u"monoMode"] = int(p.monoMode);
    o[u"invertL"] = p.invertL;
    o[u"invertR"] = p.invertR;
    o[u"invertMono"] = p.invertMono;
    o[u"trimLDb"] = p.trimLDb;
    o[u"trimRDb"] = p.trimRDb;
    o[u"panL"] = p.panL;
    o[u"panR"] = p.panR;
    o[u"linkLevel"] = p.linkLevel;
    o[u"linkPan"] = p.linkPan;
    o[u"volumeLDb"] = p.volLDb; // -60: silence
    o[u"volumeRDb"] = p.volRDb;
    o[u"linkVolume"] = p.linkVolume;
    o[u"drOn"] = p.drOn;
    o[u"drThresholdDb"] = p.drThresholdDb;
    o[u"deOn"] = p.deOn;
    o[u"deFreqHz"] = p.deFreqHz;
    o[u"deThresholdDb"] = p.deThresholdDb;
    o[u"deRangeDb"] = p.deRangeDb;
    o[u"nrOn"] = p.nrOn;
    o[u"nrReductionDb"] = p.nrReductionDb;
    o[u"nrSensitivityDb"] = p.nrSensitivityDb;
    o[u"nrFftSize"] = p.nrFftSize;
    QJsonArray prof;
    for (float v : p.nrProfile)
        prof.append(double(v));
    o[u"nrProfile"] = prof;
    o[u"gateOn"] = p.gateOn;
    o[u"gateThresholdDb"] = p.gateThresholdDb;
    o[u"gateRangeDb"] = p.gateRangeDb;
    o[u"gateAttackMs"] = p.gateAttackMs;
    o[u"gateHoldMs"] = p.gateHoldMs;
    o[u"gateReleaseMs"] = p.gateReleaseMs;
    o[u"eqOn"] = p.eqOn;
    QJsonArray eq;
    for (const EqBand& b : p.eq) {
        QJsonObject e;
        e[u"on"] = b.on;
        e[u"type"] = int(b.type);
        e[u"freq"] = b.freq;
        e[u"gainDb"] = b.gainDb;
        e[u"q"] = b.q;
        e[u"slope"] = b.slope;
        eq.append(e);
    }
    o[u"eq"] = eq;
    o[u"compOn"] = p.compOn;
    o[u"compThresholdDb"] = p.compThresholdDb;
    o[u"compRatio"] = p.compRatio;
    o[u"compAttackMs"] = p.compAttackMs;
    o[u"compReleaseMs"] = p.compReleaseMs;
    o[u"compKneeDb"] = p.compKneeDb;
    o[u"compMakeupDb"] = p.compMakeupDb;
    o[u"compAutoMakeup"] = p.compAutoMakeup;
    o[u"masterGainDb"] = p.masterGainDb;
    o[u"limOn"] = p.limOn;
    o[u"limCeilingDb"] = p.limCeilingDb;
    o[u"limReleaseMs"] = p.limReleaseMs;
    return o;
}

ChainParams chainParamsFromJson(const QJsonObject& o)
{
    ChainParams p;
    const auto d = [&o](const char16_t* k, double def) { return o.value(QStringView(k)).toDouble(def); };
    const auto b = [&o](const char16_t* k, bool def) { return o.value(QStringView(k)).toBool(def); };
    p.outChannels = o.value(u"outChannels").toInt(2) == 1 ? 1 : 2;
    p.monoMode = MonoMode(std::clamp(o.value(u"monoMode").toInt(0), 0, 2));
    p.invertL = b(u"invertL", false);
    p.invertR = b(u"invertR", false);
    p.invertMono = b(u"invertMono", false);
    p.trimLDb = std::clamp(d(u"trimLDb", 0.0), -12.0, 12.0);
    p.trimRDb = std::clamp(d(u"trimRDb", 0.0), -12.0, 12.0);
    p.panL = std::clamp(d(u"panL", -100.0), -100.0, 100.0);
    p.panR = std::clamp(d(u"panR", 100.0), -100.0, 100.0);
    p.linkLevel = b(u"linkLevel", true) && p.trimLDb == p.trimRDb; // before 1.5.0 there was no link
    p.linkPan = b(u"linkPan", true) && p.panL == -p.panR;
    p.volLDb = std::clamp(d(u"volumeLDb", 0.0), kMeterFloorDb, kVolumeTopDb);
    p.volRDb = std::clamp(d(u"volumeRDb", 0.0), kMeterFloorDb, kVolumeTopDb);
    p.linkVolume = b(u"linkVolume", true) && p.volLDb == p.volRDb;
    p.drOn = b(u"drOn", false);
    p.drThresholdDb = std::clamp(d(u"drThresholdDb", p.drThresholdDb), -120.0, -50.0);
    p.deOn = b(u"deOn", false);
    p.deFreqHz = std::clamp(d(u"deFreqHz", p.deFreqHz), 2000.0, 12000.0);
    p.deThresholdDb = std::clamp(d(u"deThresholdDb", p.deThresholdDb), -60.0, 0.0);
    p.deRangeDb = std::clamp(d(u"deRangeDb", p.deRangeDb), 0.0, 24.0);
    p.nrOn = b(u"nrOn", false);
    p.nrReductionDb = d(u"nrReductionDb", p.nrReductionDb);
    p.nrSensitivityDb = d(u"nrSensitivityDb", p.nrSensitivityDb);
    p.nrFftSize = o.value(u"nrFftSize").toInt(0);
    for (const QJsonValue& v : o.value(u"nrProfile").toArray())
        p.nrProfile.push_back(float(v.toDouble()));
    p.gateOn = b(u"gateOn", false);
    p.gateThresholdDb = d(u"gateThresholdDb", p.gateThresholdDb);
    p.gateRangeDb = d(u"gateRangeDb", p.gateRangeDb);
    p.gateAttackMs = d(u"gateAttackMs", p.gateAttackMs);
    p.gateHoldMs = d(u"gateHoldMs", p.gateHoldMs);
    p.gateReleaseMs = d(u"gateReleaseMs", p.gateReleaseMs);
    p.eqOn = b(u"eqOn", false);
    const QJsonArray eq = o.value(u"eq").toArray();
    for (int i = 0; i < kEqBands && i < eq.size(); ++i) {
        const QJsonObject e = eq[i].toObject();
        EqBand& band = p.eq[size_t(i)];
        band.on = e.value(u"on").toBool(false);
        band.type = EqType(std::clamp(e.value(u"type").toInt(int(band.type)), 0, 4));
        band.freq = e.value(u"freq").toDouble(band.freq);
        band.gainDb = e.value(u"gainDb").toDouble(band.gainDb);
        band.q = e.value(u"q").toDouble(band.q);
        band.slope = e.value(u"slope").toInt(12) >= 24 ? 24 : 12;
    }
    p.compOn = b(u"compOn", false);
    p.compThresholdDb = d(u"compThresholdDb", p.compThresholdDb);
    p.compRatio = d(u"compRatio", p.compRatio);
    p.compAttackMs = d(u"compAttackMs", p.compAttackMs);
    p.compReleaseMs = d(u"compReleaseMs", p.compReleaseMs);
    p.compKneeDb = d(u"compKneeDb", p.compKneeDb);
    p.compMakeupDb = d(u"compMakeupDb", p.compMakeupDb);
    p.compAutoMakeup = b(u"compAutoMakeup", true);
    p.masterGainDb = d(u"masterGainDb", 0.0);
    p.limOn = b(u"limOn", false);
    p.limCeilingDb = d(u"limCeilingDb", p.limCeilingDb);
    p.limReleaseMs = d(u"limReleaseMs", p.limReleaseMs);
    return p;
}

static QJsonArray clipsToJson(const ClipList& list)
{
    QJsonArray clips;
    for (const Clip& c : list) {
        QJsonObject o;
        o[u"source"] = c.source;
        o[u"srcStart"] = qint64(c.srcStart);
        o[u"length"] = qint64(c.length);
        o[u"fadeIn"] = qint64(c.fadeIn);
        o[u"fadeInOffset"] = qint64(c.fadeInOffset);
        o[u"fadeOut"] = qint64(c.fadeOut);
        o[u"fadeOutOffset"] = qint64(c.fadeOutOffset);
        o[u"fadeInShape"] = int(c.fadeInShape);
        o[u"fadeOutShape"] = int(c.fadeOutShape);
        o[u"gainDb"] = c.gainDb;
        o[u"xfade"] = qint64(c.xfade);
        if (c.xTrimBefore > 0)
            o[u"xTrimBefore"] = qint64(c.xTrimBefore);
        if (c.xTrim > 0)
            o[u"xTrim"] = qint64(c.xTrim);
        if (c.block != 0)
            o[u"block"] = c.block;
        if (c.xShape >= 0)
            o[u"xShape"] = c.xShape;
        clips.append(o);
    }
    return clips;
}

static ClipList clipsFromJson(const QJsonArray& array)
{
    ClipList list;
    for (const QJsonValue& v : array) {
        const QJsonObject o = v.toObject();
        Clip c;
        c.source = o.value(u"source").toInt(-1);
        c.srcStart = o.value(u"srcStart").toInteger();
        c.length = o.value(u"length").toInteger();
        c.fadeIn = o.value(u"fadeIn").toInteger();
        c.fadeInOffset = o.value(u"fadeInOffset").toInteger();
        c.fadeOut = o.value(u"fadeOut").toInteger();
        c.fadeOutOffset = o.value(u"fadeOutOffset").toInteger();
        c.fadeInShape = FadeShape(std::clamp(o.value(u"fadeInShape").toInt(1), 0, kFadeShapeCount - 1));
        c.fadeOutShape = FadeShape(std::clamp(o.value(u"fadeOutShape").toInt(1), 0, kFadeShapeCount - 1));
        c.gainDb = o.value(u"gainDb").toDouble();
        c.xfade = o.value(u"xfade").toInteger();
        c.xTrimBefore = std::max<int64_t>(0, o.value(u"xTrimBefore").toInteger());
        c.xTrim = std::clamp<int64_t>(o.value(u"xTrim").toInteger(), 0, std::max<int64_t>(0, c.srcStart));
        c.block = std::max(kGapBlock, o.value(u"block").toInt());
        c.xShape = std::clamp(o.value(u"xShape").toInt(-1), -1, kFadeShapeCount - 1);
        if (c.length > 0)
            list.push_back(c);
    }
    return list;
}

static QJsonArray repairsToJson(const RepairMap& map, const SourceMap& sources)
{
    QJsonArray repairs;
    for (const auto& [id, r] : map) {
        const auto found = sources.find(id);
        const SourcePtr src = found == sources.end() ? nullptr : found->second;
        QJsonObject o;
        o[u"source"] = id;
        o[u"frames"] = qint64(src ? src->frames : 0);
        QJsonArray list;
        for (int c = 0; c < 2; ++c)
            for (const RepairPatch& p : r->ch[c]) {
                QJsonObject q;
                q[u"channel"] = c;
                q[u"start"] = qint64(p.start);
                q[u"samples"] = QString::fromLatin1( // 32-bit float, little-endian
                    QByteArray(reinterpret_cast<const char*>(p.samples.data()), qsizetype(p.samples.size() * 4)).toBase64());
                list.append(q);
            }
        o[u"patches"] = list;
        if (r->hasDc()) {
            QJsonArray dc;
            for (const auto& v : r->dc)
                dc.append(QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(v.data()), qsizetype(v.size() * 4)).toBase64()));
            o[u"dc"] = dc;
            o[u"dcStep"] = qint64(r->dcStep);
        }
        repairs.append(o);
    }
    return repairs;
}

// `lengths`: frames of each source when it was saved
static std::shared_ptr<RepairMap> repairsFromJson(const QJsonArray& array, std::map<int, int64_t>* lengths)
{
    auto repairs = std::make_shared<RepairMap>();
    for (const QJsonValue& v : array) {
        const QJsonObject o = v.toObject();
        std::map<int, std::vector<RepairPatch>> one;
        const int id = o.value(u"source").toInt();
        for (const QJsonValue& w : o.value(u"patches").toArray()) {
            const QJsonObject q = w.toObject();
            const QByteArray data = QByteArray::fromBase64(q.value(u"samples").toString().toLatin1());
            RepairPatch p;
            p.channel = q.value(u"channel").toInt() == 1 ? 1 : 0;
            p.start = q.value(u"start").toInteger();
            p.samples.resize(size_t(data.size() / 4));
            std::memcpy(p.samples.data(), data.constData(), p.samples.size() * 4);
            const bool sane = std::all_of(p.samples.begin(), p.samples.end(), [](float x) { return std::isfinite(x); });
            if (p.start >= 0 && !p.samples.empty() && sane)
                one[id].push_back(std::move(p));
        }
        auto rep = std::make_shared<SourceRepairs>();
        if (!one.empty())
            *rep = *addRepairs(nullptr, {}, one)->at(id); // sorted and joined; the peaks come with the source
        rep->dcStep = o.value(u"dcStep").toInteger();
        const QJsonArray dc = o.value(u"dc").toArray();
        for (int c = 0; c < 2 && c < dc.size() && rep->dcStep > 0; ++c) {
            const QByteArray data = QByteArray::fromBase64(dc[c].toString().toLatin1());
            std::vector<float> x(size_t(data.size() / 4));
            std::memcpy(x.data(), data.constData(), x.size() * 4);
            if (std::all_of(x.begin(), x.end(), [](float y) { return std::abs(y) <= 4.0f; }))
                rep->dc[c] = std::move(x);
        }
        if (rep->count() == 0 && !rep->hasDc())
            continue;
        (*repairs)[id] = rep;
        if (const int64_t frames = o.value(u"frames").toInteger(); frames > 0)
            (*lengths)[id] = frames;
    }
    return repairs;
}

QJsonObject timeShiftToJson(const TimeShift& t, const SourceMap& sources)
{
    QJsonObject o;
    o[u"clips"] = clipsToJson(t.clips);
    o[u"from"] = qint64(t.from);
    o[u"to"] = qint64(t.to);
    o[u"outFrom"] = qint64(t.outFrom);
    o[u"outTo"] = qint64(t.outTo);
    o[u"frames"] = qint64(t.frames);
    o[u"mode"] = int(t.mode);
    o[u"voice"] = t.voice;
    o[u"shape"] = int(t.shape);
    if (t.repairs)
        o[u"repairs"] = repairsToJson(*t.repairs, sources);
    return o;
}

// Null: the description makes no sense (a damaged file)
static TimeShiftPtr timeShiftFromJson(const QJsonObject& o)
{
    auto t = std::make_shared<TimeShift>();
    t->clips = clipsFromJson(o.value(u"clips").toArray());
    t->from = o.value(u"from").toInteger();
    t->to = o.value(u"to").toInteger();
    t->outFrom = o.value(u"outFrom").toInteger();
    t->outTo = o.value(u"outTo").toInteger();
    t->frames = o.value(u"frames").toInteger();
    t->voice = o.value(u"voice").toBool(true);
    t->mode = ShiftMode(std::clamp(o.value(u"mode").toInt(1), 0, 2));
    t->shape = FadeShape(std::clamp(o.value(u"shape").toInt(1), 0, kFadeShapeCount - 1));
    std::map<int, int64_t> lengths;
    if (auto r = repairsFromJson(o.value(u"repairs").toArray(), &lengths); !r->empty())
        t->repairs = r;
    const int64_t in = totalLength(t->clips);
    const bool sane = t->from >= 0 && t->to > t->from && t->to <= in && t->outFrom >= 0 && t->outTo > t->outFrom && t->outTo <= t->frames &&
                      t->factor() > 0.4 && t->factor() < 2.5 && t->frames - t->outTo <= int64_t(2.5 * double(in - t->to)) + 16;
    return sane ? t : nullptr;
}

static QJsonArray markersToJson(const MarkerList& list)
{
    QJsonArray markers;
    for (const Marker& m : list) {
        QJsonObject o;
        o[u"at"] = qint64(m.at);
        o[u"name"] = m.name;
        markers.append(o);
    }
    return markers;
}

static MarkerList markersFromJson(const QJsonArray& array)
{
    MarkerList markers;
    for (const QJsonValue& v : array) {
        const QJsonObject o = v.toObject();
        markers.push_back({std::max<int64_t>(0, o.value(u"at").toInteger()), o.value(u"name").toString()});
    }
    sortMarkers(markers);
    return markers;
}

static QJsonArray lanesToJson(const AutoLanesPtr& lanes)
{
    QJsonArray out;
    if (lanes)
        for (const AutoLane& l : *lanes) {
            QJsonObject o;
            o[u"setting"] = QString::fromLatin1(autoParams()[size_t(l.param)].key);
            if (l.block > 0)
                o[u"block"] = l.block;
            o[u"on"] = l.on;
            QJsonArray points;
            for (const AutoPoint& p : l.points)
                points.append(QJsonArray{qint64(p.at), p.value, int(p.curve), p.bend});
            o[u"points"] = points;
            out.append(o);
        }
    return out;
}

static AutoLanesPtr lanesFromJson(const QJsonArray& array)
{
    auto lanes = std::make_shared<AutoLanes>();
    for (const QJsonValue& v : array) {
        const QJsonObject o = v.toObject();
        AutoLane l;
        l.param = autoParam(o.value(u"setting").toString().toLatin1().constData());
        l.block = std::max(0, o.value(u"block").toInt());
        l.on = o.value(u"on").toBool(true);
        if (l.param < 0 || findLane(lanes.get(), l.block, l.param))
            continue;
        const AutoParam& info = autoParams()[size_t(l.param)];
        for (const QJsonValue& x : o.value(u"points").toArray()) {
            const QJsonArray a = x.toArray();
            l.points.push_back({std::max<int64_t>(0, a.at(0).toInteger()), std::clamp(a.at(1).toDouble(), info.min, info.max),
                                AutoCurve(std::clamp(a.at(2).toInt(), 0, 3)), std::clamp(a.at(3).toDouble(), -20.0, 20.0)});
        }
        std::stable_sort(l.points.begin(), l.points.end(), [](const AutoPoint& a, const AutoPoint& b) { return a.at < b.at; });
        if (!l.points.empty())
            lanes->push_back(std::move(l));
    }
    return lanes->empty() ? nullptr : AutoLanesPtr(lanes);
}

// Clips, blocks, groups and effects
static void deckToJson(const DeckState& deck, QJsonObject& root)
{
    root[u"clips"] = clipsToJson(deck.clips);
    QJsonArray blocks, groups;
    std::vector<int> used;
    for (const BlockSpan& s : blockSpans(deck.clips))
        if (const Block* b = deck.blocks.find(s.id)) {
            QJsonObject o;
            o[u"id"] = b->id;
            o[u"name"] = b->name;
            o[u"color"] = b->color;
            if (const BlockGroup* g = deck.blocks.group(b->group)) {
                o[u"group"] = g->id;
                if (std::find(used.begin(), used.end(), g->id) == used.end()) {
                    used.push_back(g->id);
                    QJsonObject og;
                    og[u"id"] = g->id;
                    og[u"name"] = g->name;
                    og[u"color"] = g->color;
                    groups.append(og);
                }
            }
            if (b->cut)
                o[u"cut"] = true;
            if (b->fx)
                o[u"effects"] = chainParamsToJson(*b->fx);
            blocks.append(o);
        }
    root[u"blocks"] = blocks;
    if (!groups.isEmpty())
        root[u"groups"] = groups;
    root[u"effects"] = chainParamsToJson(deck.params);
    if (deck.autom)
        root[u"automation"] = lanesToJson(deck.autom);
}

static DeckState deckFromJson(const QJsonObject& root)
{
    DeckState deck;
    deck.clips = clipsFromJson(root.value(u"clips").toArray());
    const auto color = [](const QJsonObject& o) { return std::clamp(o.value(u"color").toInt(), 0, kBlockColors - 1); };
    for (const QJsonValue& v : root.value(u"groups").toArray()) {
        const QJsonObject o = v.toObject();
        if (const int id = o.value(u"id").toInt(); id > 0 && !deck.blocks.group(id))
            deck.blocks.groups.push_back({id, o.value(u"name").toString(), color(o)});
    }
    for (const QJsonValue& v : root.value(u"blocks").toArray()) {
        const QJsonObject o = v.toObject();
        const int group = o.value(u"group").toInt();
        ChainParamsPtr fx;
        if (const QJsonValue e = o.value(u"effects"); e.isObject())
            fx = std::make_shared<ChainParams>(chainParamsFromJson(e.toObject()));
        if (const int id = o.value(u"id").toInt(); id > 0 && !deck.blocks.find(id))
            deck.blocks.blocks.push_back({id, o.value(u"name").toString(), color(o), deck.blocks.group(group) ? group : 0, fx, o.value(u"cut").toBool()});
    }
    deck.params = chainParamsFromJson(root.value(u"effects").toObject());
    deck.mute = root.value(u"mute").toBool();
    deck.solo = root.value(u"solo").toBool();
    deck.autom = lanesFromJson(root.value(u"automation").toArray());
    stampLanes(deck.clips, deck.autom);
    return deck;
}

bool Project::save(const QString& path, QString* error)
{
    QJsonObject root;
    root[u"app"] = QStringLiteral("Tapecut");
    // Time shifts in use: how to make them again (older versions of Tapecut cannot, so they refuse the file)
    QJsonArray shifts;
    const auto inUse = [this](int id) {
        return std::any_of(m_state.sequences.begin(), m_state.sequences.end(), [id](const Sequence& q) {
            return std::any_of(q.decks.begin(), q.decks.end(), [id](const DeckState& deck) {
                return std::any_of(deck.clips.begin(), deck.clips.end(), [id](const Clip& c) { return c.source == id; });
            });
        });
    };
    QJsonArray tones;
    for (const auto& [id, t] : m_tones) {
        const bool shifted = std::any_of(m_shifts.begin(), m_shifts.end(), [&, id = id](const auto& x) {
            return inUse(x.first) && std::any_of(x.second->clips.begin(), x.second->clips.end(), [id](const Clip& c) { return c.source == id; });
        });
        if (!inUse(id) && !shifted)
            continue;
        QJsonObject o = toneToJson(*t);
        o[u"id"] = id;
        tones.append(o);
    }
    for (const auto& [id, t] : m_shifts) {
        if (!inUse(id))
            continue;
        QJsonObject o = timeShiftToJson(*t, m_sources);
        o[u"id"] = id;
        shifts.append(o);
    }
    // One sequence with one deck is saved as ever; more than that is unknown to versions before 1.5.0
    const Sequence& first = m_state.sequences.front();
    const bool plain = tones.isEmpty() && first.decks[0].params.volLDb == 0 && first.decks[0].params.volRDb == 0 && !first.decks[0].autom && m_state.sequences.size() == 1 && !first.dual && first.decks[1].clips.empty() &&
                       std::none_of(first.decks[0].blocks.blocks.begin(), first.decks[0].blocks.blocks.end(), [](const Block& b) { return b.fx != nullptr; });
    root[u"version"] = !plain ? 3 : shifts.isEmpty() ? 1 : 2;
    if (!shifts.isEmpty())
        root[u"timeShifts"] = shifts;
    if (!tones.isEmpty())
        root[u"tones"] = tones;
    root[u"sampleRate"] = m_rate;
    root[u"sampleFormat"] = int(m_format);
    const QDir base = QFileInfo(path).absoluteDir();
    QJsonArray sources;
    for (const auto& [id, s] : m_sources) {
        if (s->shift || s->tone)
            continue;
        QJsonObject o;
        o[u"id"] = id;
        o[u"path"] = QDir::toNativeSeparators(s->path);
        o[u"relativePath"] = base.relativeFilePath(s->path);
        sources.append(o);
    }
    root[u"sources"] = sources;
    if (plain) {
        deckToJson(first.decks[0], root);
        root[u"markers"] = markersToJson(first.markers);
    } else {
        QJsonArray sequences;
        for (const Sequence& q : m_state.sequences) {
            QJsonObject o;
            o[u"id"] = q.id;
            o[u"name"] = q.name;
            QJsonArray decks;
            for (const DeckState& deck : q.decks) {
                QJsonObject od;
                deckToJson(deck, od);
                od[u"mute"] = deck.mute;
                od[u"solo"] = deck.solo;
                decks.append(od);
            }
            o[u"decks"] = decks;
            o[u"active"] = q.active;
            o[u"dual"] = q.dual;
            o[u"master"] = chainParamsToJson(q.master);
            if (q.masterAutom)
                o[u"masterAutomation"] = lanesToJson(q.masterAutom);
            o[u"markers"] = markersToJson(q.markers);
            sequences.append(o);
        }
        root[u"sequences"] = sequences;
        root[u"currentSequence"] = m_state.current;
    }
    if (plain && !first.name.isEmpty())
        root[u"sequenceName"] = first.name;
    if (m_state.repairs)
        root[u"repairs"] = repairsToJson(*m_state.repairs, m_sources);
    if (!m_memo.isEmpty())
        root[u"memo"] = m_memo;
    if (!m_presets.isEmpty())
        root[u"presets"] = m_presets;

    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        *error = tr("The project cannot be saved: %1").arg(f.errorString());
        return false;
    }
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!f.commit()) {
        *error = tr("The project cannot be saved: %1").arg(f.errorString());
        return false;
    }
    m_path = QFileInfo(path).absoluteFilePath();
    m_forcedModified = false;
    m_undo.setClean();
    emit modifiedChanged();
    return true;
}

bool Project::load(const QString& path, std::vector<FileSource>* files, QString* error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        *error = tr("The project cannot be opened: %1").arg(f.errorString());
        return false;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
    const QJsonObject root = doc.object();
    if (pe.error != QJsonParseError::NoError || root.value(u"app").toString() != u"Tapecut") {
        *error = tr("This is not a Tapecut project file.");
        return false;
    }
    if (root.value(u"version").toInt() > 3) {
        *error = tr("This project was saved by a newer version of Tapecut.");
        return false;
    }
    const int rate = root.value(u"sampleRate").toInt(48000);
    if (!isProjectRate(rate)) {
        *error = tr("The project has an unsupported sample rate.");
        return false;
    }
    m_rate = rate;
    m_format = SampleFormat(std::clamp(root.value(u"sampleFormat").toInt(1), 0, 3));
    files->clear();
    for (const QJsonValue& v : root.value(u"sources").toArray()) {
        const QJsonObject o = v.toObject();
        files->push_back({o.value(u"id").toInt(), o.value(u"path").toString(), o.value(u"relativePath").toString()});
    }
    m_state = EditState{};
    m_state.sequences.clear();
    for (const QJsonValue& v : root.value(u"sequences").toArray()) {
        const QJsonObject o = v.toObject();
        Sequence q;
        q.id = std::max(1, o.value(u"id").toInt(1));
        for (const Sequence& x : m_state.sequences)
            if (x.id >= q.id)
                q.id = x.id + 1;
        q.name = o.value(u"name").toString();
        const QJsonArray decks = o.value(u"decks").toArray();
        for (int k = 0; k < 2 && k < decks.size(); ++k)
            q.decks[size_t(k)] = deckFromJson(decks[k].toObject());
        q.dual = o.value(u"dual").toBool();
        q.active = q.dual ? std::clamp(o.value(u"active").toInt(), 0, 1) : 0;
        q.master = chainParamsFromJson(o.value(u"master").toObject());
        q.masterAutom = lanesFromJson(o.value(u"masterAutomation").toArray());
        q.markers = markersFromJson(o.value(u"markers").toArray());
        m_state.sequences.push_back(std::move(q));
    }
    if (m_state.sequences.empty()) {
        Sequence q;
        q.name = root.value(u"sequenceName").toString();
        q.decks[0] = deckFromJson(root);
        q.decks[1].params.outChannels = q.master.outChannels = q.decks[0].params.outChannels;
        q.markers = markersFromJson(root.value(u"markers").toArray());
        m_state.sequences.push_back(std::move(q));
    }
    for (size_t i = 0; i < m_state.sequences.size(); ++i)
        if (m_state.sequences[i].name.isEmpty())
            m_state.sequences[i].name = tr("Sequence %1").arg(i + 1);
    m_state.current = std::clamp(root.value(u"currentSequence").toInt(), 0, int(m_state.sequences.size()) - 1);
    m_state.repairs = nullptr;
    m_repairFrames.clear();
    m_repairsDropped = false;
    const auto repairs = repairsFromJson(root.value(u"repairs").toArray(), &m_repairFrames);
    if (!repairs->empty())
        m_state.repairs = repairs;
    m_memo = root.value(u"memo").toString();
    m_presets = root.value(u"presets").toObject();
    m_hadNotch = root.value(u"effects").toObject().value(u"dcOn").toBool();
    m_sources.clear();
    m_shifts.clear();
    m_tones.clear();
    for (const QJsonValue& v : root.value(u"timeShifts").toArray())
        if (const TimeShiftPtr t = timeShiftFromJson(v.toObject()))
            m_shifts[v.toObject().value(u"id").toInt()] = t;
    for (const QJsonValue& v : root.value(u"tones").toArray())
        if (const TonePtr t = toneFromJson(v.toObject()))
            m_tones[v.toObject().value(u"id").toInt()] = t;
    m_nextId = 1; // never an id that a clip uses, also when its file is missing
    for (const Sequence& q : m_state.sequences)
        for (const DeckState& deck : q.decks)
            for (const Clip& c : deck.clips)
                m_nextId = std::max(m_nextId, c.source + 1);
    m_path = QFileInfo(path).absoluteFilePath();
    return true;
}

void Project::setMemo(const QString& text)
{
    if (text == m_memo)
        return;
    m_memo = text;
    m_forcedModified = true;
    emit extrasChanged();
    emit modifiedChanged();
}

void Project::setPresets(const QString& kind, const QJsonObject& presets)
{
    if (presets.isEmpty())
        m_presets.remove(kind);
    else
        m_presets[kind] = presets;
    m_forcedModified = true;
    emit extrasChanged();
    emit modifiedChanged();
}

void Project::markLoaded()
{
    for (const auto& [id, s] : m_sources)
        m_nextId = std::max(m_nextId, id + 1);
    for (const int shown = m_state.current; int(m_state.sequences.size()) > 0;) { // projects from before there were blocks
        for (m_state.current = 0; m_state.current < int(m_state.sequences.size()); ++m_state.current)
            tidy(m_state);
        m_state.current = shown;
        break;
    }
    m_undo.clear();
    m_undo.setClean();
    m_forcedModified = false;
    rebuild();
    emit formatChanged();
    emit changed();
    emit extrasChanged();
    emit modifiedChanged();
}

} // namespace tc
