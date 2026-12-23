// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Playback through Windows audio (WASAPI shared mode). Windows converts the project rate to
// the device rate when they differ. The program is rendered and processed on the audio thread.

#include "../core/Program.h"
#include "../core/Timeline.h"
#include "../dsp/Analysis.h"
#include "../dsp/Chain.h"
#include "../dsp/Spectrum.h"

#include <QObject>
#include <QString>

#include <atomic>
#include <condition_variable>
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
    friend struct PlayerProbe; // the self-test renders without a device
public:
    explicit Player(QObject* parent = nullptr);
    ~Player() override;

    static std::vector<AudioDevice> devices();
    void setDevice(const QString& id) { m_deviceId = id; }

    void setPlan(RenderPlanPtr plan) { m_plan.store(std::move(plan)); }
    void setParams(ChainParamsPtr params) { m_params.store(std::move(params)); }

    // More than one chain of effects (null: just the plan and its settings). Fast playback and scrubbing
    // use the plan (everything together, levels only) with the settings, which are then those of the last chain.
    void setProgram(ProgramPtr program) { m_program.store(std::move(program)); }
    bool needsRestart() const; // the program has other stages than what is playing
    void watch(int which) { m_watch = which; } // whose gain reduction is told (ProgramRenderer::chain)

    // Starts at `from`. With loopA < loopB the range repeats; otherwise playback ends at
    // `stopAt` (-1: the end of the program). `speed` other than 1 (-20 to 20, not 0; negative:
    // backward) plays on to the end or the start of the program, without loop or stop point.
    bool play(int rate, int64_t from, int64_t loopA, int64_t loopB, int64_t stopAt, QString* error, int speed = 1);
    // Scrubbing: heard is only what is between the last place and the one given now, as fast as it is given.
    bool scrub(int rate, int64_t from, QString* error);
    void scrubTo(int64_t t) { m_scrubTarget = t; }
    // While scrubbing: a short piece from here on, at normal speed (the arrow keys); again: on to the new place.
    void hear(int64_t t) { m_hearAt = t; ++m_hearCount; }
    bool isScrubbing() const { return m_scrub && m_running.load(); }
    void stop();
    bool isPlaying() const { return m_running.load(); }
    void setLoop(int64_t a, int64_t b); // while playing
    void setStopAt(int64_t t) { m_stopAt = t; }
    // While playing: on from `t`, with the loop and the stop point given now. The sound goes on without a stop:
    // the new place is read first, then the audio thread goes there, fading over. Of many in a row the last counts.
    void seek(int64_t t, int64_t loopA, int64_t loopB, int64_t stopAt);
    void setHold(bool on) { m_hold = on; } // the hand is still on the ruler: the end does not stop it
    bool isReading() const { return m_running && m_seekCount != m_readyCount; } // the place asked for is being read

    // Timeline frame that is heard now; after seek() already the new place.
    int64_t position() const;

    // Two decks: peaks since the last call, [deck][0 before, 1 after its effects][L, R]
    void takeDeckPeaks(float (&out)[3][2][2]);
    LevelAnalyzer* analyzer() const { return m_analyzer.get(); }
    const SpectrumTap& spectrumTap() const { return m_tap; } // the sound after the EQ of the chain that is watched
    float gateReductionDb() const { return m_gr[0]; }
    float compReductionDb() const { return m_gr[1]; }
    float deEssReductionDb() const { return m_gr[2]; }
    bool ditherSilenced() const { return m_gr[4] != 0.f; }
    float limReductionDb() const { return m_gr[3]; }

signals:
    // Playback ended by itself (end of the program) or failed (message not empty).
    void finished(const QString& message);

private:
    void run(int64_t from);
    int render(float* out, int frames); // interleaved stereo; returns frames
    void renderScrub(float* out, int frames);
    int64_t timelineOfFeed(int64_t feedIndex) const;

    QString m_deviceId;
    std::atomic<RenderPlanPtr> m_plan;
    std::atomic<ChainParamsPtr> m_params;
    std::unique_ptr<Chain> m_chain;
    std::atomic<ProgramPtr> m_program;
    std::unique_ptr<ProgramRenderer> m_renderer; // null: m_chain does it
    std::atomic<int> m_watch{0};
    SpectrumTap m_tap;
    std::atomic<float> m_gr[5]{};
    std::unique_ptr<LevelAnalyzer> m_analyzer;
    std::thread m_thread, m_reader;
    std::atomic<bool> m_running{false}, m_stop{false};
    int m_rate = 48000;
    int m_generation = 0; // GUI thread
    int m_latency = 0;
    int m_speed = 1; // set before the audio thread starts

    bool m_scrubNext = false;
    bool m_scrub = false; // set before the audio thread starts
    std::atomic<int64_t> m_scrubTarget{0};
    double m_scrubAt = 0, m_scrubSpeed = 0;
    int m_scrubGrain = 0;
    float m_scrubGain = 0;

    std::atomic<int64_t> m_hearAt{0};
    std::atomic<int> m_hearCount{0};
    struct Piece { int64_t at = 0; int left = 0; };
    Piece m_piece, m_pieceBefore;
    int m_heard = 0, m_pieceFade = 1 << 30;

    std::atomic<float> m_deckPeaks[3][2][2]{};
    void noteDeckPeaks(const float (&peaks)[3][2][2]);
    void measureDecks(int64_t pos, int n); // without the renderer

    // Render state (audio thread)
    int64_t m_feedTime = 0;      // timeline frame fed next (backward: the end of what is fed next)
    int64_t m_fedCount = 0;      // frames fed to the chain
    int64_t m_skip = 0;          // first chain outputs to drop (latency)
    ChainParamsPtr m_activeParams;
    std::atomic<int64_t> m_loopA{-1}, m_loopB{-1};
    std::atomic<int64_t> m_stopAt{-1};

    // Map from fed frames to timeline (changes at loop jumps)
    mutable std::mutex m_mapLock;
    struct Jump { int64_t feedIndex, time; };
    std::vector<Jump> m_jumps;

    // Seeking. The request goes GUI -> reader thread (the sound is brought into memory) -> audio thread.
    struct Seek { int64_t at = 0, loopA = -1, loopB = -1, stopAt = -1; };
    Seek m_wanted, m_ready;                                // under m_mapLock
    std::atomic<int> m_seekCount{0}, m_readyCount{0};      // the number of the request
    int m_seekDone = 0;                                    // audio thread, under m_mapLock
    int64_t m_seekFeed = -1;                               // feed index of the last seek, under m_mapLock
    std::vector<int64_t> m_splices;                        // audio thread: outputs where the sound changes place
    std::atomic<int64_t> m_feedNow{0};                     // m_feedTime, for the reader
    std::atomic<bool> m_hold{false};
    std::condition_variable m_wake;
    int64_t m_readTo = 0;                                  // reader thread
    void readAhead();
    void takeSeek();
    bool arriving(int64_t feedIndex) const;                // the last seek is not heard yet
    void fadeSplices(int64_t first, float* L, float* R, int n);

    // Clock: frames heard so far and when that was measured
    std::atomic<int64_t> m_playedFrames{0};
    std::atomic<int64_t> m_playedQpc{0};
    std::atomic<int64_t> m_endFeed{-1};   // feed index at which the program ends (no loop)
    int64_t m_qpcFreq = 1;
    std::atomic<int64_t> m_startTime{0};
};

} // namespace tc
