// SPDX-License-Identifier: GPL-3.0-only
#include "AudioFile.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>

#include <lame.h>

#define MINIMP3_IMPLEMENTATION
#if defined(_M_ARM64) && defined(_MSC_VER)
#define MINIMP3_NO_SIMD // its NEON code does not build with MSVC
#endif
#pragma warning(push, 0)
#define MINIMP3_FLOAT_OUTPUT
#include <minimp3_ex.h>
#pragma warning(pop)

#include <algorithm>
#include <cmath>
#include <cstring>

namespace tc {

static QString tr(const char* s) { return QCoreApplication::translate("tc::AudioFile", s); }

// ---------------------------------------------------------------- names

QString fileTypeName(FileType t)
{
    switch (t) {
    case FileType::Wav: return QStringLiteral("WAV");
    case FileType::Aiff: return QStringLiteral("AIFF");
    case FileType::Mp3: return QStringLiteral("MP3");
    }
    return {};
}

QString sampleFormatName(SampleFormat f)
{
    switch (f) {
    case SampleFormat::Int16: return QCoreApplication::translate("tc", "16-bit");
    case SampleFormat::Int24: return QCoreApplication::translate("tc", "24-bit");
    case SampleFormat::Int32: return QCoreApplication::translate("tc", "32-bit integer");
    case SampleFormat::Float32: return QCoreApplication::translate("tc", "32-bit float");
    }
    return {};
}

QString rateName(int hz)
{
    if (hz % 1000 == 0)
        return QStringLiteral("%1 kHz").arg(hz / 1000);
    return QStringLiteral("%1 kHz").arg(hz / 1000.0, 0, 'f', hz % 100 == 0 ? 1 : 3);
}

QString formatSummary(int hz, SampleFormat f, int channels)
{
    return QStringLiteral("%1 · %2 · %3CH").arg(rateName(hz), sampleFormatName(f)).arg(channels);
}

QString timeText(int64_t frames, int rate, bool withMillis)
{
    if (rate <= 0)
        return QStringLiteral("0:00");
    const bool negative = frames < 0;
    const int64_t f = negative ? -frames : frames;
    const int64_t ms = withMillis ? (f * 1000 + rate / 2) / rate : (f / rate) * 1000;
    const int64_t s = ms / 1000;
    QString t = s >= 3600 ? QStringLiteral("%1:%2:%3").arg(s / 3600).arg((s / 60) % 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'))
                          : QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
    if (withMillis)
        t += QStringLiteral(".%1").arg(ms % 1000, 3, 10, QLatin1Char('0'));
    return negative ? QLatin1Char('-') + t : t;
}

bool isAudioFileName(const QString& path)
{
    const QString s = QFileInfo(path).suffix().toLower();
    return s == u"wav" || s == u"wave" || s == u"aif" || s == u"aiff" || s == u"aifc" || s == u"mp3";
}

QString audioFileFilter()
{
    return tr("Audio files (*.wav *.wave *.aif *.aiff *.aifc *.mp3)") + QStringLiteral(";;WAV (*.wav *.wave);;AIFF (*.aif *.aiff *.aifc);;MP3 (*.mp3)");
}

int mp3RateFor(int projectRate)
{
    return projectRate % 44100 == 0 ? 44100 : 48000;
}

// ---------------------------------------------------------------- byte helpers

static uint16_t le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
static uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
static uint64_t le64(const uint8_t* p) { return uint64_t(le32(p)) | uint64_t(le32(p + 4)) << 32; }
static uint16_t be16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }
static uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | uint32_t(p[3]); }
static void putLe16(uint8_t* p, uint32_t v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); }
static void putLe32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = uint8_t(v >> (8 * i)); }
static void putLe64(uint8_t* p, uint64_t v) { for (int i = 0; i < 8; ++i) p[i] = uint8_t(v >> (8 * i)); }
static void putBe16(uint8_t* p, uint32_t v) { p[0] = uint8_t(v >> 8); p[1] = uint8_t(v); }
static void putBe32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = uint8_t(v >> (24 - 8 * i)); }

static double readExtended(const uint8_t* p) // 80-bit IEEE 754 extended, big endian (AIFF sample rate)
{
    const int exponent = ((p[0] & 0x7F) << 8) | p[1];
    uint64_t mantissa = 0;
    for (int i = 0; i < 8; ++i)
        mantissa = mantissa << 8 | p[2 + i];
    if (exponent == 0 && mantissa == 0)
        return 0.0;
    const double v = std::ldexp(double(mantissa), exponent - 16383 - 63);
    return (p[0] & 0x80) ? -v : v;
}

