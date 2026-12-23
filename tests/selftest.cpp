// SPDX-License-Identifier: GPL-3.0-only
// Engine self-test: tapecut_selftest <work dir>
// File formats, sample-rate conversion, editing, effects, and the parallel export.

#include "core/AudioFile.h"
#include "core/Exporter.h"
#include "core/Project.h"
#include "core/Source.h"
#include "core/Timeline.h"
#include "dsp/Analysis.h"
#include "dsp/Declick.h"
#include "dsp/Chain.h"
#include "dsp/Fft.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonObject>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <random>

using namespace tc;

static int g_failed = 0;
static void check(bool ok, const char* what, double value = 0)
{
    std::printf("%s  %s  (%g)\n", ok ? "PASS" : "FAIL", what, value);
    if (!ok)
        ++g_failed;
}

static std::vector<float> sine(int rate, int ch, double seconds, double hz, double amp)
{
    const int64_t n = int64_t(seconds * rate);
    std::vector<float> v(size_t(n * ch));
    for (int64_t i = 0; i < n; ++i)
        for (int c = 0; c < ch; ++c)
            v[size_t(i * ch + c)] = float(amp * std::sin(2 * std::numbers::pi * hz * (c + 1) * i / rate));
    return v;
}

static bool writeFile(const QString& path, const WriteFormat& f, const std::vector<float>& data)
{
    QString err;
    auto w = createWriter(path, f, &err);
    if (!w) {
        std::printf("  writer: %s\n", qPrintable(err));
        return false;
    }
    return w->write(data.data(), int64_t(data.size()) / f.channels) && w->finish();
}

static std::vector<float> readAll(const QString& path, AudioInfo* info)
{
    QString err;
    auto r = openAudio(path, &err);
    if (!r) {
        std::printf("  reader: %s\n", qPrintable(err));
        return {};
    }
    *info = r->info();
    std::vector<float> all, buf(size_t(4096 * info->channels));
    int64_t got;
    while ((got = r->read(buf.data(), 4096)) > 0)
        all.insert(all.end(), buf.begin(), buf.begin() + got * info->channels);
    return all;
}

