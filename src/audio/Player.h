// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Playback through Windows audio (WASAPI shared mode). Windows converts the project rate to
// the device rate when they differ. The program is rendered and processed on the audio thread.

#include "../core/Timeline.h"
#include "../dsp/Analysis.h"
#include "../dsp/Chain.h"

#include <QObject>
#include <QString>

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace tc {

struct AudioDevice {
    QString id;   // empty: the Windows default
    QString name;
};

class Player : public QObject {
    Q_OBJECT
public:
    explicit Player(QObject* parent = nullptr);
    ~Player() override;

    static std::vector<AudioDevice> devices();
    void setDevice(const QString& id) { m_deviceId = id; }

    void setPlan(RenderPlanPtr plan) { m_plan.store(std::move(plan)); }
    void setParams(ChainParamsPtr params) { m_params.store(std::move(params)); }

    // Starts at `from`. With loopA < loopB the range repeats; otherwise playback ends at
    // `stopAt` (-1: the end of the program).
    bool play(int rate, int64_t from, int64_t loopA, int64_t loopB, int64_t stopAt, QString* error);
    void stop();
    bool isPlaying() const { return m_running.load(); }
    void setLoop(int64_t a, int64_t b); // while playing
    void setStopAt(int64_t t) { m_stopAt = t; }

    // Timeline frame that is heard now.
    int64_t position() const;

    LevelAnalyzer* analyzer() const { return m_analyzer.get(); }
    float gateReductionDb() const { return m_chain ? m_chain->gateReductionDb() : 0.f; }
    float compReductionDb() const { return m_chain ? m_chain->compReductionDb() : 0.f; }
    float deEssReductionDb() const { return m_chain ? m_chain->deEssReductionDb() : 0.f; }
    bool ditherSilenced() const { return m_chain && m_chain->ditherSilenced(); }
    float limReductionDb() const { return m_chain ? m_chain->limReductionDb() : 0.f; }

signals:
    // Playback ended by itself (end of the program) or failed (message not empty).
    void finished(const QString& message);

private:
    void run(int64_t from);
    int render(float* out, int frames); // interleaved stereo; returns frames
    int64_t timelineOfFeed(int64_t feedIndex) const;

    QString m_deviceId;
    std::atomic<RenderPlanPtr> m_plan;
    std::atomic<ChainParamsPtr> m_params;
    std::unique_ptr<Chain> m_chain;
    std::unique_ptr<LevelAnalyzer> m_analyzer;
    std::thread m_thread;
    std::atomic<bool> m_running{false}, m_stop{false};
    int m_rate = 48000;
    int m_generation = 0; // GUI thread
    int m_latency = 0;

    // Render state (audio thread)
    int64_t m_feedTime = 0;      // timeline frame fed next
    int64_t m_fedCount = 0;      // frames fed to the chain
    int64_t m_skip = 0;          // first chain outputs to drop (latency)
    ChainParamsPtr m_activeParams;
    std::atomic<int64_t> m_loopA{-1}, m_loopB{-1};
    std::atomic<int64_t> m_stopAt{-1};

    // Map from fed frames to timeline (changes at loop jumps)
    mutable std::mutex m_mapLock;
    struct Jump { int64_t feedIndex, time; };
    std::vector<Jump> m_jumps;

    // Clock: frames heard so far and when that was measured
    std::atomic<int64_t> m_playedFrames{0};
    std::atomic<int64_t> m_playedQpc{0};
    std::atomic<int64_t> m_endFeed{-1};   // feed index at which the program ends (no loop)
    int64_t m_qpcFreq = 1;
    std::atomic<int64_t> m_startTime{0};
};

} // namespace tc
