// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// What reaches the master: both decks after their effects, mixed. Worked out in the background, to be drawn
// as the waveform of the master track.

#include "Project.h"

#include <QThreadPool>
#include <QTimer>

#include <atomic>
#include <memory>
#include <vector>

namespace tc {

class MasterSound : public QObject {
    Q_OBJECT
public:
    explicit MasterSound(Project* project, QObject* parent = nullptr);
    ~MasterSound() override;
    void setWanted(bool on); // off: nothing is worked out
    // The part on screen comes first. `fine`: the samples themselves are wanted
    void look(int64_t from, int64_t to, bool fine);
    // Lowest and highest value of [from, to), L and R. false: not known yet
    bool range(int64_t from, int64_t to, float (&mn)[2], float (&mx)[2]) const;
    const float* samples(int64_t from, int64_t to) const; // interleaved, only what look() asked for; or null
    bool ready() const; // all of it is up to date
    int progress() const; // per mille; -1: nothing to do

signals:
    void updated();

private:
    static constexpr int kFine = 128, kCoarse = 4096;
    static constexpr int64_t kSegment = 4096 * 120; // about 10 s
    enum : char { Unknown, Old, Now };
    struct Range { float mn[2], mx[2]; };
    void follow();
    void start();
    void startFine();
    ProgramPtr input() const; // the program with a master that does nothing
    Project* m_project;
    bool m_wanted = false;
    // What the present result was made from
    int m_seq = -1, m_rate = 0;
    std::array<ClipList, 2> m_clips;
    SourceMap m_sources;
    RepairsPtr m_repairs;
    std::vector<QJsonObject> m_params;
    std::vector<AutoLane> m_lanes;
    std::array<BlockData, 2> m_blocks;
    std::array<bool, 4> m_switches{};
    FadeShape m_shape{};

    int64_t m_length = 0, m_from = 0, m_to = 0;
    std::vector<Range> m_fine, m_coarse;
    std::vector<char> m_state; // of each segment
    std::vector<float> m_samples;
    int64_t m_samplesFrom = 0;
    bool m_wantSamples = false, m_makingSamples = false;
    std::shared_ptr<std::atomic<bool>> m_cancel;
    QThreadPool m_pool;
    QTimer m_timer, m_fineTimer;
};

} // namespace tc