static void writeExtended(uint8_t* p, double v) // positive integers only (sample rates)
{
    std::memset(p, 0, 10);
    if (v <= 0)
        return;
    int exp = 0;
    const double m = std::frexp(v, &exp); // v = m * 2^exp, 0.5 <= m < 1
    const uint64_t mantissa = uint64_t(std::ldexp(m, 64));
    const int e = exp - 1 + 16383;
    p[0] = uint8_t(e >> 8);
    p[1] = uint8_t(e);
    for (int i = 0; i < 8; ++i)
        p[2 + i] = uint8_t(mantissa >> (56 - 8 * i));
}

// ---------------------------------------------------------------- PCM reader (WAV / AIFF share it)

namespace {

enum class Coding { UInt8, Int8, Int16, Int24, Int32, Float32, Float64 };

class PcmReader : public AudioReader {
public:
    bool init(const QString& path, QString* error);
    int64_t read(float* out, int64_t frames) override;

private:
    bool parseWav(QString* error);
    bool parseAiff(QString* error);
    QFile m_file;
    Coding m_coding = Coding::Int16;
    bool m_bigEndian = false;
    int m_bytesPerSample = 2;
    int64_t m_dataStart = 0;
    int64_t m_framesLeft = 0;
    std::vector<uint8_t> m_buffer;
};

bool PcmReader::init(const QString& path, QString* error)
{
    m_file.setFileName(path);
    if (!m_file.open(QIODevice::ReadOnly)) {
        *error = tr("The file cannot be opened: %1").arg(m_file.errorString());
        return false;
    }
    char id[4];
    if (m_file.peek(id, 4) != 4) {
        *error = tr("The file is empty or too short.");
        return false;
    }
    const bool ok = std::memcmp(id, "FORM", 4) == 0 ? parseAiff(error) : parseWav(error);
    if (!ok)
        return false;
    m_framesLeft = m_info.frames;
    return m_file.seek(m_dataStart);
}

bool PcmReader::parseWav(QString* error)
{
    uint8_t h[12];
    if (m_file.read(reinterpret_cast<char*>(h), 12) != 12 || std::memcmp(h + 8, "WAVE", 4) != 0) {
        *error = tr("This is not a WAV file.");
        return false;
    }
    const bool rf64 = std::memcmp(h, "RF64", 4) == 0 || std::memcmp(h, "BW64", 4) == 0;
    uint64_t ds64Data = 0;
    bool haveFmt = false;
    int formatTag = 0, bits = 0, blockAlign = 0;
    const int64_t fileSize = m_file.size();
    while (true) {
        uint8_t c[8];
        if (m_file.read(reinterpret_cast<char*>(c), 8) != 8)
            break;
        uint64_t size = le32(c + 4);
        const int64_t body = m_file.pos();
        if (std::memcmp(c, "ds64", 4) == 0 && size >= 16) {
            uint8_t d[16];
            m_file.read(reinterpret_cast<char*>(d), 16);
            ds64Data = le64(d + 8);
        } else if (std::memcmp(c, "fmt ", 4) == 0 && size >= 16) {
            std::vector<uint8_t> f(size_t(std::min<uint64_t>(size, 64)));
            m_file.read(reinterpret_cast<char*>(f.data()), qint64(f.size()));
            formatTag = le16(f.data());
            m_info.channels = le16(f.data() + 2);
            m_info.sampleRate = int(le32(f.data() + 4));
            blockAlign = le16(f.data() + 12);
            bits = le16(f.data() + 14);
            if (formatTag == 0xFFFE && f.size() >= 40)
                formatTag = le16(f.data() + 24); // first two bytes of the sub-format GUID
            haveFmt = true;
        } else if (std::memcmp(c, "data", 4) == 0) {
            if (!haveFmt) {
                *error = tr("The WAV file has no format chunk before its data.");
                return false;
            }
            if (rf64 && size == 0xFFFFFFFFu)
                size = ds64Data;
            m_dataStart = body;
            const uint64_t available = uint64_t(std::max<int64_t>(0, fileSize - body));
            if (size == 0 || size > available) // unfinished recordings
                size = available;
            m_bytesPerSample = std::max(1, (bits + 7) / 8);
            if (formatTag == 1) {
                switch (m_bytesPerSample) {
                case 1: m_coding = Coding::UInt8; break;
                case 2: m_coding = Coding::Int16; break;
                case 3: m_coding = Coding::Int24; break;
                case 4: m_coding = Coding::Int32; break;
                default:
                    *error = tr("%1-bit WAV files are not supported.").arg(bits);
                    return false;
                }
                m_info.bits = bits;
            } else if (formatTag == 3 && (bits == 32 || bits == 64)) {
                m_coding = bits == 32 ? Coding::Float32 : Coding::Float64;
                m_info.floatSamples = true;
                m_info.bits = bits;
            } else {
                *error = tr("This WAV file is compressed (format %1). Only PCM and float WAV files can be read.").arg(formatTag);
                return false;
            }
            if (m_info.channels < 1 || m_info.sampleRate <= 0) {
                *error = tr("The WAV file has an invalid format.");
                return false;
            }
            const int frameBytes = std::max(blockAlign, m_bytesPerSample * m_info.channels);
            if (frameBytes != m_bytesPerSample * m_info.channels) {
                *error = tr("The WAV file has an unusual block layout and cannot be read.");
                return false;
            }
            m_info.frames = int64_t(size / uint64_t(frameBytes));
            m_info.type = FileType::Wav;
            return true;
        }
        const int64_t next = body + int64_t(size) + int64_t(size & 1);
        if (next <= body || next > fileSize || !m_file.seek(next))
            break;
    }
    *error = tr("The WAV file has no audio data.");
    return false;
}

bool PcmReader::parseAiff(QString* error)
{
    uint8_t h[12];
    if (m_file.read(reinterpret_cast<char*>(h), 12) != 12) {
        *error = tr("This is not an AIFF file.");
        return false;
    }
    const bool aifc = std::memcmp(h + 8, "AIFC", 4) == 0;
    if (!aifc && std::memcmp(h + 8, "AIFF", 4) != 0) {
        *error = tr("This is not an AIFF file.");
        return false;
    }
    bool haveComm = false;
    int bits = 0;
    uint32_t frames = 0;
    char compression[5] = "NONE";
    int64_t ssndStart = -1;
    uint64_t ssndSize = 0;
    const int64_t fileSize = m_file.size();
    while (true) {
        uint8_t c[8];
        if (m_file.read(reinterpret_cast<char*>(c), 8) != 8)
            break;
        const uint64_t size = be32(c + 4);
        const int64_t body = m_file.pos();
        if (std::memcmp(c, "COMM", 4) == 0 && size >= 18) {
            uint8_t d[26] = {};
            m_file.read(reinterpret_cast<char*>(d), qint64(std::min<uint64_t>(size, 26)));
            m_info.channels = be16(d);
            frames = be32(d + 2);
            bits = be16(d + 6);
            m_info.sampleRate = int(std::lround(readExtended(d + 8)));
            if (aifc && size >= 22)
                std::memcpy(compression, d + 18, 4);
            haveComm = true;
        } else if (std::memcmp(c, "SSND", 4) == 0 && size >= 8) {
            uint8_t d[8];
            m_file.read(reinterpret_cast<char*>(d), 8);
            ssndStart = body + 8 + be32(d);
            ssndSize = size - 8 - be32(d);
        }
        const int64_t next = body + int64_t(size) + int64_t(size & 1);
        if (next <= body || next > fileSize || !m_file.seek(next))
            break;
    }
    if (!haveComm || ssndStart < 0) {
        *error = tr("The AIFF file has no audio data.");
        return false;
    }
    const auto is = [&compression](const char* t) { return std::memcmp(compression, t, 4) == 0; };
    m_bigEndian = true;
    if (is("NONE") || is("twos") || is("sowt") || is("in24") || is("in32") || is("raw ")) {
        m_bigEndian = !is("sowt");
        if (is("in24"))
            bits = 24;
        if (is("in32"))
            bits = 32;
        m_bytesPerSample = std::max(1, (bits + 7) / 8);
        switch (m_bytesPerSample) {
        case 1: m_coding = is("raw ") ? Coding::UInt8 : Coding::Int8; break;
        case 2: m_coding = Coding::Int16; break;
        case 3: m_coding = Coding::Int24; break;
        case 4: m_coding = Coding::Int32; break;
        default:
            *error = tr("%1-bit AIFF files are not supported.").arg(bits);
            return false;
        }
        m_info.bits = bits;
    } else if (is("fl32") || is("FL32")) {
        m_coding = Coding::Float32;
        m_bytesPerSample = 4;
        m_info.bits = 32;
        m_info.floatSamples = true;
    } else if (is("fl64") || is("FL64")) {
        m_coding = Coding::Float64;
        m_bytesPerSample = 8;
        m_info.bits = 64;
        m_info.floatSamples = true;
    } else {
        *error = tr("This AIFF-C file is compressed (%1) and cannot be read.").arg(QString::fromLatin1(compression, 4));
        return false;
    }
    if (m_info.channels < 1 || m_info.sampleRate <= 0) {
        *error = tr("The AIFF file has an invalid format.");
        return false;
    }
    const uint64_t available = uint64_t(std::max<int64_t>(0, fileSize - ssndStart));
    const uint64_t frameBytes = uint64_t(m_bytesPerSample) * uint64_t(m_info.channels);
    m_info.frames = int64_t(std::min<uint64_t>(frames, std::min(ssndSize, available) / frameBytes));
    m_info.type = FileType::Aiff;
    m_dataStart = ssndStart;
    return true;
}

int64_t PcmReader::read(float* out, int64_t frames)
{
    frames = std::min(frames, m_framesLeft);
    if (frames <= 0)
        return 0;
    const int ch = m_info.channels;
    const int64_t n = frames * ch;
    m_buffer.resize(size_t(n * m_bytesPerSample));
    const qint64 got = m_file.read(reinterpret_cast<char*>(m_buffer.data()), qint64(m_buffer.size()));
    if (got < 0)
        return -1;
    const int64_t gotFrames = got / (int64_t(m_bytesPerSample) * ch);
    const int64_t count = gotFrames * ch;
    const uint8_t* p = m_buffer.data();
    const bool be = m_bigEndian;
    switch (m_coding) {
    case Coding::UInt8:
        for (int64_t i = 0; i < count; ++i) out[i] = (float(p[i]) - 128.0f) / 128.0f;
        break;
    case Coding::Int8:
        for (int64_t i = 0; i < count; ++i) out[i] = float(int8_t(p[i])) / 128.0f;
        break;
    case Coding::Int16:
        for (int64_t i = 0; i < count; ++i, p += 2) out[i] = float(int16_t(be ? be16(p) : le16(p))) / 32768.0f;
        break;
    case Coding::Int24:
        for (int64_t i = 0; i < count; ++i, p += 3) {
            const int32_t v = be ? (int32_t(p[0]) << 24 | int32_t(p[1]) << 16 | int32_t(p[2]) << 8)
                                 : (int32_t(p[2]) << 24 | int32_t(p[1]) << 16 | int32_t(p[0]) << 8);
            out[i] = float(double(v >> 8) / 8388608.0);
        }
        break;
    case Coding::Int32:
        for (int64_t i = 0; i < count; ++i, p += 4) out[i] = float(double(int32_t(be ? be32(p) : le32(p))) / 2147483648.0);
        break;
    case Coding::Float32:
        for (int64_t i = 0; i < count; ++i, p += 4) {
            const uint32_t u = be ? be32(p) : le32(p);
            float f;
            std::memcpy(&f, &u, 4);
            out[i] = std::isfinite(f) ? f : 0.0f;
        }
        break;
    case Coding::Float64:
        for (int64_t i = 0; i < count; ++i, p += 8) {
            const uint64_t u = be ? (uint64_t(be32(p)) << 32 | be32(p + 4)) : le64(p);
            double d;
            std::memcpy(&d, &u, 8);
            out[i] = std::isfinite(d) ? float(d) : 0.0f;
        }
        break;
    }
    m_framesLeft -= gotFrames;
    if (gotFrames == 0)
        m_framesLeft = 0;
    return gotFrames;
}

// ---------------------------------------------------------------- MP3 reader

class Mp3Reader : public AudioReader {
public:
    ~Mp3Reader() override
    {
        if (m_open)
            mp3dec_ex_close(&m_dec);
    }
    bool init(const QString& path, QString* error)
    {
        const std::wstring w = path.toStdWString();
        if (mp3dec_ex_open_w(&m_dec, w.c_str(), MP3D_SEEK_TO_SAMPLE) != 0 || m_dec.info.hz <= 0 || m_dec.info.channels <= 0) {
            *error = tr("This MP3 file cannot be read.");
            return false;
        }
        m_open = true;
        m_info.type = FileType::Mp3;
        m_info.sampleRate = m_dec.info.hz;
        m_info.channels = m_dec.info.channels;
        m_info.frames = int64_t(m_dec.samples / uint64_t(m_dec.info.channels));
        m_info.mp3Vbr = m_dec.vbr_tag_found != 0;
        const double secs = m_info.seconds();
        if (secs > 0)
            m_info.mp3Kbps = int(std::lround(double(QFileInfo(path).size()) * 8.0 / secs / 1000.0));
        else
            m_info.mp3Kbps = m_dec.info.bitrate_kbps;
        return true;
    }
    int64_t read(float* out, int64_t frames) override
    {
        const size_t want = size_t(frames) * size_t(m_info.channels);
        const size_t got = mp3dec_ex_read(&m_dec, out, want);
        if (got < want && m_dec.last_error && got == 0)
            return -1;
        return int64_t(got / size_t(m_info.channels));
    }

private:
    mp3dec_ex_t m_dec{};
    bool m_open = false;
};

} // namespace