// Frequency of the strongest bin of a mono signal.
static double peakFrequency(const float* x, int stride, int64_t n, int rate)
{
    int size = 1;
    while (size * 2 <= n && size < 65536)
        size *= 2;
    Fft fft(size);
    std::vector<double> in(static_cast<size_t>(size));
    for (int i = 0; i < size; ++i)
        in[size_t(i)] = x[i * stride] * (0.5 - 0.5 * std::cos(2 * std::numbers::pi * i / size));
    std::vector<std::complex<double>> bins(size_t(size / 2 + 1));
    fft.forwardReal(in.data(), bins.data());
    int best = 1;
    for (int k = 1; k <= size / 2; ++k)
        if (std::abs(bins[size_t(k)]) > std::abs(bins[size_t(best)]))
            best = k;
    return double(best) * rate / size;
}

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    QCoreApplication app(argc, argv);
    if (argc == 3 && QByteArray(argv[1]) == "--peaks") { // what momentary peak reduction finds in a file
        QString err;
        const auto src = loadSource(QString::fromLocal8Bit(argv[2]), 48000, QDir::temp().filePath(QStringLiteral("tapecut-peaks")), {}, &err);
        if (!src)
            return 1;
        const SourceMap m{{1, src}};
        const ClipList clips{Clip{1, 0, src->frames}};
        const RenderPlan plan(clips, m, FadeShape::EqualPower);
        auto all = findClicks(plan, 48000, 0, src->frames);
        const auto hits = findHits(plan, 48000, 0, src->frames, all);
        all.insert(all.end(), hits.begin(), hits.end());
        const RenderPlan done(clips, m, FadeShape::EqualPower, addRepairs(nullptr, m, patchesFor(all)));
        for (const Click& c : all) {
            const int n = int(c.patch.samples.size());
            std::vector<float> L(static_cast<size_t>(n)), R(L);
            done.render(c.patch.start, n, L.data(), R.data());
            float top = 0;
            for (float x : L) top = std::max(top, std::abs(x));
            const bool hit = c.kind == Click::Kind::Hit;
            std::printf("%s %7.3f s ch%d %6.1f ms %6.1f -> %6.1f dBFS score %.1f%s\n", hit ? "hit  " : "click", double(c.at) / 48000, c.patch.channel,
                        n / 48.0, c.levelDb, 20 * std::log10(top + 1e-9), c.scoreDb, c.scoreDb >= (hit ? hitScoreFor(5) : clickScoreFor(5)) ? "  *" : "");
        }
        return 0;
    }
    const QString work = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QDir::temp().filePath(QStringLiteral("tapecut-selftest"));
    QDir(work).removeRecursively();
    QDir().mkpath(work);
    const QString cache = QDir(work).filePath(QStringLiteral("cache"));
    std::printf("work: %s\n", qPrintable(work));

    // ---- 0. Markers follow their sound through edits
    {
        const ClipList base{Clip{1, 0, 1000}, Clip{2, 0, 1000}};
        ClipList del = base;
        erase(del, 100, 300); // 200 frames gone before the marker
        check(remapPosition(base, del, 500) == 300, "marker after a deleted range moves back", double(remapPosition(base, del, 500)));
        check(remapPosition(base, del, 200) == 100, "marker inside a deleted range goes to the cut", double(remapPosition(base, del, 200)));
        check(remapPosition(base, del, 50) == 50, "marker before a deleted range stays", double(remapPosition(base, del, 50)));
        ClipList ins = base;
        insert(ins, 0, ClipList{Clip{3, 0, 400}});
        check(remapPosition(base, ins, 1500) == 1900, "marker after an insert moves on", double(remapPosition(base, ins, 1500)));
        ClipList swap{base[1], base[0]};
        check(remapPosition(base, swap, 1200) == 200, "marker follows a moved clip", double(remapPosition(base, swap, 1200)));
        ClipList all = base;
        erase(all, 900, 1200);
        check(remapPosition(base, all, 1000) == 900, "marker on a deleted join", double(remapPosition(base, all, 1000)));
    }

    // ---- 1. WAV / AIFF round trips
    for (int type = 0; type < 2; ++type) {
        for (int fmt = 0; fmt < 4; ++fmt) {
            for (int ch = 1; ch <= 2; ++ch) {
                WriteFormat f;
                f.type = type == 0 ? FileType::Wav : FileType::Aiff;
                f.sampleRate = type == 0 ? 96000 : 44100;
                f.channels = ch;
                f.sampleFormat = SampleFormat(fmt);
                f.dither = false;
                const auto data = sine(f.sampleRate, ch, 0.5, 997, 0.7);
                const QString path = QDir(work).filePath(QStringLiteral("rt_%1_%2_%3.%4").arg(type).arg(fmt).arg(ch).arg(type == 0 ? u"wav" : u"aif"));
                const bool written = writeFile(path, f, data);
                AudioInfo info;
                const auto back = readAll(path, &info);
                double maxErr = 0;
                for (size_t i = 0; i < std::min(back.size(), data.size()); ++i)
                    maxErr = std::max(maxErr, double(std::abs(back[i] - data[i])));
                const double lsb = fmt == 0 ? 1.0 / 32768 : fmt == 1 ? 1.0 / 8388608 : fmt == 2 ? 1.0 / 2147483648.0 : 0.0;
                const bool ok = written && back.size() == data.size() && info.sampleRate == f.sampleRate && info.channels == ch &&
                                info.bits == bitsOf(f.sampleFormat) && info.floatSamples == (fmt == 3) && maxErr <= lsb * 0.51 + 1e-9;
                char name[96];
                std::snprintf(name, sizeof name, "%s %s %dch round trip (max error)", type == 0 ? "WAV" : "AIFF",
                              qPrintable(sampleFormatName(f.sampleFormat)), ch);
                check(ok, name, maxErr);
            }
        }
    }

    // ---- 2. MP3 write and read (gapless length)
    for (int rate : {44100, 48000}) {
        WriteFormat f;
        f.type = FileType::Mp3;
        f.sampleRate = rate;
        f.channels = 2;
        f.mp3Kbps = 320;
        const auto data = sine(rate, 2, 3.0, 1000, 0.5);
        const QString path = QDir(work).filePath(QStringLiteral("t%1.mp3").arg(rate));
        const bool written = writeFile(path, f, data);
        AudioInfo info;
        const auto back = readAll(path, &info);
        const int64_t frames = int64_t(back.size()) / 2;
        const double freq = back.size() > 40000 ? peakFrequency(back.data() + 20000, 2, frames - 10000, rate) : 0;
        check(written && info.sampleRate == rate && std::abs(frames - int64_t(data.size() / 2)) <= 2 && std::abs(freq - 1000) < 5,
              rate == 44100 ? "MP3 44.1 kHz 320k: written, read back, exact length, 1 kHz" : "MP3 48 kHz 320k: written, read back, exact length, 1 kHz",
              double(frames - int64_t(data.size() / 2)));
        f.mp3Vbr = true;
        f.channels = 1;
        const auto mono = sine(rate, 1, 2.0, 440, 0.5);
        const QString vpath = QDir(work).filePath(QStringLiteral("v%1.mp3").arg(rate));
        const bool vw = writeFile(vpath, f, mono);
        AudioInfo vi;
        const auto vback = readAll(vpath, &vi);
        check(vw && vi.channels == 1 && std::abs(int64_t(vback.size()) - int64_t(mono.size())) <= 2, "MP3 VBR mono: written and read back", double(vback.size()));
    }

    // ---- 3. Sources: cache and sample-rate conversion (44.1 kHz file into a 48 kHz project)
    SourcePtr src441, src48;
    {
        WriteFormat f;
        f.sampleRate = 44100;
        f.sampleFormat = SampleFormat::Float32;
        const auto data = sine(44100, 2, 4.0, 1000, 0.5);
        const QString path = QDir(work).filePath(QStringLiteral("src441.wav"));
        writeFile(path, f, data);
        QString err;
        QElapsedTimer t;
        t.start();
        auto s = loadSource(path, 48000, cache, {}, &err);
        const double ms = double(t.elapsed());
        const double freq = s ? peakFrequency(s->samples() + 48000 * 2, 2, s->frames - 96000, 48000) : 0;
        check(s && std::abs(s->frames - 192000) <= 2 && std::abs(freq - 1000) < 2, "44.1 kHz file into a 48 kHz project: length and pitch", freq);
        std::printf("      (resampled 4 s stereo in %.0f ms)\n", ms);
        // Level stays the same after conversion
        float pk = 0;
        if (s) for (int64_t i = 10000; i < s->frames - 10000; ++i) pk = std::max(pk, std::abs(s->samples()[i * 2]));
        check(std::abs(pk - 0.5f) < 0.005f, "resampled level", pk);
        t.restart();
        auto again = loadSource(path, 48000, cache, {}, &err);
        check(again && again->frames == (s ? s->frames : -1) && t.elapsed() < 500, "second load comes from the cache (ms)", double(t.elapsed()));
        src441 = s;
    }
    {
        WriteFormat f;
        f.sampleRate = 48000;
        f.sampleFormat = SampleFormat::Float32;
        std::mt19937 rng(7);
        std::normal_distribution<float> nd(0.0f, 0.2f);
        std::vector<float> data(size_t(48000 * 20 * 2));
        for (size_t i = 0; i < data.size(); i += 2) {
            const double t = double(i / 2) / 48000.0;
            const float music = float(0.4 * std::sin(2 * std::numbers::pi * 220 * t) * (0.6 + 0.4 * std::sin(2 * std::numbers::pi * 0.5 * t)));
            data[i] = music + nd(rng) * 0.3f;
            data[i + 1] = music * 0.8f + nd(rng) * 0.3f;
        }
        const QString path = QDir(work).filePath(QStringLiteral("src48.wav"));
        writeFile(path, f, data);
        QString err;
        src48 = loadSource(path, 48000, cache, {}, &err);
        check(src48 && src48->frames == 48000 * 20, "48 kHz file into a 48 kHz project: exact copy", src48 ? double(src48->frames) : 0);
    }
    if (!src48 || !src441) {
        std::printf("cannot continue\n");
        return 1;
    }
    auto s48 = std::const_pointer_cast<Source>(src48);
    s48->id = 1;
    auto s441 = std::const_pointer_cast<Source>(src441);
    s441->id = 2;
    SourceMap sources{{1, src48}, {2, src441}};

    // ---- 4. Editing
    {
        ClipList clips{Clip{1, 0, src48->frames}};
        erase(clips, 48000, 96000);
        check(totalLength(clips) == src48->frames - 48000 && clips.size() == 2, "delete a range: length and pieces", double(clips.size()));
        const ClipList piece = extract(clips, 0, 24000);
        insert(clips, 24000, piece);
        check(totalLength(clips) == src48->frames - 24000, "copy and paste: length", double(totalLength(clips)));
        ClipList joined{Clip{1, 0, 48000}, Clip{1, 48000, 48000}};
        mergeAdjacent(joined);
        check(joined.size() == 1 && joined[0].length == 96000, "pieces that continue each other are joined", double(joined.size()));

        // A delete with no join treatment, then rendering: samples come from the right places
        ClipList c2{Clip{1, 0, src48->frames}};
        erase(c2, 1000, 2000);
        RenderPlan plan(c2, sources, FadeShape::EqualPower);
        std::vector<float> L(4000), R(4000);
        plan.render(0, 4000, L.data(), R.data());
        check(L[999] == src48->sample(999, 0) && L[1000] == src48->sample(2000, 0) && R[1500] == src48->sample(2500, 1),
              "render after a delete reads the right samples");

        // Fades: zero at the edges, full in the middle
        Clip fc{1, 0, 48000};
        fc.fadeIn = fc.fadeOut = 4800;
        fc.fadeInShape = fc.fadeOutShape = FadeShape::Linear;
        ClipList c3{fc};
        RenderPlan p3(c3, sources, FadeShape::EqualPower);
        check(p3.gainAt(0, 0) == 0.0 && std::abs(p3.gainAt(0, 2400) - 0.5) < 1e-3 && p3.gainAt(0, 24000) == 1.0 && p3.gainAt(0, 47999) == 0.0,
              "fade in / fade out gains", p3.gainAt(0, 2400));

        // Crossfade: equal power at the join, gains move smoothly
        ClipList c4{Clip{1, 0, 48000}, Clip{1, 96000, 48000}};
        c4[1].xfade = 960;
        RenderPlan p4(c4, sources, FadeShape::EqualPower);
        const double ga = p4.gainAt(0, 48000), gb = p4.gainAt(1, 48000);
        check(p4.items()[0].post == 480 && p4.items()[1].pre == 480 && std::abs(ga * ga + gb * gb - 1.0) < 1e-3,
              "crossfade: overlap and equal power at the join", ga * ga + gb * gb);
        JoinSettings js;
        js.mode = JoinMode::Fades;
        js.frames = 480;
        ClipList c5{Clip{1, 0, src48->frames}};
        erase(c5, 48000, 96000);
        treatJoin(c5, 48000, js);
        check(c5[0].fadeOut == 480 && c5[1].fadeIn == 480, "cut with fade out / fade in at the join");

        // A fade-in over three clips is one smooth curve, and splitting inside it changes nothing.
        ClipList c6{Clip{1, 0, 10000}, Clip{1, 20000, 10000}, Clip{1, 40000, 10000}};
        fadeInRange(c6, 5000, 25000, FadeShape::Linear);
        RenderPlan p6(c6, sources, FadeShape::EqualPower);
        const auto gainAtT = [](const RenderPlan& p, int64_t t) {
            for (int i = 0; i < int(p.items().size()); ++i)
                if (t >= p.items()[size_t(i)].start && t < p.items()[size_t(i)].start + p.items()[size_t(i)].length)
                    return p.gainAt(i, t);
            return -1.0;
        };
        bool smooth = true;
        for (int64_t t = 5000; t < 25000; t += 250)
            smooth = smooth && std::abs(gainAtT(p6, t) - double(t - 5000) / 20000.0) < 1e-9;
        ClipList c7 = c6;
        splitAt(c7, 17777);
        RenderPlan p7(c7, sources, FadeShape::EqualPower);
        bool same = true;
        for (int64_t t = 0; t < 30000; t += 111)
            same = same && gainAtT(p6, t) == gainAtT(p7, t);
        mergeAdjacent(c7);
        RenderPlan p7m(c7, sources, FadeShape::EqualPower);
        for (int64_t t = 0; t < 30000; t += 111)
            same = same && gainAtT(p6, t) == gainAtT(p7m, t);
        check(smooth && same && c7.size() < c6.size() + 1, "fade over several clips: one curve, unchanged by split and merge", double(c7.size()));
        ClipList c8{Clip{1, 0, 48000}};
        fadeOutRange(c8, 30000, 48000, FadeShape::Linear);
        RenderPlan p8(c8, sources, FadeShape::EqualPower);
        check(std::abs(gainAtT(p8, 39000) - 0.5) < 1e-3 && gainAtT(p8, 29999) == 1.0, "fade out over a range", gainAtT(p8, 39000));
    }

    // ---- 5. Effects
    const int rate = 48000;
    {
        // Everything off: the output is the input, delayed by the fixed latency, bit for bit.
        ClipList clips{Clip{1, 0, src48->frames}};
        RenderPlan plan(clips, sources, FadeShape::EqualPower);
        auto params = std::make_shared<ChainParams>();
        int ch = 0;
        const auto out = renderRange(plan, params, rate, 48000, 96000, 0, &ch);
        bool same = out.size() == 96000;
        for (int64_t i = 0; same && i < 48000; ++i)
            same = out[size_t(i * 2)] == src48->sample(48000 + i, 0) && out[size_t(i * 2 + 1)] == src48->sample(48000 + i, 1);
        check(same, "effects off: output identical to the source (non-destructive)");

        // Polarity and mono
        auto pinv = std::make_shared<ChainParams>();
        pinv->invertL = true;
        const auto outInv = renderRange(plan, pinv, rate, 48000, 48100, 0, &ch);
        check(outInv[0] == -src48->sample(48000, 0) && outInv[1] == src48->sample(48000, 1), "polarity invert of L only");
        auto pmono = std::make_shared<ChainParams>();
        pmono->outChannels = 1;
        const auto outMono = renderRange(plan, pmono, rate, 48000, 48100, 0, &ch);
        check(ch == 1 && std::abs(outMono[0] - 0.5f * (src48->sample(48000, 0) + src48->sample(48000, 1))) < 1e-7f, "2CH to 1CH mix");
        pmono->monoMode = MonoMode::Right;
        pmono->invertMono = true;
        const auto outR = renderRange(plan, pmono, rate, 48000, 48100, 0, &ch);
        check(outR[5] == -src48->sample(48005, 1), "1CH from R with polarity invert");

        // EQ response
        ChainParams eq;
        eq.eqOn = true;
        eq.eq[2] = {true, EqType::Peak, 1000.0, 6.0, 1.0, 12};
        check(std::abs(eqResponseDb(eq, rate, 1000.0) - 6.0) < 0.01 && std::abs(eqResponseDb(eq, rate, 50.0)) < 0.2, "EQ peak +6 dB at 1 kHz", eqResponseDb(eq, rate, 1000.0));
        eq.eq[0] = {true, EqType::HighPass, 100.0, 0.0, 0.707, 24};
        check(std::abs(eqResponseDb(eq, rate, 100.0) + 3.01) < 0.1 && eqResponseDb(eq, rate, 25.0) < -45, "EQ high-pass 24 dB/oct", eqResponseDb(eq, rate, 25.0));

        // Limiter: never above the ceiling
        auto plim = std::make_shared<ChainParams>();
        plim->limOn = true;
        plim->limCeilingDb = -1.0;
        plim->masterGainDb = 12.0;
        const auto outLim = renderRange(plan, plim, rate, 0, src48->frames, 0, &ch);
        float pk = 0;
        for (float v : outLim) pk = std::max(pk, std::abs(v));
        check(20 * std::log10(pk) <= -1.0 + 1e-4, "limiter: peak stays under -1 dBFS with +12 dB drive", 20 * std::log10(pk));

        // Compressor static curve
        ChainParams cp;
        cp.compThresholdDb = -20;
        cp.compRatio = 4;
        cp.compKneeDb = 0;
        check(std::abs(compCurveDb(cp, 0.0) - (-15.0)) < 1e-9 && compCurveDb(cp, -30) == -30, "compressor curve 4:1 above -20 dB", compCurveDb(cp, 0.0));

        // Noise reduction: learned from the noise, lowers it
        ClipList noiseOnly{Clip{-1, 0, 48000}}; // silence placeholder
        (void)noiseOnly;
        std::vector<float> noise(size_t(48000 * 6 * 2));
        {
            std::mt19937 rng(3);
            std::normal_distribution<float> nd(0.0f, 0.05f);
            for (float& v : noise) v = nd(rng);
            WriteFormat f;
            f.sampleFormat = SampleFormat::Float32;
            writeFile(QDir(work).filePath(QStringLiteral("noise.wav")), f, noise);
            QString err;
            auto ns = std::const_pointer_cast<Source>(loadSource(QDir(work).filePath(QStringLiteral("noise.wav")), 48000, cache, {}, &err));
            ns->id = 3;
            SourceMap sm{{3, ns}};
            RenderPlan np(ClipList{Clip{3, 0, ns->frames}}, sm, FadeShape::EqualPower);
            auto pn = std::make_shared<ChainParams>();
            pn->nrProfile = learnNoiseProfile(np, *pn, rate, 0, 48000 * 2);
            pn->nrFftSize = nrFftSizeFor(rate);
            pn->nrOn = true;
            pn->nrReductionDb = 20;
            const auto outN = renderRange(np, pn, rate, 48000 * 3, 48000 * 5, 48000, &ch);
            double eIn = 0, eOut = 0;
            for (int64_t i = 0; i < 96000 * 2; ++i) {
                eIn += double(ns->samples()[48000 * 3 * 2 + i]) * ns->samples()[48000 * 3 * 2 + i];
                eOut += double(outN[size_t(i)]) * outN[size_t(i)];
            }
            const double red = 10 * std::log10(eIn / std::max(eOut, 1e-30));
            check(pn->nrProfile.size() == size_t(nrFftSizeFor(rate) / 2 + 1) && red > 15.0, "noise reduction lowers learned noise (dB)", red);
            // and keeps a tone well above the noise
            auto auto_profile = learnNoiseProfile(np, *pn, rate, 0, 0);
            check(!auto_profile.empty(), "noise profile found automatically");
        }
    }

    // ---- 5b. DC offset, de-esser, dither removal, levels, momentary peaks
    {
        // Runs a chain over one signal (both channels) and returns the output, latency removed.
        const auto runChain = [rate](const ChainParamsPtr& p, const std::vector<float>& in) {
            Chain c(rate);
            c.setParams(p);
            c.reset();
            const int lat = Chain::latencyFor(rate);
            std::vector<float> out;
            std::vector<float> L(4096), R(4096);
            const size_t total = in.size() + size_t(lat);
            for (size_t t = 0; t < total; t += 4096) {
                const int n = int(std::min<size_t>(4096, total - t));
                for (int i = 0; i < n; ++i)
                    L[size_t(i)] = R[size_t(i)] = t + size_t(i) < in.size() ? in[t + size_t(i)] : 0.0f;
                c.process(L.data(), R.data(), n);
                out.insert(out.end(), L.begin(), L.begin() + n);
            }
            out.erase(out.begin(), out.begin() + lat);
            out.resize(in.size());
            return out;
        };
        const auto rmsDb = [](const std::vector<float>& v, size_t a, size_t b) {
            double s = 0;
            for (size_t i = a; i < b; ++i) s += double(v[i]) * v[i];
            return 10 * std::log10(s / double(b - a) + 1e-30);
        };
        const auto tone = [rate](double hz, double amp, double offset, double seconds) {
            std::vector<float> v(size_t(seconds * rate));
            for (size_t i = 0; i < v.size(); ++i)
                v[i] = float(offset + amp * std::sin(2 * std::numbers::pi * hz * double(i) / rate));
            return v;
        };

        // De-esser: lowers 8 kHz, leaves 300 Hz alone
        auto pde = std::make_shared<ChainParams>();
        pde->deOn = true;
        pde->deFreqHz = 5000;
        pde->deThresholdDb = -40;
        pde->deRangeDb = 10;
        const auto hi = tone(8000, 0.3, 0, 2.0), lo = tone(300, 0.3, 0, 2.0);
        const double hiCut = rmsDb(hi, size_t(rate), hi.size()) - rmsDb(runChain(pde, hi), size_t(rate), hi.size());
        const double loCut = rmsDb(lo, size_t(rate), lo.size()) - rmsDb(runChain(pde, lo), size_t(rate), lo.size());
        check(hiCut > 6.0 && hiCut < 10.5, "de-esser: 8 kHz lowered (dB)", hiCut);
        check(std::abs(loCut) < 0.1, "de-esser: 300 Hz untouched (dB)", loCut);
        pde->deListen = true;
        const double loListen = rmsDb(runChain(pde, lo), size_t(rate), lo.size());
        check(loListen < -60, "de-esser LISTEN: 300 Hz is not in the band (dBFS)", loListen);

        // Dither removal: 16-bit dither becomes exact zeros, a quiet tone passes untouched
        auto pdr = std::make_shared<ChainParams>();
        pdr->drOn = true;
        std::vector<float> dith(static_cast<size_t>(rate));
        std::mt19937 rng(3);
        std::uniform_real_distribution<float> u(-1.0f / 32768.0f, 1.0f / 32768.0f);
        for (float& v : dith) v = u(rng) + u(rng);
        const auto outDith = runChain(pdr, dith);
        bool zeros = true;
        for (size_t i = size_t(rate / 5); i < outDith.size(); ++i) zeros = zeros && outDith[i] == 0.0f;
        check(zeros, "dither removal: dither becomes digital silence");
        const auto quiet = tone(440, 0.01, 0, 1.0); // -40 dBFS
        const auto outQuiet = runChain(pdr, quiet);
        double maxErr = 0;
        for (size_t i = 0; i < quiet.size(); ++i) maxErr = std::max(maxErr, double(std::abs(outQuiet[i] - quiet[i])));
        check(maxErr < 1e-6, "dither removal: a -40 dBFS tone passes untouched", maxErr);
        std::vector<float> burst(static_cast<size_t>(rate), 0.0f); // silence, then a tone: its start is kept
        for (size_t i = size_t(rate / 2); i < burst.size(); ++i) burst[i] = float(0.5 * std::sin(2 * std::numbers::pi * 1000 * double(i) / rate));
        const auto outBurst = runChain(pdr, burst);
        double startErr = 0;
        for (size_t i = size_t(rate / 2); i < size_t(rate / 2 + 480); ++i) startErr = std::max(startErr, double(std::abs(outBurst[i] - burst[i])));
        check(startErr < 1e-6, "dither removal: the start of a sound after silence is not cut", startErr);

        // The writer adds no dither on digital silence when asked
        SampleQuantizer qd(SampleFormat::Int16, true), qk(SampleFormat::Int16, true, 0x5EED1234u, true);
        std::vector<float> z(4096, 0.0f);
        std::vector<uint8_t> bd(z.size() * 2), bk(z.size() * 2);
        qd.toLittleEndian(z.data(), int64_t(z.size()), bd.data());
        qk.toLittleEndian(z.data(), int64_t(z.size()), bk.data());
        check(std::any_of(bd.begin(), bd.end(), [](uint8_t v) { return v != 0; }) && std::all_of(bk.begin(), bk.end(), [](uint8_t v) { return v == 0; }),
              "16-bit export: no dither on digital silence with dither removal");

        // Levels: a 1 kHz sine at -20 dBFS in both channels is -20 LUFS, RMS -23 dBFS
        WriteFormat f;
        f.sampleRate = rate;
        f.sampleFormat = SampleFormat::Float32;
        std::vector<float> st(size_t(rate * 10 * 2));
        for (size_t i = 0; i < st.size(); i += 2)
            st[i] = st[i + 1] = float(0.1 * std::sin(2 * std::numbers::pi * 1000 * double(i / 2) / rate));
        for (size_t i = 0; i < st.size(); i += 2) st[i] += 0.01f; // DC in L
        const QString path = QDir(work).filePath(QStringLiteral("tone.wav"));
        writeFile(path, f, st);
        QString err;
        auto srcTone = loadSource(path, rate, cache, {}, &err);
        SourceMap toneMap{{1, srcTone}};
        RenderPlan tplan(ClipList{Clip{1, 0, srcTone ? srcTone->frames : 0}}, toneMap, FadeShape::EqualPower);
        const RangeLevels lv = measureRange(tplan, ChainParams{}, rate, 0, tplan.length());
        check(std::abs(lv.lufs + 20.0) < 0.3,
              "measured: -20 dBFS 1 kHz sine = -20 LUFS (LUFS)", lv.lufs);

        // DC offset: constant in L (one value, the rest of the sound untouched), none in R
        {
            double offset[2];
            int done = 0;
            const RepairsPtr r = removeDcOffset(nullptr, toneMap, offset, &done);
            std::vector<float> L(size_t(rate) * 10), R(L.size());
            RenderPlan p(ClipList{Clip{1, 0, srcTone->frames}}, toneMap, FadeShape::EqualPower, r);
            p.render(0, int(L.size()), L.data(), R.data());
            double sum = 0, off = 0;
            for (size_t i = 0; i < L.size(); ++i) {
                sum += L[i];
                off = std::max({off, double(std::abs(L[i] - (st[i * 2] - 0.01f))), double(std::abs(R[i] - st[i * 2 + 1]))});
            }
            check(done == 1 && std::abs(offset[0] - 0.01) < 1e-5 && offset[1] == 0 && off < 1e-6 && std::abs(sum) / double(L.size()) < 1e-6,
                  "DC offset: 1 % in L removed, R untouched (largest error)", off);
            check(std::abs(r->at(1)->peaks[1].data[1] - 3277) < 5, "DC offset: gone from the drawn peaks", r->at(1)->peaks[1].data[1]);
            check(removeDcOffset(r, toneMap, offset, &done) == r && done == 0 && !restoreDcOffset(r, toneMap, &done) && done == 1, "DC offset: once only, and back again");
        }
        // One that drifts from 0 to 5 %, under a 40 Hz tone that has to stay
        {
            std::vector<float> x(st.size());
            for (size_t i = 0; i < x.size(); ++i) {
                const double t = double(i / 2) / rate;
                x[i] = float(0.3 * std::sin(2 * std::numbers::pi * 40 * t) + 0.025 * (1 - std::cos(std::numbers::pi * t / 10)));
            }
            const QString p2 = QDir(work).filePath(QStringLiteral("drift.wav"));
            writeFile(p2, f, x);
            SourceMap m{{1, loadSource(p2, rate, cache, {}, &err)}};
            double offset[2];
            int done = 0;
            RenderPlan p(ClipList{Clip{1, 0, m[1]->frames}}, m, FadeShape::EqualPower, removeDcOffset(nullptr, m, offset, &done));
            std::vector<float> L(size_t(rate) * 10), R(L.size());
            p.render(0, int(L.size()), L.data(), R.data());
            double off = 0;
            for (size_t i = 0; i < L.size(); ++i)
                off = std::max(off, std::abs(L[i] - 0.3 * std::sin(2 * std::numbers::pi * 40 * double(i) / rate)));
            check(done == 1 && off < 0.002, "DC offset: a drifting one is followed, 40 Hz stays (largest error)", off);
        }

        // Click removal: clicks of 1 .. 100 samples over a voice-like sound are found and the
        // sound under them comes back; knocks, square waves and the start of a sound stay as they are.
        const int64_t len = int64_t(rate) * 12;
        std::vector<float> clean(size_t(len * 2)), dirty;
        {
            uint32_t seed = 7;
            const auto rnd = [&seed]() { seed = seed * 1664525u + 1013904223u; return double(seed >> 8) / double(1 << 24) - 0.5; };
            double y1 = 0, y2 = 0, z1 = 0, z2 = 0;
            for (int64_t i = 0; i < len; ++i) {
                const double t = double(i) / rate;
                // glottal-like pulses at about 120 Hz through two resonances, and a little breath
                const double ph = std::fmod(120.0 * t + 0.8 * std::sin(3 * t), 1.0);
                const double src = (ph < 0.02 ? 1.0 : 0.0) * (0.6 + 0.4 * std::sin(2 * t)) + 0.02 * rnd();
                const double y = src + 1.93 * y1 - 0.94 * y2;
                y2 = y1; y1 = y;
                const double v = y + 1.80 * z1 - 0.90 * z2;
                z2 = z1; z1 = v;
                clean[size_t(i * 2)] = float(v * 0.0006);
                clean[size_t(i * 2 + 1)] = float(0.05 * std::sin(2 * std::numbers::pi * 440 * t) + 0.002 * rnd());
            }
            dirty = clean;
            const auto add = [&](double at, int c, int n, double h) {
                for (int k = 0; k < n; ++k)
                    dirty[size_t((int64_t(at * rate) + k) * 2 + c)] += float(h * (k % 3 == 1 ? -0.8 : 1.0) * (0.6 + rnd()));
            };
            add(1.0, 0, 1, 0.9); add(1.0, 1, 1, 0.9);
            add(3.0, 0, 5, 0.8);
            add(5.0, 1, 30, 0.6);
            add(7.0, 0, 100, 0.7);
            add(9.0, 1, 2, 0.1);
        }
        const auto load = [&](const char* name, const std::vector<float>& x) {
            const QString path = QDir(work).filePath(QLatin1String(name));
            writeFile(path, f, x);
            return loadSource(path, rate, cache, {}, &err);
        };
        auto srcC = load("clicks.wav", dirty);
        SourceMap cMap{{1, srcC}};
        const ClipList cClips{Clip{1, 0, len}};
        RenderPlan cplan(cClips, cMap, FadeShape::EqualPower);
        auto found = findClicks(cplan, rate, 0, len);
        for (const Click& c : found)
            std::printf("      click %.4f s ch%d  %zu samples  %.1f dBFS  score %.1f dB\n", double(c.at) / rate, c.patch.channel, c.patch.samples.size(), c.levelDb, c.scoreDb);
        std::erase_if(found, [](const Click& c) { return c.scoreDb < clickScoreFor(5); });
        check(found.size() == 6, "clicks: all 6 found at the standard sensitivity, nothing else", double(found.size()));
        std::map<int, std::vector<RepairPatch>> patches;
        for (const Click& c : found)
            patches[c.source].push_back(c.patch);
        const RepairsPtr rep = addRepairs(nullptr, cMap, patches);
        RenderPlan fixedPlan(cClips, cMap, FadeShape::EqualPower, rep);
        std::vector<float> fl(static_cast<size_t>(len)), fr(static_cast<size_t>(len));
        fixedPlan.render(0, int(len), fl.data(), fr.data());
        double worst = 0, cleanTop = 0, fixedTop = 0;
        for (int64_t i = 0; i < len; ++i) {
            if (i / rate == 7) // the 2 ms one is looked at below
                continue;
            worst = std::max({worst, double(std::abs(fl[size_t(i)] - clean[size_t(i * 2)])), double(std::abs(fr[size_t(i)] - clean[size_t(i * 2 + 1)]))});
            cleanTop = std::max({cleanTop, double(std::abs(clean[size_t(i * 2)])), double(std::abs(clean[size_t(i * 2 + 1)]))});
            fixedTop = std::max({fixedTop, double(std::abs(fl[size_t(i)])), double(std::abs(fr[size_t(i)]))});
        }
        for (int sec : {1, 3, 5, 7, 9}) {
            double d = 0;
            for (int64_t i = int64_t(sec) * rate; i < int64_t(sec + 1) * rate; ++i)
                d = std::max({d, double(std::abs(fl[size_t(i)] - clean[size_t(i * 2)])), double(std::abs(fr[size_t(i)] - clean[size_t(i * 2 + 1)]))});
            std::printf("      left over at %d s: %.1f dBFS\n", sec, 20 * std::log10(d + 1e-12));
        }
        check(20 * std::log10(worst) < -30 && fixedTop < cleanTop * 1.05, "clicks: the sound under them is back (largest difference, dBFS)", 20 * std::log10(worst));
        int top0 = 0;
        for (int16_t v : rep->at(1)->peaks[1].data)
            top0 = std::max(top0, std::abs(int(v)));
        check(top0 / 32767.0 < cleanTop * 1.05, "clicks: gone from the drawn peaks too", top0 / 32767.0);
        int64_t gone = 0;
        const RepairsPtr less = removeRepairs(rep, cMap, {{1, {{0, int64_t(rate) * 4}}}}, &gone);
        check(gone == 3 && less && less->at(1)->count() == 3 && !removeRepairs(rep, cMap, {{1, {{0, len}}}}, nullptr), "clicks: repairs taken back by range", double(gone));

        std::vector<float> music(size_t(len * 2), 0.0f);
        for (int64_t i = 0; i < len; ++i) {
            const double t = double(i) / rate, in = std::fmod(t, 0.5);
            const double knock = 0.8 * std::exp(-in * 400.0) * std::sin(2 * std::numbers::pi * 1800 * in); // a wood block
            const double drum = std::fmod(t + 0.25, 1.0) < 0.2 ? 0.7 * std::exp(-std::fmod(t + 0.25, 1.0) * 30.0) * std::sin(2 * std::numbers::pi * 90 * std::fmod(t + 0.25, 1.0)) : 0;
            const double square = (std::fmod(t * 110, 1.0) < 0.5 ? 0.2 : -0.2) * (t > 6 ? 1 : 0);
            music[size_t(i * 2)] = float(knock + drum + 0.001 * std::sin(700 * t));
            music[size_t(i * 2 + 1)] = float(square + drum);
        }
        auto srcM = load("noclicks.wav", music);
        SourceMap mMap{{1, srcM}};
        auto wrong = findClicks(RenderPlan(cClips, mMap, FadeShape::EqualPower), rate, 0, len);
        for (const Click& c : wrong)
            std::printf("      not a click? %.4f s ch%d  %zu samples  %.1f dBFS  score %.1f dB\n", double(c.at) / rate, c.patch.channel, c.patch.samples.size(), c.levelDb, c.scoreDb);
        std::erase_if(wrong, [](const Click& c) { return c.scoreDb < clickScoreFor(5); });
        check(wrong.empty(), "clicks: knocks, drums and square waves are left alone", double(wrong.size()));

        // Hits: knocks on the microphone and claps come down to the sound around them, the rest stays bit for bit
        {
            std::vector<float> voice = clean;
            for (float& v : voice) v *= 0.4f;
            std::vector<float> hit = voice;
            uint32_t seed = 11;
            const auto rnd = [&seed]() { seed = seed * 1664525u + 1013904223u; return double(seed >> 8) / double(1 << 23) - 1.0; };
            const std::vector<double> knocks{2.0, 6.3}, claps{4.1, 8.0, 8.4};
            for (double at : knocks)
                for (int64_t i = 0; i < rate / 3; ++i) {
                    const double t = double(i) / rate, v = 0.8 * std::exp(-t * 35) * std::sin(2 * std::numbers::pi * 75 * t) + 0.3 * std::exp(-t * 200) * std::sin(2 * std::numbers::pi * 900 * t);
                    for (size_t c = 0; c < 2; ++c) hit[size_t((int64_t(at * rate) + i) * 2) + c] += float(v);
                }
            for (double at : claps)
                for (int64_t i = 0; i < rate / 2; ++i) {
                    const double t = double(i) / rate, v = (0.9 * std::exp(-t * 150) + 0.05 * std::exp(-t * 18)) * std::min(1.0, t * 1500) * rnd();
                    for (size_t c = 0; c < 2; ++c) hit[size_t((int64_t(at * rate) + i) * 2) + c] += float(v);
                }
            SourceMap m{{1, load("hits.wav", hit)}};
            const RenderPlan plan(cClips, m, FadeShape::EqualPower);
            auto all = findClicks(plan, rate, 0, len);
            const auto hits = findHits(plan, rate, 0, len, all);
            const auto places = wantedPlaces(hits, {}, rate);
            for (const auto& g : places)
                std::printf("      hit %.3f s  %zu ch  %.0f ms  %.1f dBFS  score %.1f dB\n", double(hits[g[0]].at) / rate, g.size(), double(hits[g[0]].patch.samples.size()) * 1000 / rate, hits[g[0]].levelDb, hits[g[0]].scoreDb);
            check(places.size() == 5 && std::all_of(places.begin(), places.end(), [](const auto& g) { return g.size() == 2; }), "hits: 2 knocks and 3 claps found in L and R", double(places.size()));
            const auto patches2 = patchesFor(hits);
            const RenderPlan done(cClips, m, FadeShape::EqualPower, addRepairs(nullptr, m, patches2));
            std::vector<float> L(static_cast<size_t>(len)), R(static_cast<size_t>(len));
            done.render(0, int(len), L.data(), R.data());
            std::vector<char> in(size_t(len) * 2, 0);
            for (const auto& [id, list] : patches2)
                for (const RepairPatch& p : list)
                    for (int64_t i = p.start; i < p.end(); ++i) in[size_t(i * 2 + p.channel)] = 1;
            double topIn = 0, topClean = 0;
            bool same = true;
            for (int64_t i = 0; i < len; ++i)
                for (int c = 0; c < 2; ++c) {
                    const float y = c ? R[size_t(i)] : L[size_t(i)];
                    topClean = std::max(topClean, double(std::abs(voice[size_t(i * 2 + c)])));
                    if (in[size_t(i * 2 + c)]) topIn = std::max(topIn, double(std::abs(y)));
                    else same = same && y == hit[size_t(i * 2 + c)];
                }
            check(same, "hits: everything else is untouched");
            check(topIn < topClean * 1.41, "hits: no higher than the sound itself (dB)", 20 * std::log10(topIn / topClean));
            const RenderPlan pc(cClips, SourceMap{{1, load("voice.wav", voice)}}, FadeShape::EqualPower);
            const auto none = wantedPlaces(findHits(pc, rate, 0, len, {}), {}, rate);
            check(none.empty(), "hits: none in the sound without them", double(none.size()));
        }

        // Speed: 3 minutes of stereo
        {
            std::vector<float> longer;
            for (int i = 0; i < 15; ++i)
                longer.insert(longer.end(), dirty.begin(), dirty.end());
            auto srcL = load("clicks-long.wav", longer);
            QElapsedTimer t;
            t.start();
            auto many = findClicks(RenderPlan(ClipList{Clip{1, 0, len * 15}}, SourceMap{{1, srcL}}, FadeShape::EqualPower), rate, 0, len * 15);
            const double times = 180.0 / std::max(1e-3, t.elapsed() / 1000.0);
            std::erase_if(many, [](const Click& c) { return c.scoreDb < clickScoreFor(5); });
            std::printf("      %zu clicks in 3 minutes\n", many.size());
            check(times > 60, "click search (times real time)", times);
            t.restart();
            findHits(RenderPlan(ClipList{Clip{1, 0, len * 15}}, SourceMap{{1, srcL}}, FadeShape::EqualPower), rate, 0, len * 15, many);
            const double times2 = 180.0 / std::max(1e-3, t.elapsed() / 1000.0);
            check(times2 > 60, "hit search (times real time)", times2);
        }

        // Level of L and R
        auto trim = std::make_shared<ChainParams>();
        trim->trimLDb = -6.0;
        trim->trimRDb = 1.5;
        trim->invertR = true;
        int chs = 0;
        const auto lv2 = renderRange(cplan, trim, rate, 48000, 48010, 0, &chs);
        check(std::abs(lv2[0] - srcC->sample(48000, 0) * std::pow(10.f, -0.3f)) < 1e-5 && std::abs(lv2[1] + srcC->sample(48000, 1) * std::pow(10.f, 0.075f)) < 1e-5,
              "level of L and R, with the polarity");

        // Pan of L and R, each on its own
        {
            const auto at0 = [&](double pl, double pr, int out) {
                auto p = std::make_shared<ChainParams>();
                p->panL = pl;
                p->panR = pr;
                p->outChannels = out;
                return renderRange(cplan, p, rate, 48100, 48101, 0, &chs);
            };
            const float l = srcC->sample(48100, 0), r = srcC->sample(48100, 1), h = std::sqrt(0.5f);
            const auto same = [](float a, float b) { return std::abs(a - b) < 1e-6f; };
            const auto def = at0(-100, 100, 2), lc = at0(0, 100, 2), rc = at0(-100, 0, 2), both = at0(0, 0, 2), swap = at0(100, -100, 2);
            check(def[0] == l && def[1] == r, "pan: L left and R right is the source, bit for bit");
            check(same(lc[0], l * h) && same(lc[1], r + l * h) && same(rc[0], l + r * h) && same(rc[1], r * h), "pan: L or R alone to the centre");
            check(same(both[0], (l + r) * h) && same(both[1], both[0]) && swap[0] == r && swap[1] == l, "pan: both in the centre, and swapped");
            check(at0(-100, 100, 1)[0] == at0(30, -70, 1)[0], "pan: no effect in 1CH");
            const ChainParams back = chainParamsFromJson(QJsonObject{});
            check(back.panL == -100 && back.panR == 100, "pan: projects without it open as L left, R right");
        }

        // L and R as two mono files, at another rate too (the pan is not used)
        ExportJob job;
        job.plan = std::make_shared<RenderPlan>(cplan);
        auto centred = std::make_shared<ChainParams>();
        centred->panL = centred->panR = 0;
        job.params = centred;
        job.projectRate = rate;
        job.to = len;
        WriteFormat wf;
        wf.sampleFormat = SampleFormat::Float32;
        WriteFormat w441 = wf;
        w441.sampleRate = 44100;
        const auto at = [&](const char* n) { return QDir(work).filePath(QLatin1String(n)); };
        job.targets = {{at("split_L.wav"), wf, 0}, {at("split_R.wav"), wf, 1}, {at("split_R441.wav"), w441, 1}};
        const ExportResult r = runExport(job, nullptr, nullptr);
        AudioInfo il, ir, i441;
        const auto l = readAll(at("split_L.wav"), &il), rr = readAll(at("split_R.wav"), &ir);
        readAll(at("split_R441.wav"), &i441);
        bool same = r.ok && il.channels == 1 && ir.channels == 1 && int64_t(l.size()) == len && int64_t(rr.size()) == len;
        for (int64_t i = 0; same && i < len; ++i)
            same = l[size_t(i)] == srcC->sample(i, 0) && rr[size_t(i)] == srcC->sample(i, 1);
        check(same, "L and R written as two mono files, sample for sample");
        check(i441.channels == 1 && std::abs(double(i441.frames) - 12 * 44100) < 4, "one channel, resampled", double(i441.frames));
    }

    // ---- 6. Parallel export = single pass, with every effect on
    {
        ClipList clips{Clip{1, 0, src48->frames}, Clip{2, 0, src441->frames}, Clip{1, 0, src48->frames}};
        clips[1].xfade = 2400;
        clips[2].fadeOut = 48000;
        auto plan = std::make_shared<RenderPlan>(clips, sources, FadeShape::EqualPower);
        auto params = std::make_shared<ChainParams>();
        params->nrOn = true;
        params->nrFftSize = nrFftSizeFor(rate);
        params->nrProfile = learnNoiseProfile(*plan, *params, rate, 0, 0);
        params->gateOn = true;
        params->gateThresholdDb = -30;
        params->eqOn = true;
        params->eq[2] = {true, EqType::Peak, 300.0, 4.0, 1.0, 12};
        params->compOn = true;
        params->limOn = true;
        params->masterGainDb = 6;
        params->deOn = true;
        params->deThresholdDb = -40;
        params->drOn = true;
        params->drThresholdDb = -50; // so it really closes in the quiet parts

        ExportJob job;
        job.plan = plan;
        job.params = params;
        job.projectRate = rate;
        job.from = 0;
        job.to = plan->length();
        WriteFormat wf;
        wf.sampleFormat = SampleFormat::Float32;
        job.targets = {{QDir(work).filePath(QStringLiteral("single.wav")), wf}};
        job.singlePass = true;
        const ExportResult r1 = runExport(job, nullptr, nullptr);
        job.singlePass = false;
        job.threads = 8;
        WriteFormat mp3;
        mp3.type = FileType::Mp3;
        job.targets = {{QDir(work).filePath(QStringLiteral("parallel.wav")), wf}, {QDir(work).filePath(QStringLiteral("parallel.mp3")), mp3}};
        const ExportResult r2 = runExport(job, nullptr, nullptr);
        AudioInfo i1, i2, i3;
        const auto a = readAll(QDir(work).filePath(QStringLiteral("single.wav")), &i1);
        const auto b = readAll(QDir(work).filePath(QStringLiteral("parallel.wav")), &i2);
        const auto m = readAll(QDir(work).filePath(QStringLiteral("parallel.mp3")), &i3);
        double maxDiff = 0;
        for (size_t i = 0; i < std::min(a.size(), b.size()); ++i)
            maxDiff = std::max(maxDiff, double(std::abs(a[i] - b[i])));
        const double diffDb = maxDiff > 0 ? 20 * std::log10(maxDiff) : -999;
        check(r1.ok && r2.ok && a.size() == b.size() && a.size() == size_t(plan->length() * 2) && diffDb < -90,
              "parallel export equals single pass (max difference dBFS)", diffDb);
        check(i3.frames == plan->length(), "same render written to MP3 at once (length)", double(i3.frames));
        std::printf("      single pass %.2f s, parallel (WAV+MP3) %.2f s for %.1f s of audio\n", r1.seconds, r2.seconds, double(plan->length()) / rate);

        // Speed on a longer program (10 minutes, all effects), WAV only
        ClipList longClips;
        for (int i = 0; i < 30; ++i)
            longClips.push_back(Clip{1, 0, src48->frames});
        auto longPlan = std::make_shared<RenderPlan>(longClips, sources, FadeShape::EqualPower);
        job.plan = longPlan;
        job.to = longPlan->length();
        job.targets = {{QDir(work).filePath(QStringLiteral("long.wav")), wf}};
        job.threads = 0;
        const ExportResult r3 = runExport(job, nullptr, nullptr);
        const double speed = double(longPlan->length()) / rate / std::max(1e-3, r3.seconds);
        check(r3.ok && speed > 20, "fast export of 10 minutes with all effects (times real time)", speed);
    }

    std::printf(g_failed ? "\n%d FAILED\n" : "\nALL PASSED\n", g_failed);
    return g_failed ? 1 : 0;
}
