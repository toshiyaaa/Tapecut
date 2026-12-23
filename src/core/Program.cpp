// SPDX-License-Identifier: GPL-3.0-only
#include "Program.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>

namespace tc {

ProgramPtr Program::with(const std::function<void(ChainParams&, bool)>& fn) const
{
    auto p = std::make_shared<Program>(*this);
    const auto edit = [&fn](ChainParamsPtr& params, bool last) {
        auto c = std::make_shared<ChainParams>(*params);
        fn(*c, last);
        params = c;
    };
    for (Deck& deck : p->decks) {
        edit(deck.params, !p->master);
        for (BlockFx& b : deck.blocks)
            edit(b.params, false);
    }
    if (p->master)
        edit(p->master, true);
    return p;
}

namespace {

constexpr int kMost = 8192;

struct Buffer {
    std::vector<float> L = std::vector<float>(kMost), R = std::vector<float>(kMost);
};

// A chain in the middle: two channels in any case
void runStage(Chain& chain, float* L, float* R, int n, int64_t pos, int late)
{
    if (chain.process(L, R, n, pos, late) == 1)
        std::copy(L, L + n, R);
}

class Delay {
public:
    explicit Delay(int frames) : m_l(size_t(frames)), m_r(size_t(frames)) {}
    void process(float* L, float* R, int n)
    {
        for (int i = 0; i < n; ++i) {
            std::swap(L[i], m_l[m_at]);
            std::swap(R[i], m_r[m_at]);
            m_at = m_at + 1 == m_l.size() ? 0 : m_at + 1;
        }
    }

private:
    std::vector<float> m_l, m_r;
    size_t m_at = 0;
};

void peakOf(const float* L, const float* R, int n, float (&pk)[2])
{
    for (int i = 0; i < n; ++i) {
        pk[0] = std::max(pk[0], std::abs(L[i]));
        pk[1] = std::max(pk[1], std::abs(R[i]));
    }
}

struct Running {
    std::unique_ptr<Chain> chain;
    ChainParamsPtr params;
    int64_t left = 0; // frames until it has said all
};

} // namespace

struct ProgramRenderer::Impl {
    int rate;
    ProgramPtr program;
    std::vector<std::unique_ptr<Chain>> deckChains;
    std::vector<ChainParamsPtr> deckParams;
    std::unique_ptr<Chain> master;
    ChainParamsPtr masterParams;
    std::vector<Delay> delays; // for what has no block effects
    std::map<int, Running> running;
    std::vector<std::unique_ptr<Chain>> spare;
    Buffer deck, block, raw;
    bool metering = false;
    SpectrumTap* tap = nullptr;
    int tapped = 0;
    int64_t at = 0; // frames processed
    struct Peak { int64_t due; float v[2]; };
    std::deque<Peak> waiting[3][2]; // by deck (2: the master), before / after
    float peaks[3][2][2] = {};
    void note(size_t k, int which, int delay, const float* L, const float* R, int n)
    {
        Peak p{at + delay, {0, 0}};
        peakOf(L, R, n, p.v);
        waiting[k][which].push_back(p);
    }
    void collect(int n)
    {
        for (int k = 0; k < 3; ++k)
            for (int w = 0; w < 2; ++w) {
                float* out = peaks[k][w];
                out[0] = out[1] = 0;
                auto& q = waiting[k][w];
                while (!q.empty() && q.front().due < at + n) {
                    out[0] = std::max(out[0], q.front().v[0]);
                    out[1] = std::max(out[1], q.front().v[1]);
                    q.pop_front();
                }
            }
        at += n;
    }