std::unique_ptr<AudioReader> openAudio(const QString& path, QString* error)
{
    QString dummy;
    if (!error)
        error = &dummy;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        *error = tr("The file cannot be opened: %1").arg(f.errorString());
        return nullptr;
    }
    char id[4] = {};
    f.read(id, 4);
    f.close();
    if (std::memcmp(id, "RIFF", 4) == 0 || std::memcmp(id, "RF64", 4) == 0 || std::memcmp(id, "BW64", 4) == 0 || std::memcmp(id, "FORM", 4) == 0) {
        auto r = std::make_unique<PcmReader>();
        if (!r->init(path, error))
            return nullptr;
        return r;
    }
    auto r = std::make_unique<Mp3Reader>();
    if (!r->init(path, error)) {
        if (QFileInfo(path).suffix().compare(QStringLiteral("mp3"), Qt::CaseInsensitive) != 0)
            *error = tr("This file type is not supported. Tapecut reads WAV, AIFF and MP3.");
        return nullptr;
    }
    return r;
}

// ---------------------------------------------------------------- quantizer

SampleQuantizer::SampleQuantizer(SampleFormat f, bool dither, uint32_t seed, bool keepSilence, int shapedChannels)
    : m_format(f), m_dither(dither && (f == SampleFormat::Int16 || f == SampleFormat::Int24)), m_keepSilence(keepSilence), m_state(seed ? seed : 1u),
      m_shaped(m_dither && f == SampleFormat::Int16 ? shapedChannels : 0), m_err(size_t(m_shaped) * 5, 0.0)
{
    switch (f) {
    case SampleFormat::Int16: m_scale = 32768.0; m_min = -32768; m_max = 32767; break;
    case SampleFormat::Int24: m_scale = 8388608.0; m_min = -8388608; m_max = 8388607; break;
    case SampleFormat::Int32: m_scale = 2147483648.0; m_min = INT32_MIN; m_max = INT32_MAX; break;
    case SampleFormat::Float32: break;
    }
}

