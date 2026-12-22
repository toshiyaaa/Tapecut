// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Audio file and sample formats shared by the readers, writers and project.

#include <QString>

#include <cstdint>

namespace tc {

enum class FileType { Wav, Aiff, Mp3 };

// Stored sample format of a PCM file (WAV / AIFF). Inside Tapecut everything is float.
enum class SampleFormat { Int16, Int24, Int32, Float32 };

inline int bitsOf(SampleFormat f)
{
    switch (f) {
    case SampleFormat::Int16: return 16;
    case SampleFormat::Int24: return 24;
    case SampleFormat::Int32:
    case SampleFormat::Float32: return 32;
    }
    return 32;
}

inline bool isFloat(SampleFormat f) { return f == SampleFormat::Float32; }

// The rates a project can use.
inline constexpr int kProjectRates[] = {44100, 48000, 96000, 192000};
inline bool isProjectRate(int hz)
{
    for (int r : kProjectRates)
        if (r == hz)
            return true;
    return false;
}

// What a file really holds (as found when it is opened).
struct AudioInfo {
    FileType type = FileType::Wav;
    int sampleRate = 0;
    int channels = 0;
    int bits = 0;               // 0 for MP3 (no fixed bit depth)
    bool floatSamples = false;
    int64_t frames = 0;         // per channel
    int mp3Kbps = 0;            // average bit rate of an MP3, 0 otherwise
    bool mp3Vbr = false;

    double seconds() const { return sampleRate > 0 ? double(frames) / sampleRate : 0.0; }
    // The format the samples would have in a project, for the check on import.
    bool hasSampleFormat() const { return type != FileType::Mp3 && bits > 0; }
    SampleFormat sampleFormat() const
    {
        if (floatSamples)
            return SampleFormat::Float32;
        if (bits <= 16)
            return SampleFormat::Int16;
        if (bits <= 24)
            return SampleFormat::Int24;
        return SampleFormat::Int32;
    }
};

QString fileTypeName(FileType t);
QString sampleFormatName(SampleFormat f); // "16-bit", "24-bit", "32-bit", "32-bit float"
QString rateName(int hz);                 // "44.1 kHz"
QString formatSummary(int hz, SampleFormat f, int channels); // "48 kHz · 24-bit · 2CH"
QString timeText(int64_t frames, int rate, bool withMillis = true); // "1:02:03.456"

} // namespace tc
