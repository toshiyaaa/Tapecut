// SPDX-License-Identifier: GPL-3.0-only
#include "Source.h"

#include "AudioFile.h"
#include "Resampler.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <thread>

namespace tc {

static QString tr(const char* s) { return QCoreApplication::translate("tc::Source", s); }

static constexpr uint32_t kPeakMagic = 0x4B504354; // "TCPK"
static constexpr uint32_t kCacheVersion = 1;

Source::~Source()
{
    if (m_data && m_own.empty())
        m_cache.unmap(reinterpret_cast<uchar*>(const_cast<float*>(m_data)));
}

bool Source::mapCache(const QString& cachePath, QString* error)
{
    m_cache.setFileName(cachePath);
    if (!m_cache.open(QIODevice::ReadOnly)) {
        *error = tr("The cache file cannot be opened: %1").arg(m_cache.errorString());
        return false;
    }
    const qint64 bytes = int64_t(frames) * channels * 4;
    if (m_cache.size() < bytes || bytes <= 0) {
        *error = tr("The cache file is incomplete.");
        return false;
    }
    m_data = reinterpret_cast<const float*>(m_cache.map(0, bytes));
    if (!m_data) {
        *error = tr("The cache file cannot be mapped: %1").arg(m_cache.errorString());
        return false;
    }
    return true;
}

float* Source::allocate(int64_t frameCount, int channelCount, int sampleRate)
{
    frames = frameCount;
    channels = channelCount;
    rate = sampleRate;
    m_own.assign(size_t(frameCount * channelCount), 0.0f);
    m_data = m_own.data();
    return m_own.data();
}

static void buildPeaks(Source& s)
{
    const int blockSizes[2] = {256, 4096};
    const int ch = s.channels;
    const float* d = s.samples();
    for (int lv = 0; lv < 2; ++lv) {
        PeakLevel& p = s.peaks[lv];
        p.blockFrames = blockSizes[lv];
        const int64_t blocks = (s.frames + p.blockFrames - 1) / p.blockFrames;
        p.data.assign(size_t(blocks * 4), 0);
        for (int64_t b = 0; b < blocks; ++b) {
            for (int c = 0; c < 2; ++c) {
                int16_t mn, mx;
                if (lv == 1) { // from level 0
                    const PeakLevel& l0 = s.peaks[0];
                    const int64_t first = b * 16, last = std::min(first + 16, l0.blocks());
                    mn = 32767; mx = -32768;
                    for (int64_t k = first; k < last; ++k) {
                        mn = std::min(mn, l0.data[size_t(k * 4 + c * 2)]);
                        mx = std::max(mx, l0.data[size_t(k * 4 + c * 2 + 1)]);
                    }
                    if (first >= last) mn = mx = 0;
                } else {
                    const int cc = c < ch ? c : 0;
                    const int64_t first = b * p.blockFrames, last = std::min(first + p.blockFrames, s.frames);
                    float fmn = 0, fmx = 0;
                    if (first < last) { fmn = fmx = d[first * ch + cc]; }
                    for (int64_t f = first; f < last; ++f) {
                        const float v = d[f * ch + cc];
                        fmn = std::min(fmn, v);
                        fmx = std::max(fmx, v);
                    }
                    mn = int16_t(std::clamp(std::floor(fmn * 32767.0f), -32768.0f, 32767.0f));
                    mx = int16_t(std::clamp(std::ceil(fmx * 32767.0f), -32768.0f, 32767.0f));
                }
                p.data[size_t(b * 4 + c * 2)] = mn;
                p.data[size_t(b * 4 + c * 2 + 1)] = mx;
            }
        }
    }
}

static bool savePeaks(const Source& s, const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    struct Head { uint32_t magic, version, channels, rate; int64_t frames; int32_t origRate, origCh, origBits, origFloat, type, kbps, vbr, dropped; int64_t origFrames; } h{};
    h.magic = kPeakMagic; h.version = kCacheVersion; h.channels = uint32_t(s.channels); h.rate = uint32_t(s.rate); h.frames = s.frames;
    h.origRate = s.original.sampleRate; h.origCh = s.original.channels; h.origBits = s.original.bits; h.origFloat = s.original.floatSamples;
    h.type = int(s.original.type); h.kbps = s.original.mp3Kbps; h.vbr = s.original.mp3Vbr; h.dropped = s.droppedChannels; h.origFrames = s.original.frames;
    f.write(reinterpret_cast<const char*>(&h), sizeof h);
    for (const auto& p : s.peaks) {
        const int64_t n = int64_t(p.data.size());
        f.write(reinterpret_cast<const char*>(&n), 8);
        f.write(reinterpret_cast<const char*>(p.data.data()), n * 2);
    }
    return f.error() == QFile::NoError;
}

static bool loadPeaks(Source& s, const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    struct Head { uint32_t magic, version, channels, rate; int64_t frames; int32_t origRate, origCh, origBits, origFloat, type, kbps, vbr, dropped; int64_t origFrames; } h{};
    if (f.read(reinterpret_cast<char*>(&h), sizeof h) != sizeof h || h.magic != kPeakMagic || h.version != kCacheVersion)
        return false;
    s.channels = int(h.channels); s.rate = int(h.rate); s.frames = h.frames;
    s.original.sampleRate = h.origRate; s.original.channels = h.origCh; s.original.bits = h.origBits; s.original.floatSamples = h.origFloat;
    s.original.type = FileType(h.type); s.original.mp3Kbps = h.kbps; s.original.mp3Vbr = h.vbr; s.droppedChannels = h.dropped; s.original.frames = h.origFrames;
    const int blockSizes[2] = {256, 4096};
    for (int lv = 0; lv < 2; ++lv) {
        int64_t n = 0;
        if (f.read(reinterpret_cast<char*>(&n), 8) != 8 || n < 0 || n > (int64_t(1) << 34))
            return false;
        s.peaks[lv].blockFrames = blockSizes[lv];
        s.peaks[lv].data.resize(size_t(n));
        if (f.read(reinterpret_cast<char*>(s.peaks[lv].data.data()), n * 2) != n * 2)
            return false;
    }
    return s.channels >= 1 && s.channels <= 2 && s.frames > 0;
}

QString sourceKey(const QString& path, int rate)
{
    const QFileInfo fi(path);
    QCryptographicHash h(QCryptographicHash::Sha1);
    h.addData(fi.absoluteFilePath().toLower().toUtf8());
    h.addData(QByteArray::number(fi.size()));
    h.addData(QByteArray::number(fi.lastModified().toMSecsSinceEpoch()));
    h.addData(QByteArray::number(rate));
    h.addData(QByteArray::number(kCacheVersion));
    return QString::fromLatin1(h.result().toHex().left(24));
}

bool reuseCache(Source& s, const QString& base)
{
    QString e;
    return QFileInfo::exists(base + QStringLiteral(".f32")) && loadPeaks(s, base + QStringLiteral(".peaks")) &&
           s.mapCache(base + QStringLiteral(".f32"), &e);
}

bool finishCache(Source& s, const QString& base, QString* error)
{
    if (!s.mapCache(base + QStringLiteral(".f32"), error))
        return false;
    buildPeaks(s);
    savePeaks(s, base + QStringLiteral(".peaks"));
    return true;
}

std::shared_ptr<Source> loadSource(const QString& path, int projectRate, const QString& cacheDir,
                                   const LoadProgress& lp, QString* error)
{
    QString dummy;
    if (!error)
        error = &dummy;
    const auto cancelled = [&lp]() { return lp.cancel && lp.cancel->load(); };
    const auto report = [&lp](double v) { if (lp.progress) lp.progress(std::clamp(v, 0.0, 1.0)); };

    QDir().mkpath(cacheDir);
    const QString key = sourceKey(path, projectRate);
    const QString cachePath = QDir(cacheDir).filePath(key + QStringLiteral(".f32"));
    const QString peakPath = QDir(cacheDir).filePath(key + QStringLiteral(".peaks"));

    auto src = std::make_shared<Source>();
    src->path = QFileInfo(path).absoluteFilePath();

    // Reuse what was decoded before.
    if (QFileInfo::exists(cachePath) && loadPeaks(*src, peakPath) && src->rate == projectRate) {
        QString e;
        if (src->mapCache(cachePath, &e)) {
            report(1.0);
            return src;
        }
        src = std::make_shared<Source>();
        src->path = QFileInfo(path).absoluteFilePath();
    }

    auto reader = openAudio(path, error);
    if (!reader)
        return nullptr;
    const AudioInfo info = reader->info();
    if (info.frames <= 0) {
        *error = tr("The file contains no audio.");
        return nullptr;
    }
    src->original = info;
    src->rate = projectRate;
    src->channels = std::min(info.channels, 2);
    src->droppedChannels = info.channels > 2;
    const int inCh = info.channels, outCh = src->channels;
    const bool resample = info.sampleRate != projectRate;

    // 1. Decode (only the first two channels are kept) to a raw float file.
    const QString rawPath = resample ? cachePath + QStringLiteral(".raw") : cachePath + QStringLiteral(".part");
    int64_t decoded = 0;
    {
        QFile raw(rawPath);
        if (!raw.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            *error = tr("The cache file cannot be written: %1").arg(raw.errorString());
            return nullptr;
        }
        const int64_t chunk = 65536;
        std::vector<float> in(size_t(chunk * inCh)), out(size_t(chunk * outCh));
        while (true) {
            const int64_t got = reader->read(in.data(), chunk);
            if (got < 0) {
                *error = tr("Reading the file failed.");
                raw.remove();
                return nullptr;
            }
            if (got == 0)
                break;
            const float* w = in.data();
            if (inCh != outCh) {
                for (int64_t f = 0; f < got; ++f)
                    for (int c = 0; c < outCh; ++c)
                        out[size_t(f * outCh + c)] = in[size_t(f * inCh + c)];
                w = out.data();
            }
            if (raw.write(reinterpret_cast<const char*>(w), got * outCh * 4) != got * outCh * 4) {
                *error = tr("The cache file cannot be written: %1").arg(raw.errorString());
                raw.remove();
                return nullptr;
            }
            decoded += got;
            report((resample ? 0.4 : 0.95) * double(decoded) / double(std::max<int64_t>(1, info.frames)));
            if (cancelled()) {
                raw.close();
                raw.remove();
                *error = tr("Cancelled.");
                return nullptr;
            }
        }
    }
    if (decoded <= 0) {
        QFile::remove(rawPath);
        *error = tr("The file contains no audio.");
        return nullptr;
    }

    QFile::remove(cachePath);
    if (!resample) {
        src->frames = decoded;
        if (!QFile::rename(rawPath, cachePath)) {
            *error = tr("The cache file cannot be written.");
            QFile::remove(rawPath);
            return nullptr;
        }
    } else {
        // 2. Resample each channel in its own thread, straight into the mapped cache file.
        QFile raw(rawPath);
        if (!raw.open(QIODevice::ReadOnly)) {
            *error = tr("The cache file cannot be opened.");
            return nullptr;
        }
        const float* rin = reinterpret_cast<const float*>(raw.map(0, decoded * outCh * 4));
        const double ratio = double(projectRate) / double(info.sampleRate);
        const int64_t capacity = int64_t(std::ceil(double(decoded) * ratio)) + 1024;
        QFile outFile(cachePath);
        if (!rin || !outFile.open(QIODevice::ReadWrite | QIODevice::Truncate) || !outFile.resize(capacity * outCh * 4)) {
            *error = tr("The cache file cannot be written: %1").arg(outFile.errorString());
            raw.close();
            QFile::remove(rawPath);
            return nullptr;
        }
        float* wout = reinterpret_cast<float*>(outFile.map(0, capacity * outCh * 4));
        if (!wout) {
            *error = tr("The cache file cannot be mapped: %1").arg(outFile.errorString());
            return nullptr;
        }
        std::vector<int64_t> produced(size_t(outCh), 0);
        std::vector<std::atomic<int64_t>> consumed(static_cast<size_t>(outCh));
        for (auto& c : consumed) c = 0;
        std::atomic<bool> failed{false};
        auto work = [&](int c) {
            Resampler rs(1, info.sampleRate, projectRate);
            if (!rs.ok()) { failed = true; return; }
            const int64_t chunk = 32768;
            std::vector<float> mono(static_cast<size_t>(chunk)), res;
            int64_t outPos = 0;
            for (int64_t pos = 0; pos < decoded && !(lp.cancel && lp.cancel->load()); pos += chunk) {
                const int64_t n = std::min(chunk, decoded - pos);
                for (int64_t i = 0; i < n; ++i)
                    mono[size_t(i)] = rin[(pos + i) * outCh + c];
                res.clear();
                rs.process(mono.data(), n, pos + n >= decoded, res);
                for (size_t i = 0; i < res.size() && outPos < capacity; ++i, ++outPos)
                    wout[outPos * outCh + c] = res[i];
                consumed[size_t(c)] = pos + n;
            }
            produced[size_t(c)] = outPos;
        };
        std::vector<std::thread> threads;
        for (int c = 0; c < outCh; ++c)
            threads.emplace_back(work, c);
        while (true) {
            bool done = true;
            int64_t sum = 0;
            for (int c = 0; c < outCh; ++c) {
                sum += consumed[size_t(c)];
                if (consumed[size_t(c)] < decoded) done = false;
            }
            report(0.4 + 0.55 * double(sum) / double(decoded * outCh));
            if (done || cancelled())
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        for (auto& t : threads)
            t.join();
        outFile.unmap(reinterpret_cast<uchar*>(wout));
        raw.unmap(reinterpret_cast<uchar*>(const_cast<float*>(rin)));
        raw.close();
        QFile::remove(rawPath);
        if (cancelled() || failed) {
            outFile.close();
            outFile.remove();
            *error = cancelled() ? tr("Cancelled.") : tr("The sample rate could not be converted.");
            return nullptr;
        }
        src->frames = *std::min_element(produced.begin(), produced.end());
        outFile.resize(src->frames * outCh * 4);
        outFile.close();
    }

    if (!src->mapCache(cachePath, error))
        return nullptr;
    buildPeaks(*src);
    savePeaks(*src, peakPath);
    report(1.0);
    return src;
}

qint64 cacheSize(const QString& cacheDir)
{
    qint64 total = 0;
    QDirIterator it(cacheDir, QDir::Files);
    while (it.hasNext()) {
        it.next();
        total += it.fileInfo().size();
    }
    return total;
}

void clearCache(const QString& cacheDir)
{
    QDirIterator it(cacheDir, QDir::Files);
    while (it.hasNext())
        QFile::remove(it.next()); // files in use stay (Windows keeps them locked)
}

} // namespace tc