int SampleQuantizer::bytesPerSample() const
{
    return m_format == SampleFormat::Int16 ? 2 : m_format == SampleFormat::Int24 ? 3 : 4;
}

int32_t SampleQuantizer::quantize(float x)
{
    double v = double(x) * m_scale;
    double* err = nullptr;
    if (m_shaped > 0) {
        err = &m_err[size_t(m_channel) * 5];
        m_channel = (m_channel + 1) % m_shaped;
        if (m_keepSilence && x == 0.0f) {
            std::fill_n(err, 5, 0.0);
        } else {
            // Lipshitz, Vanderkooy, Wannamaker: "Minimally audible noise shaping" (1991), five taps
            static constexpr double kShape[5] = {2.033, -2.165, 1.959, -1.590, 0.6149};
            for (int i = 0; i < 5; ++i)
                v -= kShape[i] * err[i];
        }
    }
    const double wanted = v;
    if (m_dither && !(m_keepSilence && x == 0.0f)) {
        // TPDF: the sum of two uniform values, +-1 LSB peak.
        auto next = [this]() {
            m_state ^= m_state << 13;
            m_state ^= m_state >> 17;
            m_state ^= m_state << 5;
            return double(m_state) / 4294967296.0;
        };
        v += next() - next();
    }
    v = std::nearbyint(v);
    if (err && !(m_keepSilence && x == 0.0f)) {
        std::copy_backward(err, err + 4, err + 5);
        err[0] = std::clamp(v - wanted, -4.0, 4.0);
    }
    if (v < double(m_min))
        return m_min;
    if (v > double(m_max))
        return m_max;
    return int32_t(v);
}

