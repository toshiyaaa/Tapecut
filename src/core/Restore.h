// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// An old or poor recording turned into a high-resolution file. In this order: clicks are redrawn, mains hum
// is notched out, steady noise is lowered, the balance of low and high is evened out, and above the highest
// frequency the recording still has, overtones made from its own top octave are added.
// What was never recorded cannot come back: the added overtones are a likeness, not the original.

#include "AudioFile.h"
#include "Timeline.h"

#include <atomic>
#include <functional>
#include <vector>

#include <QJsonObject>

namespace tc {

struct RestoreOptions {
    int noise = 50;   // 0 (off) .. 100
    int clarity = 50; // balance towards clear
    int treble = 50;  // overtones above the end of the recording
    bool clicks = true, hum = true;
    bool operator==(const RestoreOptions&) const = default;
};
QJsonObject restoreOptionsToJson(const RestoreOptions& o);
RestoreOptions restoreOptionsFromJson(const QJsonObject& o);
RestoreOptions restorePreset(int strength); // 0 gentle, 1 normal, 2 strong

// What was found out about the recording
struct RestoreAnalysis {
    int64_t from = 0, to = 0;
    int rate = 48000;
    bool linked = true;     // L and R are treated alike, so the image stays
    double bandwidth = 0;   // Hz: up to here there is sound
    double noiseDb = -200;  // dBFS
    std::vector<double> hum;  // Hz
    int clicks = 0;
    RepairsPtr repairs;     // with the clicks redrawn
    int fft = 2048;
    int64_t segment = 0;    // frames
    std::vector<std::vector<float>> noise[2]; // [segment][bin]: power
    std::vector<double> tone; // [bin]: long-term power of the sound without the noise
    std::vector<double> lift; // [bin]: dB that would even out the balance
};

// `repairs`: those the plan has already. progress 0..1000. False: cancelled.
bool analyseForRestore(const RenderPlan& plan, const SourceMap& sources, const RepairsPtr& repairs, int rate, int64_t from, int64_t to,
                       bool linked, RestoreAnalysis* out, std::atomic<int>* progress = nullptr, std::atomic<bool>* cancel = nullptr);

// `frames` interleaved frames at outRate, from the timeline frame `at`.
std::vector<float> restorePiece(const RenderPlan& plan, const RestoreAnalysis& a, const RestoreOptions& o, int channels, int outRate,
                                int64_t at, int64_t frames, std::atomic<bool>* cancel = nullptr);

struct RestoreResult {
    bool ok = false;
    double loweredDb = 0; // turned down so that nothing clips
    QString error;
};
// The whole range as a file (`format.channels` and `format.sampleRate` count).
RestoreResult restoreToFile(const RenderPlan& plan, const RestoreAnalysis& a, const RestoreOptions& o, const QString& path,
                            const WriteFormat& format, std::atomic<int>* progress = nullptr, std::atomic<bool>* cancel = nullptr);

} // namespace tc
