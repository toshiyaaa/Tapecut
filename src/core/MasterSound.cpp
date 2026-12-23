// SPDX-License-Identifier: GPL-3.0-only
#include "MasterSound.h"

#include "Exporter.h"

#include <algorithm>
#include <cmath>

namespace tc {

MasterSound::MasterSound(Project* project, QObject* parent) : QObject(parent), m_project(project)
{
    m_pool.setMaxThreadCount(std::clamp(QThread::idealThreadCount() / 2, 1, 6) + 1); // one for the samples on screen
    m_pool.setThreadPriority(QThread::LowPriority); // playback and the window go first
    m_timer.setSingleShot(true);
    m_timer.setInterval(200);
    connect(&m_timer, &QTimer::timeout, this, &MasterSound::start);
    m_fineTimer.setSingleShot(true);
    m_fineTimer.setInterval(40);
    connect(&m_fineTimer, &QTimer::timeout, this, &MasterSound::startFine);
    connect(project, &Project::changed, this, &MasterSound::follow);
}

MasterSound::~MasterSound()
{
    if (m_cancel)
        *m_cancel = true;
    m_pool.waitForDone();
}

void MasterSound::setWanted(bool on)
{
    if (on == m_wanted)
        return;
    m_wanted = on;
    follow();
}

ProgramPtr MasterSound::input() const
{
    const ProgramPtr p = m_project->program();
    if (!p || !p->master)
        return nullptr;
    auto all = std::make_shared<Program>(*p);
    all->master = std::make_shared<ChainParams>();
    return all;
}

void MasterSound::follow()
{
    const Sequence& s = m_project->sequence();
    if (!m_wanted || !s.dual) {
        if (m_cancel)
            *m_cancel = true;
        m_timer.stop();
        m_fineTimer.stop();
        m_seq = -1;
        m_state.clear();
        m_fine.clear();
        m_coarse.clear();
        m_samples.clear();
        m_makingSamples = false;
        return;
    }
    // Where the sound is, and what is done to it
    const std::array<ClipList, 2> clips{s.decks[0].clips, s.decks[1].clips};
    const bool moved = s.id != m_seq || m_rate != m_project->rate() || clips != m_clips || m_project->sources() != m_sources || m_project->repairs() != m_repairs ||
                       m_project->crossfadeShape() != m_shape;
    std::vector<QJsonObject> params;
    std::vector<AutoLane> lanes;
    for (const DeckState& d : s.decks) {
        params.push_back(chainParamsToJson(d.params));
        if (d.autom)
            lanes.insert(lanes.end(), d.autom->begin(), d.autom->end());
        lanes.push_back({-1, 0, true, {}});
    }
    const std::array<BlockData, 2> blocks{s.decks[0].blocks, s.decks[1].blocks};
    const std::array<bool, 4> switches{s.decks[0].mute, s.decks[1].mute, s.decks[0].solo, s.decks[1].solo};
    if (!moved && params == m_params && lanes == m_lanes && blocks == m_blocks && switches == m_switches)
        return; // the master itself, or something else
    m_seq = s.id;
    m_rate = m_project->rate();
    m_clips = clips;
    m_sources = m_project->sources();
    m_repairs = m_project->repairs();
    m_shape = m_project->crossfadeShape();
    m_params = std::move(params);
    m_lanes = std::move(lanes);
    m_blocks = blocks;
    m_switches = switches;
    if (m_cancel)
        *m_cancel = true;
    m_samples.clear();
    m_makingSamples = false;
    m_length = m_project->length();
    if (moved) {
        m_state.assign(size_t((m_length + kSegment - 1) / kSegment), Unknown);
        m_fine.assign(m_state.size() * size_t(kSegment / kFine), Range{});
        m_coarse.assign(m_state.size() * size_t(kSegment / kCoarse), Range{});
    } else {
        for (char& c : m_state)
            c = c == Unknown ? Unknown : Old; // shown until the new one is there
    }
    m_cancel = std::make_shared<std::atomic<bool>>(false);
    m_timer.start();
    if (m_wantSamples)
        m_fineTimer.start();
    emit updated();
}

void MasterSound::start()
{
    const ProgramPtr program = input();
    if (!program || !m_cancel)
        return;
    auto todo = std::make_shared<std::vector<int64_t>>();
    for (size_t i = 0; i < m_state.size(); ++i)
        if (m_state[i] != Now)
            todo->push_back(int64_t(i));
    const double middle = double(m_from + m_to) / 2 / kSegment - 0.5;
    std::stable_sort(todo->begin(), todo->end(), [middle](int64_t a, int64_t b) { return std::abs(double(a) - middle) < std::abs(double(b) - middle); });
    auto next = std::make_shared<std::atomic<size_t>>(0);
    const int threads = std::min(m_pool.maxThreadCount() - 1, int(todo->size()));
    for (int t = 0; t < threads; ++t)
        m_pool.start([this, program, todo, next, cancel = m_cancel, rate = m_rate, length = m_length]() {
            for (size_t k; !*cancel && (k = (*next)++) < todo->size();) {
                const int64_t seg = (*todo)[k], from = seg * kSegment, to = std::min(length, from + kSegment);
                int ch = 2;
                const std::vector<float> x = renderRange(program, rate, from, to, seg == 0 ? 0 : int64_t(rate) * 2, &ch);
                auto fine = std::make_shared<std::vector<Range>>(size_t(kSegment / kFine), Range{});
                auto coarse = std::make_shared<std::vector<Range>>(size_t(kSegment / kCoarse), Range{});
                for (int64_t b = 0; b * kFine < to - from; ++b) {
                    Range& r = (*fine)[size_t(b)];
                    Range& all = (*coarse)[size_t(b * kFine / kCoarse)];
                    for (int c = 0; c < 2; ++c) {
                        float lo = x[size_t(b * kFine * 2 + c)], hi = lo;
                        for (int64_t i = b * kFine; i < std::min((b + 1) * kFine, to - from); ++i) {
                            lo = std::min(lo, x[size_t(i * 2 + c)]);
                            hi = std::max(hi, x[size_t(i * 2 + c)]);
                        }
                        r.mn[c] = lo;
                        r.mx[c] = hi;
                        const bool first = b * kFine % kCoarse == 0;
                        all.mn[c] = first ? lo : std::min(all.mn[c], lo);
                        all.mx[c] = first ? hi : std::max(all.mx[c], hi);
                    }
                }
                QMetaObject::invokeMethod(this, [this, seg, fine, coarse, cancel]() {
                    if (*cancel || size_t(seg) >= m_state.size())
                        return; // of an older state
                    std::copy(fine->begin(), fine->end(), m_fine.begin() + seg * (kSegment / kFine));
                    std::copy(coarse->begin(), coarse->end(), m_coarse.begin() + seg * (kSegment / kCoarse));
                    m_state[size_t(seg)] = Now;
                    emit updated();
                }, Qt::QueuedConnection);
            }
        });
}

int MasterSound::progress() const
{
    const auto done = std::count(m_state.begin(), m_state.end(), char(Now));
    return !m_wanted || size_t(done) == m_state.size() ? -1 : int(done * 1000 / std::ptrdiff_t(m_state.size()));
}

void MasterSound::look(int64_t from, int64_t to, bool fine)
{
    m_from = std::clamp<int64_t>(from, 0, m_length);
    m_to = std::clamp<int64_t>(to, m_from, m_length);
    m_wantSamples = fine;
    if (fine && m_to > m_from && !m_makingSamples && !samples(m_from, m_to) && !m_fineTimer.isActive())
        m_fineTimer.start();
}

void MasterSound::startFine()
{
    const ProgramPtr program = input();
    if (!program || !m_cancel || !m_wantSamples || m_makingSamples || m_to <= m_from)
        return;
    const int64_t more = m_to - m_from, a = std::max<int64_t>(0, m_from - more / 2), b = std::min(m_length, m_to + more);
    m_makingSamples = true;
    m_pool.start([this, program, a, b, cancel = m_cancel, rate = m_rate]() {
        if (*cancel)
            return;
        int ch = 2;
        auto x = std::make_shared<std::vector<float>>(renderRange(program, rate, a, b, int64_t(rate) * 2, &ch));
        QMetaObject::invokeMethod(this, [this, x, a, cancel]() {
            if (*cancel)
                return;
            m_makingSamples = false;
            m_samples = std::move(*x);
            m_samplesFrom = a;
            emit updated(); // asks again when the view has moved on
        }, Qt::QueuedConnection);
    }, 1);
}

const float* MasterSound::samples(int64_t from, int64_t to) const
{
    return !m_samples.empty() && from >= m_samplesFrom && to <= m_samplesFrom + int64_t(m_samples.size() / 2) ? m_samples.data() + (from - m_samplesFrom) * 2 : nullptr;
}

bool MasterSound::range(int64_t from, int64_t to, float (&mn)[2], float (&mx)[2]) const
{
    from = std::max<int64_t>(0, from);
    to = std::min(to, m_length);
    if (from >= to || m_state.empty())
        return false;
    for (int64_t s = from / kSegment; s <= (to - 1) / kSegment; ++s)
        if (m_state[size_t(s)] == Unknown)
            return false;
    bool first = true;
    const auto add = [&](float lo, float hi, int c) {
        mn[c] = first ? lo : std::min(mn[c], lo);
        mx[c] = first ? hi : std::max(mx[c], hi);
    };
    if (const float* x = to - from < kFine * 2 ? samples(from, to) : nullptr) {
        for (int64_t i = 0; i < to - from; ++i, first = false)
            for (int c = 0; c < 2; ++c)
                add(x[i * 2 + c], x[i * 2 + c], c);
        return true;
    }
    const bool wide = to - from >= kCoarse * 2;
    const std::vector<Range>& all = wide ? m_coarse : m_fine;
    const int size = wide ? kCoarse : kFine;
    for (int64_t b = from / size; b <= (to - 1) / size; ++b, first = false)
        for (int c = 0; c < 2; ++c)
            add(all[size_t(b)].mn[c], all[size_t(b)].mx[c], c);
    return true;
}

bool MasterSound::ready() const
{
    return !m_state.empty() && std::all_of(m_state.begin(), m_state.end(), [](char c) { return c == Now; });
}

} // namespace tc