    std::unique_ptr<Chain> fresh()
    {
        if (spare.empty())
            return std::make_unique<Chain>(rate);
        auto c = std::move(spare.back());
        spare.pop_back();
        return c;
    }
};

ProgramRenderer::ProgramRenderer(int rate, ProgramPtr program) : d(std::make_unique<Impl>())
{
    d->rate = rate;
    d->program = program;
    const auto make = [rate](const ChainParamsPtr& p) {
        auto c = std::make_unique<Chain>(rate);
        c->setParams(p);
        c->reset();
        return c;
    };
    for (const Program::Deck& deck : program->decks) {
        d->deckChains.push_back(make(deck.params));
        d->deckParams.push_back(deck.params);
        d->delays.emplace_back(Chain::latencyFor(rate));
    }
    if (program->master)
        d->master = make(program->master);
    d->masterParams = program->master;
    if (program->blockStage)
        for (int i = 0; i < 3; ++i)
            d->spare.push_back(std::make_unique<Chain>(rate));
}

ProgramRenderer::~ProgramRenderer() = default;

int ProgramRenderer::stages() const { return d->program->stages(); }
int ProgramRenderer::decks() const { return int(d->program->decks.size()); }
int ProgramRenderer::latency() const { return stages() * Chain::latencyFor(d->rate); }

void ProgramRenderer::setTap(int watch, SpectrumTap* tap)
{
    d->tapped = watch;
    d->tap = tap;
}

void ProgramRenderer::setMetering(bool on) { d->metering = on; }
const float (&ProgramRenderer::peaks() const)[3][2][2] { return d->peaks; }

void ProgramRenderer::dryPeaks(const Program::Deck& deck, int64_t pos, int n, float (&out)[2][2])
{
    out[0][0] = out[0][1] = out[1][0] = out[1][1] = 0;
    if (!deck.on)
        return;
    constexpr int kPart = 512;
    float L[kPart], R[kPart], BL[kPart], BR[kPart];
    const float gain = float(std::pow(10.0, deck.params->masterGainDb / 20.0));
    for (int done = 0; done < n; done += kPart) {
        const int m = std::min(kPart, n - done);
        const int64_t t = pos + done;
        deck.plan->render(t, m, L, R);
        float AL[kPart], AR[kPart];
        std::copy(L, L + m, AL), std::copy(R, R + m, AR);
        for (const Program::BlockFx& b : deck.blocks) {
            if (t + m <= b.from || t >= b.to)
                continue;
            b.plan->render(t, m, BL, BR);
            const float g = float(std::pow(10.0, b.params->masterGainDb / 20.0));
            for (int i = 0; i < m; ++i) {
                L[i] += BL[i], R[i] += BR[i];
                AL[i] += BL[i] * g, AR[i] += BR[i] * g;
            }
        }
        peakOf(L, R, m, out[0]);
        peakOf(AL, AR, m, out[1]);
    }
    out[1][0] *= gain;
    out[1][1] *= gain;
}

void ProgramRenderer::setProgram(const ProgramPtr& p)
{
    if (p == d->program || !p || p->stages() != d->program->stages() || p->decks.size() != d->program->decks.size())
        return;
    d->program = p;
    for (size_t i = 0; i < p->decks.size(); ++i)
        if (d->deckParams[i] != p->decks[i].params) {
            d->deckParams[i] = p->decks[i].params;
            d->deckChains[i]->setParams(p->decks[i].params);
        }
    if (d->master && d->masterParams != p->master) {
        d->masterParams = p->master;
        d->master->setParams(p->master);
    }
}

int ProgramRenderer::process(int64_t pos, float* outL, float* outR, int n)
{
    const Program& prog = *d->program;
    const int late = Chain::latencyFor(d->rate), blockLate = prog.blockStage ? late : 0;
    std::fill(outL, outL + n, 0.0f);
    std::fill(outR, outR + n, 0.0f);
    int channels = 2;
    const bool meter = d->metering && prog.master && prog.decks.size() <= 2;
    for (size_t k = 0; k < prog.decks.size(); ++k) {
        const Program::Deck& deck = prog.decks[k];
        float *L = d->deck.L.data(), *R = d->deck.R.data();
        if (deck.on)
            deck.plan->render(pos, n, L, R);
        else
            std::fill(L, L + n, 0.0f), std::fill(R, R + n, 0.0f);
        float *RL = d->raw.L.data(), *RR = d->raw.R.data(); // before the effects
        if (meter)
            std::copy(L, L + n, RL), std::copy(R, R + n, RR);
        if (prog.blockStage) {
            d->delays[k].process(L, R, n);
            for (const Program::BlockFx& b : deck.blocks) {
                const int key = watchBlock(int(k), b.id);
                // From a fixed grid on, so that every part of a parallel export runs the same way
                const int64_t grid = Chain::frameGrid(), begin = b.from / grid * grid;
                const bool inside = deck.on && pos + n > begin && pos < b.to;
                auto it = d->running.find(key);
                if (it == d->running.end()) {
                    if (!inside)
                        continue;
                    it = d->running.emplace(key, Running{d->fresh(), nullptr, 0}).first;
                }
                Running& run = it->second;
                const bool starts = run.left <= 0;
                if (starts && !inside)
                    continue;
                if (run.params != b.params) {
                    run.params = b.params;
                    run.chain->setParams(b.params);
                }
                int first = 0;
                if (starts) {
                    run.chain->reset();
                    first = int(std::clamp<int64_t>(begin - pos, 0, n));
                }
                float *BL = d->block.L.data(), *BR = d->block.R.data();
                const int m = n - first;
                if (inside)
                    b.plan->render(pos + first, m, BL, BR);
                else
                    std::fill(BL, BL + m, 0.0f), std::fill(BR, BR + m, 0.0f);
                if (meter)
                    for (int i = 0; i < m; ++i) {
                        RL[first + i] += BL[i];
                        RR[first + i] += BR[i];
                    }
                run.chain->setTap(d->tapped == key ? d->tap : nullptr);
                runStage(*run.chain, BL, BR, m, pos + first, 0);
                for (int i = 0; i < m; ++i) {
                    L[first + i] += BL[i];
                    R[first + i] += BR[i];
                }
                run.left = inside ? late + 4096 : run.left - n;
            }
            // Blocks that are done, or gone from the program: their chains serve others
            for (auto it = d->running.begin(); it != d->running.end();) {
                const bool known = std::any_of(prog.decks.begin(), prog.decks.end(), [&](const Program::Deck& x) {
                    const int which = int(&x - prog.decks.data());
                    return std::any_of(x.blocks.begin(), x.blocks.end(), [&](const Program::BlockFx& b) { return watchBlock(which, b.id) == it->first; });
                });
                if (it->second.left > 0 && known) {
                    ++it;
                } else {
                    d->spare.push_back(std::move(it->second.chain));
                    it = d->running.erase(it);
                }
            }
        }
        d->deckChains[k]->setTap(d->tapped == -1 - int(k) || (d->tapped == 0 && !prog.master) ? d->tap : nullptr);
        if (!prog.master) { // the only deck: the end of the chain
            channels = d->deckChains[k]->process(L, R, n, pos, blockLate);
            std::copy(L, L + n, outL);
            std::copy(R, R + n, outR);
            return channels;
        }
        if (meter)
            d->note(k, 0, prog.stages() * late, RL, RR, n);
        runStage(*d->deckChains[k], L, R, n, pos, blockLate);
        if (meter)
            d->note(k, 1, late, L, R, n);
        for (int i = 0; i < n; ++i) {
            outL[i] += L[i];
            outR[i] += R[i];
        }
    }
    if (!d->master)
        return channels;
    if (meter)
        d->note(2, 0, late, outL, outR, n);
    d->master->setTap(d->tapped == 0 ? d->tap : nullptr);
    channels = d->master->process(outL, outR, n, pos, blockLate + late);
    if (meter) {
        d->note(2, 1, 0, outL, channels == 1 ? outL : outR, n);
        d->collect(n);
    }
    return channels;
}

const Chain* ProgramRenderer::chain(int watch) const
{
    if (watch < 0) {
        const size_t i = size_t(-watch - 1);
        return i < d->deckChains.size() ? d->deckChains[i].get() : nullptr;
    }
    if (watch == 0)
        return d->master ? d->master.get() : d->deckChains.front().get();
    const auto it = d->running.find(watch);
    return it == d->running.end() ? nullptr : it->second.chain.get();
}

} // namespace tc