void SampleQuantizer::toLittleEndian(const float* in, int64_t n, uint8_t* out)
{
    switch (m_format) {
    case SampleFormat::Int16:
        for (int64_t i = 0; i < n; ++i, out += 2) putLe16(out, uint32_t(quantize(in[i])));
        break;
    case SampleFormat::Int24:
        for (int64_t i = 0; i < n; ++i, out += 3) {
            const uint32_t v = uint32_t(quantize(in[i]));
            out[0] = uint8_t(v); out[1] = uint8_t(v >> 8); out[2] = uint8_t(v >> 16);
        }
        break;
    case SampleFormat::Int32:
        for (int64_t i = 0; i < n; ++i, out += 4) putLe32(out, uint32_t(quantize(in[i])));
        break;
    case SampleFormat::Float32:
        for (int64_t i = 0; i < n; ++i, out += 4) {
            uint32_t u;
            std::memcpy(&u, &in[i], 4);
            putLe32(out, u);
        }
        break;
    }
}

void SampleQuantizer::toBigEndian(const float* in, int64_t n, uint8_t* out)
{
    switch (m_format) {
    case SampleFormat::Int16:
        for (int64_t i = 0; i < n; ++i, out += 2) putBe16(out, uint32_t(quantize(in[i])));
        break;
    case SampleFormat::Int24:
        for (int64_t i = 0; i < n; ++i, out += 3) {
            const uint32_t v = uint32_t(quantize(in[i]));
            out[0] = uint8_t(v >> 16); out[1] = uint8_t(v >> 8); out[2] = uint8_t(v);
        }
        break;
    case SampleFormat::Int32:
        for (int64_t i = 0; i < n; ++i, out += 4) putBe32(out, uint32_t(quantize(in[i])));
        break;
    case SampleFormat::Float32:
        for (int64_t i = 0; i < n; ++i, out += 4) {
            uint32_t u;
            std::memcpy(&u, &in[i], 4);
            putBe32(out, u);
        }
        break;
    }
}

