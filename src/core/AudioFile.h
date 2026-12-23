// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Reading and writing WAV, AIFF and MP3.
//   Readers give interleaved float samples (nominal range -1..+1) in the file's own rate.
//   Writers take interleaved float samples and store them in the chosen format.

#include "AudioFormat.h"

#include <QString>

#include <memory>
#include <vector>

namespace tc {

class AudioReader {
public:
    virtual ~AudioReader() = default;
    const AudioInfo& info() const { return m_info; }
    // Reads up to `frames` frames into `out` (frames * channels floats). Returns frames read, 0 at the end, -1 on error.
    virtual int64_t read(float* out, int64_t frames) = 0;

protected:
    AudioInfo m_info;
};

// Opens a WAV (also RF64 / BW64), AIFF / AIFF-C or MP3 file. The type is found from the contents.
std::unique_ptr<AudioReader> openAudio(const QString& path, QString* error);

// Is the file name one Tapecut can import (by extension)?
bool isAudioFileName(const QString& path);
QString audioFileFilter(); // for file dialogs

struct WriteFormat {
    FileType type = FileType::Wav;
    int sampleRate = 48000;
    int channels = 2;
    SampleFormat sampleFormat = SampleFormat::Int24; // WAV / AIFF
    bool dither = true;                              // TPDF dither when going to 16 or 24 bit
    bool keepSilence = false;                        // exact zeros stay zero (no dither on digital silence)
    bool fine = false;                               // high quality: noise-shaped dither at 16 bit, slowest MP3 encoding
    // MP3
    bool mp3Vbr = false;
    int mp3Kbps = 320;       // CBR
    int mp3VbrQuality = 2;   // 0 (best) .. 9
};

class AudioWriter {
public:
    virtual ~AudioWriter() = default;
    // `frames` frames of interleaved float samples.
    virtual bool write(const float* in, int64_t frames) = 0;
    // Completes the file (sizes, MP3 tag). Must be called; without it the file is incomplete.
    virtual bool finish() = 0;
    QString error() const { return m_error; }

protected:
    QString m_error;
};

std::unique_ptr<AudioWriter> createWriter(const QString& path, const WriteFormat& format, QString* error);

// MP3 can only be written at 44.1 or 48 kHz here: the rate an export must use.
int mp3RateFor(int projectRate);

// Float to integer with optional TPDF dither. Shared by the writers and the tests.
class SampleQuantizer {
public:
    SampleQuantizer(SampleFormat f, bool dither, uint32_t seed = 0x5EED1234u, bool keepSilence = false,
                    int shapedChannels = 0); // above 0: 16-bit dither shaped to where the ear hears it least (44.1 / 48 kHz)
    // Converts n samples to little-endian bytes (2, 3 or 4 per sample) in `out`.
    void toLittleEndian(const float* in, int64_t n, uint8_t* out);
    void toBigEndian(const float* in, int64_t n, uint8_t* out);
    int bytesPerSample() const;

private:
    int32_t quantize(float x);
    SampleFormat m_format;
    bool m_dither;
    bool m_keepSilence = false;
    uint32_t m_state;
    int m_shaped = 0, m_channel = 0;
    std::vector<double> m_err; // last errors of each channel
    double m_scale = 1.0;
    int32_t m_min = 0, m_max = 0;
};

} // namespace tc
