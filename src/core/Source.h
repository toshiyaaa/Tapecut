// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// An imported file, decoded once to 32-bit float at the project rate and kept in a cache
// file that is memory-mapped. The original file is never changed (non-destructive editing).

#include "AudioFormat.h"

#include <QFile>
#include <QString>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace tc {

// Min / max of blocks of samples, for drawing waveforms quickly.
struct PeakLevel {
    int blockFrames = 0;
    // Per block and channel: min, max (scaled to int16).
    std::vector<int16_t> data; // [block][channel][min,max]
    int64_t blocks() const { return data.empty() ? 0 : int64_t(data.size()) / 4; }
};

struct TimeShift;
struct Tone;

class Source {
public:
    ~Source();

    int id = 0;
    QString path;      // original file
    AudioInfo original; // what the file holds
    int channels = 0;  // 1 or 2 (stored)
    int64_t frames = 0;
    int rate = 0;       // project rate
    bool droppedChannels = false; // the file had more than two channels

    // Made by a time shift: what it was made from (null: an imported file; `path` is then that file)
    std::shared_ptr<const TimeShift> shift;
    std::shared_ptr<const Tone> tone; // a test signal made by Tapecut (`path` is only a name)

    const float* samples() const { return m_data; } // interleaved, `channels` per frame
    float sample(int64_t frame, int channel) const
    {
        return m_data[frame * channels + (channel < channels ? channel : 0)];
    }

    // Peaks: level 0 = 256 frames per block, level 1 = 4096.
    PeakLevel peaks[2];

    // Opens a finished cache file. Used by the loader.
    bool mapCache(const QString& cachePath, QString* error);
    // Samples in memory instead (previews; without peaks). Returns where to write them.
    float* allocate(int64_t frameCount, int channelCount, int sampleRate);

private:
    QFile m_cache;
    std::vector<float> m_own;
    const float* m_data = nullptr;
};

using SourcePtr = std::shared_ptr<const Source>;

struct LoadProgress {
    std::function<void(double)> progress; // 0..1
    std::atomic<bool>* cancel = nullptr;
};

// Decodes `path` for a project at `projectRate` (resampling when needed), using the cache
// folder. Fast when the same file was loaded before (the cache is reused).
std::shared_ptr<Source> loadSource(const QString& path, int projectRate, const QString& cacheDir,
                                   const LoadProgress& lp, QString* error);

// Cache files of a source: `base` is their path without the ending.
QString sourceKey(const QString& path, int rate); // changes with the file
bool reuseCache(Source& s, const QString& base); // false: not there
bool finishCache(Source& s, const QString& base, QString* error); // the samples are written: makes the peaks

// Size of the cache folder in bytes, and removal of all of it.
qint64 cacheSize(const QString& cacheDir);
void clearCache(const QString& cacheDir);

} // namespace tc