// ---------------------------------------------------------------- writers

namespace {

class FileWriterBase : public AudioWriter {
protected:
    bool openFile(const QString& path)
    {
        m_file.setFileName(path);
        if (!m_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            m_error = tr("The file cannot be written: %1").arg(m_file.errorString());
            return false;
        }
        return true;
    }
    bool put(const void* data, qint64 n)
    {
        if (m_file.write(static_cast<const char*>(data), n) != n) {
            m_error = tr("Writing failed: %1").arg(m_file.errorString());
            return false;
        }
        return true;
    }
    QFile m_file;
};

// The curve is made for 44.1 and 48 kHz
static int shapedFor(const WriteFormat& f) { return f.fine && f.sampleRate <= 48000 ? f.channels : 0; }

class WavWriter : public FileWriterBase {
public:
    WavWriter(const WriteFormat& f) : m_format(f), m_quant(f.sampleFormat, f.dither, 0x5EED1234u, f.keepSilence, shapedFor(f)) {}
    bool open(const QString& path)
    {
        if (!openFile(path))
            return false;
        m_float = m_format.sampleFormat == SampleFormat::Float32;
        m_bytes = m_quant.bytesPerSample();
        uint8_t h[128] = {};
        int p = 0;
        std::memcpy(h, "RIFF", 4); p = 8;
        std::memcpy(h + p, "WAVE", 4); p += 4;
        // JUNK keeps room for a ds64 chunk, in case the file grows past 4 GB (RF64).
        std::memcpy(h + p, "JUNK", 4); putLe32(h + p + 4, 28); p += 8 + 28;
        std::memcpy(h + p, "fmt ", 4);
        putLe32(h + p + 4, m_float ? 18 : 16);
        putLe16(h + p + 8, m_float ? 3 : 1);
        putLe16(h + p + 10, uint32_t(m_format.channels));
        putLe32(h + p + 12, uint32_t(m_format.sampleRate));
        putLe32(h + p + 16, uint32_t(m_format.sampleRate * m_format.channels * m_bytes));
        putLe16(h + p + 20, uint32_t(m_format.channels * m_bytes));
        putLe16(h + p + 22, uint32_t(m_bytes * 8));
        p += 8 + (m_float ? 18 : 16);
        if (m_float) {
            std::memcpy(h + p, "fact", 4); putLe32(h + p + 4, 4); m_factPos = p + 8; p += 12;
        }
        std::memcpy(h + p, "data", 4);
        m_dataSizePos = p + 4;
        p += 8;
        m_headerSize = p;
        return put(h, p);
    }
    bool write(const float* in, int64_t frames) override
    {
        const int64_t n = frames * m_format.channels;
        m_bytesBuf.resize(size_t(n * m_bytes));
        m_quant.toLittleEndian(in, n, m_bytesBuf.data());
        m_frames += frames;
        return put(m_bytesBuf.data(), qint64(m_bytesBuf.size()));
    }
    bool finish() override
    {
        const uint64_t dataBytes = uint64_t(m_frames) * uint64_t(m_format.channels) * uint64_t(m_bytes);
        if (dataBytes & 1) {
            const uint8_t zero = 0;
            if (!put(&zero, 1))
                return false;
        }
        const uint64_t riffSize = uint64_t(m_headerSize) - 8 + dataBytes + (dataBytes & 1);
        uint8_t b[8];
        if (riffSize > 0xFFFFFFFFull) {
            // RF64: RIFF -> RF64, JUNK -> ds64, 32-bit sizes become -1.
            m_file.seek(0);
            uint8_t h[48] = {};
            std::memcpy(h, "RF64", 4); putLe32(h + 4, 0xFFFFFFFFu); std::memcpy(h + 8, "WAVE", 4);
            std::memcpy(h + 12, "ds64", 4); putLe32(h + 16, 28);
            putLe64(h + 20, riffSize); putLe64(h + 28, dataBytes); putLe64(h + 36, uint64_t(m_frames)); putLe32(h + 44, 0);
            if (!put(h, 48))
                return false;
            m_file.seek(m_dataSizePos);
            putLe32(b, 0xFFFFFFFFu);
            if (!put(b, 4))
                return false;
        } else {
            m_file.seek(4);
            putLe32(b, uint32_t(riffSize));
            if (!put(b, 4))
                return false;
            m_file.seek(m_dataSizePos);
            putLe32(b, uint32_t(dataBytes));
            if (!put(b, 4))
                return false;
        }
        if (m_factPos) {
            m_file.seek(m_factPos);
            putLe32(b, uint32_t(std::min<int64_t>(m_frames, 0xFFFFFFFF)));
            if (!put(b, 4))
                return false;
        }
        m_file.close();
        return m_file.error() == QFile::NoError;
    }

private:
    WriteFormat m_format;
    SampleQuantizer m_quant;
    bool m_float = false;
    int m_bytes = 2;
    int m_headerSize = 0;
    int m_dataSizePos = 0;
    int m_factPos = 0;
    int64_t m_frames = 0;
    std::vector<uint8_t> m_bytesBuf;
};

class AiffWriter : public FileWriterBase {
public:
    AiffWriter(const WriteFormat& f) : m_format(f), m_quant(f.sampleFormat, f.dither, 0x5EED1234u, f.keepSilence, shapedFor(f)) {}
    bool open(const QString& path)
    {
        if (!openFile(path))
            return false;
        m_float = m_format.sampleFormat == SampleFormat::Float32;
        m_bytes = m_quant.bytesPerSample();
        uint8_t h[128] = {};
        int p = 0;
        std::memcpy(h, "FORM", 4); p = 8;
        std::memcpy(h + p, m_float ? "AIFC" : "AIFF", 4); p += 4;
        if (m_float) {
            std::memcpy(h + p, "FVER", 4); putBe32(h + p + 4, 4); putBe32(h + p + 8, 0xA2805140u); p += 12;
        }
        static const char kFloatName[] = "\x16" "32-bit floating point"; // pascal string, padded to even
        const int commSize = m_float ? 18 + 4 + 22 : 18;
        std::memcpy(h + p, "COMM", 4); putBe32(h + p + 4, uint32_t(commSize));
        putBe16(h + p + 8, uint32_t(m_format.channels));
        m_framesPos = p + 10;
        putBe16(h + p + 14, uint32_t(m_bytes * 8));
        writeExtended(h + p + 16, m_format.sampleRate);
        if (m_float) {
            std::memcpy(h + p + 26, "fl32", 4);
            std::memcpy(h + p + 30, kFloatName, 22);
        }
        p += 8 + commSize;
        std::memcpy(h + p, "SSND", 4);
        m_ssndSizePos = p + 4;
        p += 16; // size, offset 0, block size 0
        m_headerSize = p;
        return put(h, p);
    }
    bool write(const float* in, int64_t frames) override
    {
        const int64_t n = frames * m_format.channels;
        m_bytesBuf.resize(size_t(n * m_bytes));
        m_quant.toBigEndian(in, n, m_bytesBuf.data());
        m_frames += frames;
        return put(m_bytesBuf.data(), qint64(m_bytesBuf.size()));
    }
    bool finish() override
    {
        const uint64_t dataBytes = uint64_t(m_frames) * uint64_t(m_format.channels) * uint64_t(m_bytes);
        if (dataBytes & 1) {
            const uint8_t zero = 0;
            if (!put(&zero, 1))
                return false;
        }
        const uint64_t formSize = uint64_t(m_headerSize) - 8 + dataBytes + (dataBytes & 1);
        if (formSize > 0xFFFFFFFFull) {
            m_error = tr("The audio is too long for an AIFF file (over 4 GB). Use WAV instead.");
            return false;
        }
        uint8_t b[4];
        m_file.seek(4);
        putBe32(b, uint32_t(formSize));
        bool ok = put(b, 4);
        m_file.seek(m_framesPos);
        putBe32(b, uint32_t(m_frames));
        ok = ok && put(b, 4);
        m_file.seek(m_ssndSizePos);
        putBe32(b, uint32_t(dataBytes + 8));
        ok = ok && put(b, 4);
        m_file.close();
        return ok && m_file.error() == QFile::NoError;
    }

private:
    WriteFormat m_format;
    SampleQuantizer m_quant;
    bool m_float = false;
    int m_bytes = 2;
    int m_headerSize = 0;
    int m_framesPos = 0;
    int m_ssndSizePos = 0;
    int64_t m_frames = 0;
    std::vector<uint8_t> m_bytesBuf;
};

class Mp3Writer : public FileWriterBase {
public:
    explicit Mp3Writer(const WriteFormat& f) : m_format(f) {}
    ~Mp3Writer() override
    {
        if (m_lame)
            lame_close(m_lame);
    }
    bool open(const QString& path)
    {
        if (m_format.sampleRate != 44100 && m_format.sampleRate != 48000) {
            m_error = tr("MP3 files are written at 44.1 kHz or 48 kHz.");
            return false;
        }
        m_lame = lame_init();
        if (!m_lame) {
            m_error = tr("The MP3 encoder could not be started.");
            return false;
        }
        lame_set_in_samplerate(m_lame, m_format.sampleRate);
        lame_set_out_samplerate(m_lame, m_format.sampleRate);
        lame_set_num_channels(m_lame, m_format.channels);
        lame_set_mode(m_lame, m_format.channels == 1 ? MONO : JOINT_STEREO);
        lame_set_quality(m_lame, m_format.fine ? 0 : 2);
        lame_set_bWriteVbrTag(m_lame, 1);
        if (m_format.mp3Vbr) {
            lame_set_VBR(m_lame, vbr_default);
            lame_set_VBR_quality(m_lame, float(std::clamp(m_format.mp3VbrQuality, 0, 9)));
        } else {
            lame_set_VBR(m_lame, vbr_off);
            lame_set_brate(m_lame, m_format.mp3Kbps);
        }
        if (lame_init_params(m_lame) < 0) {
            m_error = tr("The MP3 encoder does not accept these settings.");
            return false;
        }
        return openFile(path);
    }
    bool write(const float* in, int64_t frames) override
    {
        const int chunk = 1152 * 16;
        for (int64_t done = 0; done < frames;) {
            const int n = int(std::min<int64_t>(chunk, frames - done));
            m_out.resize(size_t(n) * 5 / 4 + 7200);
            int bytes;
            const float* src = in + done * m_format.channels;
            if (m_format.channels == 2)
                bytes = lame_encode_buffer_interleaved_ieee_float(m_lame, src, n, m_out.data(), int(m_out.size()));
            else
                bytes = lame_encode_buffer_ieee_float(m_lame, src, src, n, m_out.data(), int(m_out.size()));
            if (bytes < 0) {
                m_error = tr("MP3 encoding failed (%1).").arg(bytes);
                return false;
            }
            if (bytes > 0 && !put(m_out.data(), bytes))
                return false;
            done += n;
        }
        return true;
    }
    bool finish() override
    {
        m_out.resize(7200 * 2);
        const int bytes = lame_encode_flush(m_lame, m_out.data(), int(m_out.size()));
        if (bytes < 0) {
            m_error = tr("MP3 encoding failed (%1).").arg(bytes);
            return false;
        }
        if (bytes > 0 && !put(m_out.data(), bytes))
            return false;
        // The LAME / Xing tag (length, gapless information) goes over the first frame.
        std::vector<unsigned char> tag(4096);
        const size_t tagSize = lame_get_lametag_frame(m_lame, tag.data(), tag.size());
        if (tagSize > 0 && tagSize <= tag.size()) {
            m_file.seek(0);
            if (!put(tag.data(), qint64(tagSize)))
                return false;
        }
        m_file.close();
        return m_file.error() == QFile::NoError;
    }

private:
    WriteFormat m_format;
    lame_t m_lame = nullptr;
    std::vector<unsigned char> m_out;
};

} // namespace

std::unique_ptr<AudioWriter> createWriter(const QString& path, const WriteFormat& format, QString* error)
{
    QString dummy;
    if (!error)
        error = &dummy;
    if (format.channels < 1 || format.channels > 2) {
        *error = tr("Only mono and stereo files can be written.");
        return nullptr;
    }
    switch (format.type) {
    case FileType::Wav: {
        auto w = std::make_unique<WavWriter>(format);
        if (!w->open(path)) {
            *error = w->error();
            return nullptr;
        }
        return w;
    }
    case FileType::Aiff: {
        auto w = std::make_unique<AiffWriter>(format);
        if (!w->open(path)) {
            *error = w->error();
            return nullptr;
        }
        return w;
    }
    case FileType::Mp3: {
        auto w = std::make_unique<Mp3Writer>(format);
        if (!w->open(path)) {
            *error = w->error();
            return nullptr;
        }
        return w;
    }
    }
    return nullptr;
}

} // namespace tc
