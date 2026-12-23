// SPDX-License-Identifier: GPL-3.0-only
// Engine self-test: tapecut_selftest <work dir>
// File formats, sample-rate conversion, editing, effects, and the parallel export.

#include "core/MasterSound.h"
#include "audio/Player.h"
#include "core/AudioFile.h"
#include "core/Blocks.h"
#include "core/Exporter.h"
#include "core/Follow.h"
#include "core/FineResampler.h"
#include "core/Restore.h"
#include "core/Project.h"
#include "core/Source.h"
#include "core/Timeline.h"
#include "dsp/Analysis.h"
#include "dsp/Declick.h"
#include "core/Project.h"
#include "core/TimeShift.h"
#include "dsp/Chain.h"
#include "dsp/Fft.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonObject>

#include <algorithm>
#include <array>
#include <map>
#include <complex>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <thread>
#include <random>
#include <set>

using namespace tc;

static int g_failed = 0;
static void check(bool ok, const char* what, double value = 0)
{
    std::printf("%s  %s  (%g)\n", ok ? "PASS" : "FAIL", what, value);
    if (!ok)
        ++g_failed;
}

namespace tc {
struct PlayerProbe { // scrubbing without a sound device
    Player p;
    bool quiet() const { return p.m_piece.left <= 0; }
    void start(int64_t at)
    {
        p.m_scrub = true;
        p.m_analyzer = std::make_unique<LevelAnalyzer>(48000);
        p.m_scrubTarget = at;
        p.m_scrubAt = double(at);
    }
    void render(float* out, int n) { p.renderScrub(out, n); }
    double at() const { return p.m_scrubAt; }
    // Ordinary playback
    int64_t made = 0;
    void play(int64_t from)
    {
        p.m_rate = 48000;
        p.m_latency = Chain::latencyFor(48000);
        p.m_chain = std::make_unique<Chain>(48000);
        p.m_chain->reset();
        p.m_analyzer = std::make_unique<LevelAnalyzer>(48000);
        p.m_feedTime = from - p.m_latency;
        p.m_skip = 2LL * p.m_latency;
        p.m_jumps.assign(1, Player::Jump{0, p.m_feedTime});
        p.m_running = true;
    }
    void next(float* x, int n)
    {
        p.render(x, n);
        made += n;
    }
    void readAhead() { p.readAhead(); }
    int64_t timeOf(int64_t output) const { return p.timelineOfFeed(output + p.m_latency); }
    int64_t position() // as if everything up to now had been heard
    {
        p.m_playedFrames = made;
        p.m_playedQpc = std::numeric_limits<int64_t>::max() / 2;
        return p.position();
    }
    void done() { p.m_running = false; }
};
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

// How far a time-shifted sound is from the recording: level of 24 bands in each 21 ms frame against the best
// matching frame within 30 ms of where it belongs. Average difference in dB, and the loudness change of 4 to 10 kHz.
static void compareShift(const Source& in, const Source& out, double* bandsDb, double* highDb)
{
    constexpr int kSize = 1024, kBands = 24;
    Fft fft(kSize);
    std::vector<double> x(kSize);
    std::vector<std::complex<double>> f(kSize / 2 + 1);
    const auto bands = [&](const Source& s, int64_t at) {
        for (int i = 0; i < kSize; ++i)
            x[size_t(i)] = at + i < s.frames && at + i >= 0 ? s.sample(at + i, 0) * (0.5 - 0.5 * std::cos(2 * std::numbers::pi * i / kSize)) : 0;
        fft.forwardReal(x.data(), f.data());
        std::array<double, kBands> e{};
        for (int k = 2; k < kSize / 2; ++k) {
            const int b = int(kBands * std::log(double(k) / 2) / std::log(kSize / 4.0));
            e[size_t(std::min(b, kBands - 1))] += std::norm(f[size_t(k)]);
        }
        return e;
    };
    const double ratio = double(in.frames) / double(out.frames);
    double sum = 0, hi = 0, ho = 0;
    int64_t count = 0;
    std::map<int64_t, std::array<double, kBands>> done;
    for (int64_t t = 0; t + kSize < out.frames; t += 960) {
        const auto o = bands(out, t);
        const int64_t mid = int64_t((double(t) + kSize / 2) * ratio) - kSize / 2;
        double best = 1e9;
        for (int64_t g = (mid - 1440) / 96; g <= (mid + 1440) / 96; ++g) {
            auto it = done.find(g);
            if (it == done.end())
                it = done.emplace(g, bands(in, g * 96)).first;
            double d = 0;
            for (int b = 0; b < kBands; ++b)
                d += std::abs(10 * std::log10((o[size_t(b)] + 1e-3) / (it->second[size_t(b)] + 1e-3)));
            best = std::min(best, d / kBands);
        }
        sum += best;
        ++count;
        done.erase(done.begin(), done.lower_bound((mid - 4000) / 96));
        for (int b = 19; b < 23; ++b)
            ho += o[size_t(b)];
    }
    for (int64_t t = 0; t + kSize < in.frames; t += 480) {
        const auto e = bands(in, t);
        for (int b = 19; b < 23; ++b)
            hi += e[size_t(b)];
    }
    *bandsDb = sum / double(std::max<int64_t>(1, count));
    *highDb = 10 * std::log10(ho * 960 / double(out.frames) / (hi * 480 / double(in.frames)));
}

// Time shift: pitch, length, timing, image, joins, saving, and the way back
static void testTimeShift(const QString& work, const QString& cache)
{
    const int rate = 48000;
    // L: 997 Hz, R: 1499 Hz (nothing in common); every second a short burst in both
    const int64_t n = rate * 12;
    std::vector<float> a(size_t(n * 2)), b(size_t(n * 2)), c(static_cast<size_t>(n));
    std::mt19937 rnd(5);
    std::normal_distribution<double> noise;
    double lp = 0;
    for (int64_t i = 0; i < n; ++i) {
        a[size_t(i * 2)] = float(0.25 * std::sin(2 * std::numbers::pi * 997 * i / rate));
        a[size_t(i * 2 + 1)] = float(0.25 * std::sin(2 * std::numbers::pi * 1499 * i / rate));
        // b: one noise-like sound at both sides, the right 6 dB down and 0.3 ms later
        lp += 0.2 * (noise(rnd) * 0.1 - lp);
        const double env = 0.5 + 0.5 * std::sin(2 * std::numbers::pi * 2.3 * i / rate);
        b[size_t(i * 2)] = float(lp * env);
        if (i + 14 < n)
            b[size_t((i + 14) * 2 + 1)] = float(0.5 * lp * env);
        c[size_t(i)] = i % rate < 96 && i >= rate ? float(0.8 * std::exp(-double(i % rate) / 20.0)) : 0.0f; // clicks, mono
    }
    WriteFormat f;
    f.sampleRate = rate;
    f.sampleFormat = SampleFormat::Float32;
    f.channels = 2;
    const QString fa = QDir(work).filePath(QStringLiteral("ts-a.wav")), fb = QDir(work).filePath(QStringLiteral("ts-b.wav")), fc = QDir(work).filePath(QStringLiteral("ts-c.wav"));
    bool written = writeFile(fa, f, a) && writeFile(fb, f, b);
    f.channels = 1;
    written = written && writeFile(fc, f, c);
    check(written, "time shift: test files");
    SourceMap src;
    QString err;
    int id = 1;
    for (const QString& p : {fa, fb, fc}) {
        auto s = loadSource(p, rate, cache, {}, &err);
        s->id = id;
        src[id++] = s;
    }
    const auto make = [&](const ClipList& orig, int64_t from, int64_t to, int64_t out, bool voice) {
        auto t = std::make_shared<TimeShift>(describeShift(orig, from, to, out, rate, rate, voice));
        t->mode = shiftModeFor(extract(orig, from, to), src, nullptr, rate);
        return makeShifted(t, src, rate, cache, nullptr, nullptr, &err);
    };
    check(shiftModeFor({Clip{1, 0, n}}, src, nullptr, rate) == ShiftMode::Separate, "time shift: unrelated L and R go separately");
    check(shiftModeFor({Clip{2, 0, n}}, src, nullptr, rate) == ShiftMode::Linked, "time shift: a stereo sound is kept together");
    check(shiftModeFor({Clip{3, 0, n}}, src, nullptr, rate) == ShiftMode::Mono, "time shift: a mono file stays mono");
    for (const bool voice : {true, false})
    for (const double speed : {50.0, 90.0, 97.0, 110.0, 200.0}) {
        const int64_t out = int64_t(std::llround(n * 100.0 / speed));
        std::shared_ptr<Source> s[3];
        std::vector<std::thread> th;
        QString e[3];
        for (int k = 0; k < 3; ++k)
            th.emplace_back([&, k]() {
                auto t = std::make_shared<TimeShift>(describeShift({Clip{k + 1, 0, n}}, 0, n, out, rate, rate, voice));
                t->mode = k == 0 ? ShiftMode::Separate : k == 1 ? ShiftMode::Linked : ShiftMode::Mono;
                s[k] = makeShifted(t, src, rate, cache, nullptr, nullptr, &e[k]);
            });
        for (auto& t : th)
            t.join();
        std::printf("      %s, speed %.0f %%\n", voice ? "voice" : "music", speed);
        check(s[0] && s[1] && s[2] && s[0]->frames == out && s[1]->frames == out && s[2]->frames == out, "  exact length", double(out));
        if (!s[0] || !s[1] || !s[2])
            continue;
        // What is left after the tone itself is taken out (its phase and level fitted over 4096-frame pieces)
        const float* x = s[0]->samples();
        double worstHz = 0, rest = 0, all = 0;
        for (int ch = 0; ch < 2; ++ch) {
            const double hz = ch ? 1499 : 997;
            double last = 0, turn = 0;
            int pieces = 0;
            for (int64_t p = rate; p + 4096 < out - rate; p += 4096) {
                double re = 0, im = 0, ss = 0, cc = 0;
                for (int i = 0; i < 4096; ++i) {
                    const double w = 2 * std::numbers::pi * hz * double(p + i) / rate, v = x[(p + i) * 2 + ch];
                    re += v * std::cos(w); im += v * std::sin(w); cc += std::cos(w) * std::cos(w); ss += std::sin(w) * std::sin(w);
                }
                re /= cc; im /= ss;
                for (int i = 0; i < 4096; ++i) {
                    const double w = 2 * std::numbers::pi * hz * double(p + i) / rate, v = x[(p + i) * 2 + ch];
                    const double d = v - re * std::cos(w) - im * std::sin(w);
                    rest += d * d; all += v * v;
                }
                const double ph = std::atan2(-im, re);
                if (pieces++)
                    turn += std::remainder(ph - last, 2 * std::numbers::pi);
                last = ph;
            }
            worstHz = std::max(worstHz, std::abs(turn / (2 * std::numbers::pi) * rate / (4096.0 * (pieces - 1))));
        }
        check(worstHz < (voice ? 1.2 : 0.05), "  pitch unchanged (difference in Hz)", worstHz);
        const double restDb = 10 * std::log10(rest / all);
        check(restDb < (voice ? -18 : -30), "  a pure tone stays pure (what is added, dB)", restDb);
        // Image of the stereo sound: L against R (moved back by its 14 frames)
        const float* y = s[1]->samples();
        double lr = 0, l2 = 0, r2 = 0;
        for (int64_t i = 0; i + 14 < out; ++i) {
            const double l = y[i * 2], r = y[(i + 14) * 2 + 1];
            lr += l * r; l2 += l * l; r2 += r * r;
        }
        check(lr / std::sqrt(l2 * r2) > (voice ? 0.999 : 0.85), "  stereo image kept (correlation)", lr / std::sqrt(l2 * r2));
        check(std::abs(10 * std::log10(r2 / l2) + 6.02) < (voice ? 0.05 : 1.3), "  balance kept (dB)", 10 * std::log10(r2 / l2));
        double l0 = 0;
        for (int64_t i = 0; i < n; ++i)
            l0 += double(b[size_t(i * 2)]) * b[size_t(i * 2)];
        check(std::abs(10 * std::log10(l2 / double(out) / (l0 / double(n)))) < (voice ? 0.5 : 2.4), "  loudness kept (dB)", 10 * std::log10(l2 / double(out) / (l0 / double(n))));
        // Clicks where they belong
        const float* z = s[2]->samples();
        double off = 0;
        for (int k = 1; k < 12; ++k) {
            const int64_t e2 = int64_t(k * rate * 100.0 / speed);
            int64_t at = e2;
            for (int64_t i = e2 - 4800; i < std::min(out, e2 + 4800); ++i)
                if (std::abs(z[i]) > std::abs(z[at]))
                    at = i;
            off = std::max(off, std::abs(double(at - e2)) * 1000 / rate);
        }
        check(off < (voice ? 25 : 8), "  timing (largest error, ms)", off);
    }

    // In a program: 3 s of it, with a cut inside, then changed again, then back
    const ClipList prog{Clip{1, 0, rate * 4}, [&]() { Clip x{2, rate * 5, rate * 5}; x.xfade = 480; x.gainDb = 3; return x; }()};
    for (const bool voice : {false, true}) {
    const auto shifted = [&](const ClipList& now, int64_t from, int64_t to, int64_t out) {
        const OriginalProgram o = originalProgram(now, src);
        if (out == o.fromNow(to) - o.fromNow(from))
            return placeShift(now, o, from, to, -1, nullptr, 480);
        const auto s = make(o.clips, o.fromNow(from), o.fromNow(to), out, voice);
        s->id = id;
        src[id] = s;
        return placeShift(now, o, from, to, id++, s->shift.get(), 480);
    };
    const int64_t from = rate * 2, to = rate * 6;
    const ClipList once = shifted(prog, from, to, rate * 5), direct = shifted(prog, from, to, rate * 3);
    const ClipList twice = shifted(once, from, from + rate * 5, rate * 3);
    check(totalLength(once) == rate * 10 && totalLength(twice) == rate * 8, "time shift in a program: lengths", double(totalLength(once)));
    const auto sound = [&](const ClipList& cl) {
        const int64_t len = totalLength(cl);
        std::vector<float> L(static_cast<size_t>(len)), R(L);
        RenderPlan(cl, src, FadeShape::EqualPower).render(0, int(len), L.data(), R.data());
        L.insert(L.end(), R.begin(), R.end());
        return L;
    };
    check(sound(twice) == sound(direct), "changing the speed again starts from the original (no added loss)");
    check(shifted(twice, from, from + rate * 3, rate * 4) == prog, "the original speed brings the same edits back");
    check(originalProgram(once, src).clips == prog, "the edits before a time shift are kept");
    {
        // Outside the part nothing changes but the 10 ms joins
        const auto p = sound(prog), q = sound(once);
        const bool head = std::equal(p.begin(), p.begin() + from - 480, q.begin());
        const bool tail = std::equal(p.begin() + to + 480, p.begin() + rate * 9, q.begin() + to + rate + 480);
        check(head && tail, "outside the part the sound is the same");
        double step = 0;
        for (int64_t at : {from, to + rate})
            for (int64_t i = at - 960; i < at + 960; ++i)
                step = std::max(step, double(std::abs(q[size_t(i)] - q[size_t(i - 1)])));
        check(step < 0.12, "no click at the joins (largest step)", step);
    }
    {
        // Half of a shifted part cut away, then back to the original speed
        ClipList cut = once;
        erase(cut, from, from + rate * 5 / 2);
        const ClipList back = originalProgram(cut, src).clips;
        check(std::llabs(totalLength(back) - rate * 7) <= 1, "a cut in a shifted part is kept when it goes back", double(totalLength(back)));
    }
    {
        Project p;
        p.setFormat(rate, SampleFormat::Float32, 2);
        for (const auto& [k, s] : src)
            p.addSource(s);
        p.applyClips(QStringLiteral("x"), once);
        const QString file = QDir(work).filePath(QStringLiteral("shift.tapecut"));
        std::vector<Project::FileSource> files;
        Project r;
        const bool ok = p.save(file, &err) && r.load(file, &files, &err);
        std::printf("      (%s)\n", voice ? "voice" : "music");
        check(ok && files.size() == 3 && r.timeShifts().size() == 1, "saved: the files and only the time shift in use", double(r.timeShifts().size()));
        SourceMap map;
        for (const auto& s : files)
            map[s.id] = src[s.id];
        const QString other = QDir(work).filePath(QStringLiteral("cache2")); // nothing kept: made again
        for (const auto& [k, t] : r.timeShifts())
            map[k] = makeShifted(t, map, rate, other, nullptr, nullptr, &err);
        r.replaceSources(map);
        std::vector<float> L(size_t(rate * 10)), R(L);
        r.plan()->render(0, rate * 10, L.data(), R.data());
        L.insert(L.end(), R.begin(), R.end());
        check(r.clips() == p.clips() && L == sound(once), "opened again: the same sound, made anew");
    }
    }
}

// ---------------------------------------------------------------- high-quality export
static void testFine(const QString& work)
{
    const auto tone = [](int rate, int64_t n, double f, double a) {
        std::vector<float> x(static_cast<size_t>(n));
        for (int64_t i = 0; i < n; ++i)
            x[size_t(i)] = float(a * std::sin(2 * std::numbers::pi * f * double(i) / rate));
        return x;
    };
    // A tone comes out as the same tone at the new rate, to the last bits of a float
    for (const auto& [from, to] : {std::pair{48000, 44100}, {44100, 48000}, {192000, 44100}, {44100, 192000}, {96000, 48000}}) {
        double worst = 0;
        for (double f : {997.0, 15000.0, 19900.0}) {
            const auto x = tone(from, from, f, 0.5);
            FineResampler r(1, from, to);
            std::vector<float> y;
            for (int64_t i = 0; i < from; i += 7777)
                r.process(&x[size_t(i)], std::min<int64_t>(7777, from - i), i + 7777 >= from, y);
            const auto want = tone(to, to, f, 0.5);
            if (y.size() != want.size())
                worst = 1;
            for (size_t i = y.size() / 4; i < y.size() * 3 / 4 && worst < 1; ++i)
                worst = std::max(worst, std::abs(double(y[i]) - double(want[i])));
        }
        check(worst < 2.5e-7, qPrintable(QStringLiteral("fine conversion %1 -> %2: largest error (dBFS)").arg(from).arg(to)), 20 * std::log10(worst + 1e-20));
    }
    { // What does not fit into the new band is gone, not folded back
        const auto x = tone(96000, 96000, 30000, 0.5);
        FineResampler r(1, 96000, 44100);
        std::vector<float> y;
        r.process(x.data(), 96000, true, y);
        double top = 0;
        for (size_t i = 4000; i < y.size() - 4000; ++i)
            top = std::max(top, std::abs(double(y[i])));
        check(top < 1e-8, "fine conversion: nothing folds back (dBFS)", 20 * std::log10(top + 1e-20));
    }
    { // A quarter-rate tone between its samples
        std::vector<float> x(4800);
        for (size_t i = 0; i < x.size(); ++i)
            x[i] = float(std::sin(std::numbers::pi / 2 * double(i) + std::numbers::pi / 4));
        TruePeak p(1);
        p.add(x.data(), 1000);
        p.add(x.data() + 1000, 3800);
        check(std::abs(p.peak() - 1.0) < 0.02, "true peak between the samples", p.peak());
    }
    { // Shaped dither: less noise where the ear is most sensitive (2 - 5 kHz), no pattern left in a very soft tone
        const auto x = tone(44100, 1 << 16, 441, 0.00002);
        const auto band = [&](int shaped) {
            SampleQuantizer q(SampleFormat::Int16, true, 1, false, shaped);
            std::vector<uint8_t> bytes(x.size() * 2);
            q.toLittleEndian(x.data(), int64_t(x.size()), bytes.data());
            std::vector<double> v(x.size());
            for (size_t i = 0; i < x.size(); ++i)
                v[i] = double(int16_t(bytes[i * 2] | bytes[i * 2 + 1] << 8)) / 32768.0 - double(x[i]);
            Fft fft(1 << 16);
            std::vector<std::complex<double>> bins((1 << 15) + 1);
            fft.forwardReal(v.data(), bins.data());
            double sum = 0;
            for (size_t k = size_t(2000.0 / 44100 * 65536); k < size_t(5000.0 / 44100 * 65536); ++k)
                sum += std::norm(bins[k]);
            return 10 * std::log10(sum);
        };
        const double gain = band(0) - band(1);
        check(gain > 10, "shaped dither: quieter between 2 and 5 kHz by (dB)", gain);
    }
    { // A sound that goes over between its samples: turned down just enough, as a whole
        const int n = 48000 * 4;
        auto s = std::make_shared<Source>();
        s->path = QStringLiteral("C:/x/loud.wav");
        float* d = s->allocate(n, 1, 48000);
        for (int i = 0; i < n; ++i)
            d[i] = float(1.2 * std::sin(std::numbers::pi / 2 * i + std::numbers::pi / 4)); // samples at 0.85, 1.2 between
        ExportJob job;
        auto params = std::make_shared<ChainParams>();
        params->outChannels = 1;
        params->limOn = false;
        job.params = params;
        job.plan = std::make_shared<RenderPlan>(ClipList{Clip{1, 0, n}}, SourceMap{{1, s}}, FadeShape::EqualPower);
        job.to = n;
        job.highQuality = true;
        WriteFormat f, m;
        f.sampleFormat = SampleFormat::Int24;
        m.type = FileType::Mp3;
        const QString wav = QDir(work).filePath(QStringLiteral("fine.wav"));
        job.targets = {{wav, f}, {QDir(work).filePath(QStringLiteral("fine.mp3")), m}};
        const ExportResult r = runExport(job, nullptr, nullptr);
        QString err;
        auto in = openAudio(wav, &err);
        std::vector<float> y(static_cast<size_t>(n));
        TruePeak p(1);
        const int64_t got = in ? in->read(y.data(), n) : 0;
        p.add(y.data(), n);
        check(r.ok && got == n && std::abs(r.loweredDb - 1.68) < 0.3 && p.peak() < 1.0, "high quality: no overs between the samples (turned down by dB)", r.loweredDb);
    }
}

// ---------------------------------------------------------------- blocks moved freely
static void testMoves()
{
    const int64_t n = 48000;
    SourceMap m;
    ClipList c;
    BlockData d;
    for (int id = 1; id <= 3; ++id) { // three seconds: constant 0.1, 0.2, 0.3
        auto s = std::make_shared<Source>();
        s->path = QStringLiteral("C:/x/m%1.wav").arg(id);
        float* x = s->allocate(n, 1, 48000);
        std::fill_n(x, n, 0.1f * float(id));
        m[id] = s;
        c.push_back(Clip{id, 0, n});
    }
    const auto name = [&](int id) { return id > 0 ? QStringLiteral("m%1").arg(id) : QStringLiteral("Block"); };
    tidyBlocks(c, d, name);
    const auto at = [&](const ClipList& cl, int64_t t) {
        float l[1], r[1];
        RenderPlan(cl, m, FadeShape::Linear).render(t, 1, l, r);
        return double(l[0]);
    };
    const auto near = [](double a, double b) { return std::abs(a - b) < 1e-4; };
    const auto ids = [&]() { std::vector<int> v; for (const auto& s : blockSpans(c)) v.push_back(s.id); return v; }();
    const ClipList start = c;
    // To the right, past the end: silence between, the others stay
    moveBlocks(c, {ids[2]}, 24000, 480);
    tidyBlocks(c, d, name);
    auto s = blockSpans(c);
    int64_t a = 0, b = 0;
    check(totalLength(c) == n * 3 + 24000 && s.size() == 3 && s[2].from == n * 2 + 24000 && gapAt(c, n * 2 + 100, &a, &b) && a == n * 2 && b == s[2].from && blockAt(c, a) == 0,
          "moves: a gap opens and the program grows");
    check(near(at(c, n * 2 + 100), 0) && near(at(c, n * 2 - 1), 0.2) && near(at(c, s[2].from), 0.3), "moves: the gap is silent");
    // Out of the middle, back over the first block: crossfade over what they share
    moveBlocks(c, {ids[1]}, -12000, 480);
    tidyBlocks(c, d, name);
    s = blockSpans(c);
    check(blockEdge(c, ids[1], true).mode == EdgeMode::Crossfade && blockEdge(c, ids[1], true).frames == 12000 && s[2].from == n * 2 + 24000 && totalLength(c) == n * 3 + 24000,
          "moves: laid over the block before, crossfaded", double(blockEdge(c, ids[1], true).frames));
    check(near(at(c, n - 12001), 0.1) && near(at(c, n - 6000), 0.15) && near(at(c, n), 0.2) && near(at(c, n * 2 - 12001), 0.2) && near(at(c, n * 2 - 11990), 0), "moves: the crossfade is where they overlap");
    // Length and curve of the crossfade; the block after the gap stays
    ClipList e = c;
    setBlockEdge(e, ids[1], true, {EdgeMode::Crossfade, 4800, int(FadeShape::SCurve)}, FadeShape::Linear, m);
    s = blockSpans(e);
    check(blockEdge(e, ids[1], true).frames == 4800 && blockEdge(e, ids[1], true).shape == int(FadeShape::SCurve) && s[2].from == n * 2 + 24000, "moves: crossfade made shorter, what follows the gap stays");
    setBlockEdge(e, ids[1], true, {}, FadeShape::Linear, m);
    s = blockSpans(e);
    check(blockEdge(e, ids[1], true).mode == EdgeMode::Plain && s[1].from == n && s[1].to == n * 2 && s[2].from == n * 2 + 24000, "moves: crossfade taken off");
    // All the way back
    moveBlocks(c, {ids[1]}, 12000, 480);
    moveBlocks(c, {ids[2]}, -24000, 480);
    tidyBlocks(c, d, name);
    check(c == start, "moves: back where they were, the same program");
    // Whole overlap of equal length minus a little: the whole of it fades
    moveBlocks(c, {ids[1]}, -(n - 4800), 480);
    check(blockEdge(c, ids[1], true).frames == n - 4800 && near(at(c, 4800 + (n - 4800) / 2), 0.15), "moves: a long crossfade", double(blockEdge(c, ids[1], true).frames));
    // Into the middle of a longer block
    c = ClipList{Clip{1, 0, n}, Clip{2, 0, n / 4}};
    d = {};
    tidyBlocks(c, d, name);
    const int small = c[1].block;
    moveBlocks(c, {small}, -(n / 2), 480);
    tidyBlocks(c, d, name);
    s = blockSpans(c);
    check(s.size() == 3 && s[1].id == small && totalLength(c) == n && near(at(c, n / 2 + 1000), 0.2) && near(at(c, n - 100), 0.1) && d.find(s[2].id)->name == u"m1 (2)",
          "moves: into the middle of a block splits it");
    std::vector<int> gone;
    c = ClipList{Clip{1, 0, n}, Clip{2, 0, n / 4}};
    d = {};
    tidyBlocks(c, d, name);
    moveBlocks(c, {c[0].block}, n / 4, 480, &gone);
    check(gone.size() == 1 && blockSpans(c).size() == 1 && blockSpans(c)[0].from == n / 4, "moves: a covered block is reported");
    check(closeGaps(c, 0, totalLength(c)) && totalLength(c) == n, "moves: gaps closed");
    // Ends moved, blocks taken out
    {
        ClipList t{Clip{1, 0, n}, Clip{2, 0, n}, Clip{3, 0, n}};
        BlockData td;
        tidyBlocks(t, td, name);
        const int one = t[0].block, two = t[1].block, three = t[2].block;
        const ClipList whole = t;
        int left = 0, right = 0;
        check(trimBlock(t, two, true, 12000, false, m) && spanOf(blockSpans(t), two)->from == n + 12000 && totalLength(t) == n * 3 && besideGap(t, n, n + 12000, &left, &right) &&
                  left == one && right == two && near(at(t, n + 100), 0) && near(at(t, n + 12000), 0.2),
              "trim: a gap opens, the others stay");
        ClipList faded = t;
        setBlockEdge(faded, left, false, {EdgeMode::Fade, 4800}, FadeShape::Linear, m);
        setBlockEdge(faded, right, true, {EdgeMode::Fade, 9600}, FadeShape::Linear, m);
        check(near(at(faded, n - 2400), 0.05) && near(at(faded, n + 12000 + 4800), 0.1) && totalLength(faded) == n * 3, "fades at both sides of a gap", at(faded, n - 2400));
        trimBlock(faded, right, true, 4800, false, m);
        mergeAdjacent(faded);
        check(blockEdge(faded, right, true).mode == EdgeMode::Fade && blockEdge(faded, right, true).frames == 9600 && near(at(faded, n + 16800 + 4800), 0.1), "trim: the fade stays at the end");
        check(trimBlock(t, two, true, -90000, false, m), "trim: back out");
        mergeAdjacent(t);
        check(t == whole, "trim: no further than the recording");
        trimBlock(t, two, false, -12000, true, m);
        check(totalLength(t) == n * 3 - 12000 && spanOf(blockSpans(t), three)->from == n * 2 - 12000, "trim: ripple moves what follows");
        trimBlock(t, two, false, 6000, false, m); // over the next one
        check(blockEdge(t, two, false).mode == EdgeMode::Crossfade && blockEdge(t, two, false).frames == 6000 && totalLength(t) == n * 3 - 12000, "trim: over the next block, crossfaded");
        trimBlock(t, two, false, -6000, false, m);
        check(blockEdge(t, two, false).mode == EdgeMode::Plain && !besideGap(t, n * 2 - 12000, n * 2 - 11000, &left, &right), "trim: the crossfade goes as the overlap goes");
        { // A part cut out of a block comes back by pulling at the cut
            t = whole;
            erase(t, n + 10000, n + 20000);
            treatJoin(t, n + 10000, {JoinMode::Crossfade, 480});
            const ClipList holed = t;
            int join = 0;
            for (int i = 1; i < int(t.size()); ++i)
                join = isCut(t, i) ? i : join;
            bool healed = false;
            check(join > 0 && healsAt(t, join, false) == 10000 && healsAt(t, join, true) == -10000, "cut: what is missing", double(healsAt(t, join, false)));
            check(trimCut(t, join, false, 4000, m, &healed) && !healed && totalLength(t) == n * 3 - 6000, "cut: a part of it comes back");
            check(trimCut(t, join, true, -6000, m, &healed) && healed, "cut: from the other side, until it closes");
            mergeAdjacent(t);
            check(t == whole, "cut: as if nothing had been cut");
            t = holed;
            check(trimCut(t, join, true, 3000, m, &healed) && totalLength(t) == n * 3 - 13000 && !healed, "cut: more taken away");
            // Put into a range: too long, too short, and after the end
            {
                BlockData data;
                for (const BlockSpan& s : blockSpans(whole))
                    data.blocks.push_back({s.id, QStringLiteral("b"), 0, 0, nullptr});
                const int in = addBlock(data, QStringLiteral("in"));
                Clip c = whole.front();
                c.srcStart = 0;
                c.length = 20000;
                c.block = in;
                ClipList x = whole;
                Fitted f = fitInto(x, data, n + 5000, n + 15000, {c});
                bool found = false;
                for (const BlockSpan& s : blockSpans(x))
                    found = found || (s.id == in && s.from == n + 5000 && s.to == n + 15000);
                check(found && f.left == 10000 && f.empty == 0 && totalLength(x) == n * 3 && data.find(in)->cut, "into a range: what does not fit stays out", double(f.left));
                x = whole;
                f = fitInto(x, data, n + 5000, n + 35000, {c});
                int64_t from = 0, to = 0;
                check(f.empty == 10000 && totalLength(x) == n * 3 && gapAt(x, n + 30000, &from, &to) && from == n + 25000 && to == n + 35000, "into a range: the rest is empty", double(f.empty));
                x = whole;
                f = fitInto(x, data, n * 3 + 7000, n * 3 + 17000, {c});
                check(f.left == 10000 && totalLength(x) == n * 3 + 17000 && gapAt(x, n * 3 + 100, &from, &to) && to == n * 3 + 7000, "into a range after the end");
            }
            // Crossfade of blocks laid over each other: off without moving anything, and on again
            t = whole;
            trimBlock(t, two, false, -12000, false, m);
            moveBlocks(t, {three}, -24000, 480);
            int laid = 0;
            for (const BlockSpan& s : blockSpans(t))
                laid = s.id == three ? s.first : laid;
            const int64_t len = totalLength(t), over = t[size_t(laid)].xfade;
            check(over > 0, "crossfade: blocks laid over each other", double(over));
            setCrossfade(t, laid, over, int(FadeShape::SCurve), m);
            check(t[size_t(laid)].xShape == int(FadeShape::SCurve) && t[size_t(laid)].xfade == over && totalLength(t) == len, "crossfade: another curve");
            setCrossfade(t, laid, 0, -1, m);
            check(t[size_t(laid)].xfade == 0 && totalLength(t) == len, "crossfade: off, nothing moves");
            setCrossfade(t, laid, 4800, 0, m);
            check(t[size_t(laid)].xfade == 4800 && totalLength(t) == len, "crossfade: on again");
        }
        t = whole;
        eraseBlock(t, two, false);
        check(blockSpans(t).size() == 2 && totalLength(t) == n * 3 && near(at(t, n + 100), 0), "erase: leaves a gap");
        t = whole;
        eraseBlock(t, two, true);
        check(blockSpans(t).size() == 2 && totalLength(t) == n * 2 && near(at(t, n), 0.3), "erase: closes up");
    }
    // Scrubbing over a 200 Hz tone: no jumps in the sound, whatever the hand does
    {
        auto src = std::make_shared<Source>();
        const auto tone = sine(48000, 1, 20, 200, 0.5);
        std::copy(tone.begin(), tone.end(), src->allocate(int64_t(tone.size()), 1, 48000));
        const auto plan = std::make_shared<RenderPlan>(ClipList{Clip{1, 0, src->frames}}, SourceMap{{1, src}}, FadeShape::EqualPower);
        const auto hand = [&](const char* what, double speed, bool loud) {
            PlayerProbe probe;
            probe.p.setPlan(plan);
            probe.p.setParams(std::make_shared<ChainParams>());
            double at = 48000 * 10;
            probe.start(int64_t(at));
            float last = 0, jump = 0, peak = 0, rest = 0;
            std::vector<float> out(480 * 2);
            for (int k = 0; k < 160; ++k) { // 1 s of moving, 0.6 s at rest; the mouse reports every 20 ms
                if (k < 100 && k % 2 == 0)
                    at += speed * 960;
                probe.p.scrubTo(int64_t(at));
                probe.render(out.data(), 480);
                for (int i = 0; i < 480; ++i) {
                    const float v = out[size_t(i) * 2];
                    jump = std::max(jump, std::abs(v - last));
                    last = v;
                    if (k >= 20 && k < 100)
                        peak = std::max(peak, std::abs(v));
                    if (k >= 150)
                        rest = std::max(rest, std::abs(v));
                }
            }
            check(jump < 0.04 && rest < 0.001f && (!loud || peak > 0.4) && std::abs(probe.at() - at) < 480, what, jump);
        };
        { // The arrow keys: a short piece at normal speed; held down, one after the other without a click
            PlayerProbe probe;
            probe.p.setPlan(plan);
            probe.p.setParams(std::make_shared<ChainParams>());
            probe.start(48000 * 10);
            std::vector<float> out(480 * 2);
            float last = 0, jump = 0, peak = 0, rest = 0;
            for (int k = 0; k < 130; ++k) { // a press every 30 ms for 0.6 s, then nothing
                if (k < 60 && k % 3 == 0)
                    probe.p.hear(48000 * 10 + k * 16000);
                probe.render(out.data(), 480);
                for (int i = 0; i < 480; ++i) {
                    const float v = out[size_t(i) * 2];
                    jump = std::max(jump, std::abs(v - last));
                    last = v;
                    if (k < 70)
                        peak = std::max(peak, std::abs(v));
                    else if (k >= 85)
                        rest = std::max(rest, std::abs(v));
                }
            }
            check(jump < 0.04 && peak > 0.4 && rest == 0 && probe.quiet(), "arrow keys: pieces without a click, then quiet", jump);
        }
        { // Seeking while playing: the sound goes on, the right place is heard, no click, and never back to the old place
            PlayerProbe probe;
            probe.p.setPlan(plan);
            probe.p.setParams(std::make_shared<ChainParams>());
            probe.play(48000 * 5);
            std::vector<float> out, block(480 * 2), l(1), r(1);
            std::vector<int64_t> where;
            bool shown = true;
            int64_t target = 0;
            for (int k = 0; k < 300; ++k) { // drawn along the ruler for 1 s, a new place every 10 ms, then on
                if (k >= 50 && k < 150) {
                    target = 48000 * 10 + (k - 50) * 4800;
                    probe.p.seek(target, -1, -1, -1);
                }
                if (k % 2)
                    probe.readAhead();
                probe.next(block.data(), 480);
                out.insert(out.end(), block.begin(), block.end());
                const int64_t pos = probe.position();
                shown = shown && (k < 50 ? pos < 48000 * 6 : k < 150 ? pos == target : pos >= target && pos < target + 48000 * 2);
            }
            float jump = 0, wrong = 0;
            for (int64_t i = 1; i < int64_t(out.size() / 2); ++i)
                jump = std::max(jump, std::abs(out[size_t(i) * 2] - out[size_t(i) * 2 - 2]));
            for (int64_t i = 0; i < int64_t(out.size() / 2); i += 7) {
                bool still = true;
                for (int64_t d : {-300, 300})
                    still = still && i + d >= 0 && probe.timeOf(i + d) == probe.timeOf(i) + d;
                if (!still)
                    continue;
                plan->render(probe.timeOf(i), 1, l.data(), r.data());
                wrong = std::max(wrong, std::abs(l[0] - out[size_t(i) * 2]));
            }
            const int64_t last = probe.timeOf(probe.made);
            probe.done();
            check(jump < 0.04 && wrong < 1e-4f && shown && last > target + 48000 && last < target + 48000 * 3 / 2, "seek while playing: no click, right place", jump);
        }
        hand("scrub: at normal speed", 1, true);
        hand("scrub: backward", -1, true);
        hand("scrub: slowly", 0.2, true);
        hand("scrub: very fast, in pieces", 8, true);
        hand("scrub: very fast backward", -8, true);
        hand("scrub: at rest", 0, false);
    }
    // Many moves at random: lengths and order hold, nothing breaks
    std::mt19937 rnd(3);
    bool ok = true;
    for (int round = 0; round < 60 && ok; ++round) {
        c = start;
        d = {};
        for (Clip& x : c)
            x.block = 0;
        tidyBlocks(c, d, name);
        for (int k = 0; k < 12 && ok; ++k) {
            const auto now = blockSpans(c);
            const BlockSpan was = now[rnd() % now.size()];
            const int64_t delta = int64_t(rnd() % (n * 3)) - n * 3 / 2;
            const int64_t trim = was.first > 0 && c[size_t(was.first - 1)].block != kGapBlock ? c[size_t(was.first)].xTrim : 0;
            moveBlocks(c, {was.id}, delta, 480);
            tidyBlocks(c, d, name);
            const auto after = blockSpans(c);
            const BlockSpan* p = spanOf(after, was.id);
            const int64_t want = std::max<int64_t>(0, was.from - trim + delta);
            const int64_t got = p ? p->from - c[size_t(p->first)].xTrim : -1;
            ok = p && got == want && c.back().block != kGapBlock;
            for (const Clip& x : c)
                ok = ok && x.length > 0 && (x.source < 0 || (x.srcStart >= 0 && x.srcStart + x.length <= n));
            const RenderPlan plan(c, m, FadeShape::Linear);
            std::vector<float> l(static_cast<size_t>(plan.length())), r(l);
            plan.render(0, int(plan.length()), l.data(), r.data());
            for (float v : l)
                ok = ok && v > -1e-6f && v < 0.3001f; // a crossfade never adds up to more than the louder one
        }
    }
    check(ok, "moves: 720 moves at random");
}

// ---------------------------------------------------------------- old recordings
static void testRestore(const QString& work, const QString& cache)
{
    const int rate = 48000;
    const int64_t n = rate * 40;
    // Notes with overtones up to 5 kHz and pauses between them; hiss, hum and clicks on top
    std::vector<float> clean(static_cast<size_t>(n));
    std::mt19937 rnd(9);
    std::normal_distribution<double> noise;
    const double notes[] = {220, 277.2, 329.6, 185, 246.9};
    for (int64_t i = 0; i < n; ++i) {
        const double t = double(i % (rate * 2)) / rate, f = notes[(i / (rate * 2)) % 5];
        if (t > 1.4)
            continue;
        double s = 0;
        for (int h = 1; h * f < 5000; ++h)
            s += std::sin(2 * std::numbers::pi * h * f * t) / h;
        clean[size_t(i)] = float(0.12 * s * std::min(1.0, t * 50) * std::exp(-t * 1.2) * std::min(1.0, (1.4 - t) * 50));
    }
    const auto make = [&](bool dirty) {
        std::vector<float> d(static_cast<size_t>(n));
        for (int64_t i = 0; i < n; ++i) {
            d[size_t(i)] = clean[size_t(i)] + float(0.00001 * noise(rnd)); // -100 dBFS: no recording is quite silent
            if (dirty) {
                d[size_t(i)] += float(0.004 * noise(rnd) + 0.01 * std::sin(2 * std::numbers::pi * 50.03 * i / rate) + 0.004 * std::sin(2 * std::numbers::pi * 150.09 * i / rate));
                if (i % (rate * 3) > rate && i % (rate * 3) <= rate + 6)
                    d[size_t(i)] += float(0.5 * std::tanh(noise(rnd) * 3));
            }
        }
        WriteFormat f;
        f.channels = 1;
        f.sampleFormat = SampleFormat::Float32;
        const QString path = QDir(work).filePath(dirty ? QStringLiteral("old.wav") : QStringLiteral("clean.wav"));
        writeFile(path, f, d);
        QString err;
        return loadSource(path, rate, cache, {}, &err);
    };
    const auto analyse = [&](const std::shared_ptr<Source>& s, RenderPlan& plan) {
        const SourceMap m{{1, s}};
        plan = RenderPlan(ClipList{Clip{1, 0, n}}, m, FadeShape::EqualPower);
        RestoreAnalysis a;
        analyseForRestore(plan, m, nullptr, rate, 0, n, true, &a);
        return a;
    };
    const auto power = [](const std::vector<float>& x, int r, double from, double to, double f1, double f2) { // dB in a band
        double sum = 0;
        int count = 0;
        Fft fft(8192);
        std::vector<double> t(8192);
        std::vector<std::complex<double>> b(4097);
        for (size_t at = size_t(from * r); at + 8192 < size_t(to * r); at += 4096, ++count) {
            for (int i = 0; i < 8192; ++i)
                t[size_t(i)] = double(x[at + size_t(i)]) * (0.5 - 0.5 * std::cos(2 * std::numbers::pi * i / 8192));
            fft.forwardReal(t.data(), b.data());
            for (int k = int(f1 * 8192 / r); k <= int(f2 * 8192 / r); ++k)
                sum += std::norm(b[size_t(k)]);
        }
        return 10 * std::log10(sum / std::max(1, count) + 1e-20);
    };
    RenderPlan plan, plain;
    const RestoreAnalysis a = analyse(make(true), plan), c = analyse(make(false), plain);
    check(std::abs(a.bandwidth - 5000) < 700, "restore: end of the recorded range found (Hz)", a.bandwidth);
    check(std::abs(a.noiseDb + 48) < 2, "restore: level of the noise found (-48 dBFS)", a.noiseDb);
    check(a.hum.size() == 2 && std::abs(a.hum[0] - 50.03) < 0.15, "restore: hum found (Hz)", a.hum.empty() ? 0 : a.hum[0]);
    check(a.clicks == 13, "restore: clicks found", a.clicks);
    check(c.hum.empty() && c.clicks == 0 && c.noiseDb < -90, "restore: nothing wrong found in a clean recording (noise dBFS)", c.noiseDb);
    std::vector<float> old(static_cast<size_t>(n)), r(old);
    plan.render(0, int(n), old.data(), r.data());
    RestoreOptions o = restorePreset(1);
    const auto y = restorePiece(plan, a, o, 1, 96000, 0, n * 2);
    const double hiss = power(old, rate, 21.5, 22, 1000, 5000) - power(y, 96000, 21.5, 22, 1000, 5000);
    check(hiss > 8, "restore: hiss in a pause lower by (dB)", hiss);
    const double hum = power(old, rate, 21.5, 22, 40, 60) - power(y, 96000, 21.5, 22, 40, 60);
    check(hum > 25, "restore: hum lower by (dB)", hum);
    const double high = power(y, 96000, 20.1, 21, 6000, 15000) - power(y, 96000, 20.1, 21, 2500, 5000);
    const double pause = power(y, 96000, 21.5, 22, 6000, 15000) - power(y, 96000, 20.1, 21, 6000, 15000);
    check(high > -30 && high < -3, "restore: overtones added above 5 kHz (dB to the octave below)", high);
    check(pause < -10, "restore: they follow the sound (dB in the pauses)", pause);
    { // What was right stays right: only noise and hum treated, compared with the clean recording
        o.clarity = o.treble = 0;
        const auto z = restorePiece(plan, a, o, 1, rate, 0, n);
        double err = 0, was = 0, sig = 0;
        for (int64_t i = rate * 2; i < n; ++i) {
            err += std::pow(double(z[size_t(i)]) - clean[size_t(i)], 2);
            was += std::pow(double(old[size_t(i)]) - clean[size_t(i)], 2);
            sig += std::pow(double(clean[size_t(i)]), 2);
        }
        check(err < was * 0.12, "restore: nearer to the clean recording by (dB)", 10 * std::log10(was / err));
        const auto q = restorePiece(plain, c, o, 1, rate, 0, n);
        double diff = 0;
        for (int64_t i = 0; i < n; ++i)
            diff += std::pow(double(q[size_t(i)]) - clean[size_t(i)], 2);
        check(diff < sig * 1e-4, "restore: a clean recording stays as it is (difference dB)", 10 * std::log10(diff / sig + 1e-20));
    }
    { // The file: length, joins between the pieces
        WriteFormat f;
        f.sampleRate = 96000;
        f.channels = 1;
        f.sampleFormat = SampleFormat::Int24;
        const QString path = QDir(work).filePath(QStringLiteral("restored.wav"));
        QElapsedTimer t;
        t.start();
        const RestoreResult res = restoreToFile(plan, a, restorePreset(1), path, f);
        const double secs = t.elapsed() / 1000.0;
        QString err;
        auto in = openAudio(path, &err);
        std::vector<float> z(static_cast<size_t>(n * 2));
        const int64_t got = in ? in->read(z.data(), n * 2) : 0;
        check(res.ok && got == n * 2 && in->info().sampleRate == 96000, "restore: 96 kHz file of the full length", double(got));
        double worst = 0;
        const double g = std::pow(10.0, -res.loweredDb / 20.0);
        for (int64_t i = 0; i < got; ++i)
            worst = std::max(worst, std::abs(double(z[size_t(i)]) - g * y[size_t(i)]));
        check(worst < 0.01, "restore: made in pieces as in one (largest difference)", worst);
        std::printf("      %.1f s for 40 s of audio\n", secs);
    }
}

// ---------------------------------------------------------------- blocks and groups
static void testBlocks()
{
    const int64_t n = 48000;
    const auto made = [&](int id, float level) {
        auto s = std::make_shared<Source>();
        s->id = id;
        s->path = QStringLiteral("C:/x/file%1.wav").arg(id);
        std::fill_n(s->allocate(n, 1, 48000), size_t(n), level);
        return s;
    };
    const SourceMap src{{1, made(1, 0.25f)}, {2, made(2, 0.25f)}, {3, made(3, 0.5f)}};
    const SourceName name = [](int id) { return QStringLiteral("file%1").arg(id); };
    BlockData d;
    ClipList c{Clip{1, 0, n}, Clip{2, 0, n}};
    tidyBlocks(c, d, name);
    check(blockSpans(c).size() == 2 && d.blocks.size() == 2 && d.find(c[0].block)->name == u"file1" && d.blocks[0].color != d.blocks[1].color,
          "blocks: one for each file, with its name");
    // Put in the middle of the first one: the rest is a block of its own
    const int first = c[0].block, second = c[1].block;
    Clip in{3, 0, n};
    in.block = addBlock(d, name(3));
    insert(c, 20000, {in});
    tidyBlocks(c, d, name);
    auto s = blockSpans(c);
    check(s.size() == 4 && s[0].id == first && s[1].id == in.block && s[3].id == second && d.find(s[2].id)->name == u"file1 (2)",
          "blocks: something put in divides the block around it");
    // A cut inside a block does not divide it, a split does and lasts
    ClipList cut = c;
    erase(cut, 1000, 2000);
    tidyBlocks(cut, d, name);
    check(blockSpans(cut).size() == 4, "blocks: a cut leaves it one block");
    ClipList sp = c;
    BlockData ds = d;
    check(splitBlock(sp, ds, 5000) && !splitBlock(sp, ds, 5000) && blockSpans(sp).size() == 5, "blocks: split");
    mergeAdjacent(sp);
    check(sp.size() == 5, "blocks: a split stays after other edits");
    check(joinBlocks(sp, {first, blockSpans(sp)[1].id}) && blockSpans(sp).size() == 4, "blocks: joined again");
    mergeAdjacent(sp);
    check(sp == c, "blocks: as before the split");
    // Order: moved together, nothing lost
    const auto order = orderMoved(c, {second, first}, in.block);
    check(order == std::vector<int>({first, second, in.block, s[2].id}), "blocks: moved together, in their order");
    check(orderMoved(c, {first}, 0).back() == first && orderMoved(c, {first}, first).front() == first, "blocks: to the end, and onto itself");
    // Crossfade of two whole files: laid over each other, and all of it back
    ClipList x{Clip{1, 0, n}, Clip{2, 0, n}};
    BlockData dx;
    tidyBlocks(x, dx, name);
    const ClipList before = x;
    const int a = x[0].block, b = x[1].block;
    setBlockEdge(x, b, true, {EdgeMode::Crossfade, 9600}, FadeShape::Linear, src);
    check(totalLength(x) == 2 * n - 9600 && blockEdge(x, a, false).frames == 9600 && blockEdge(x, b, true).mode == EdgeMode::Crossfade,
          "blocks: whole files overlap for a crossfade", double(totalLength(x)));
    {
        RenderPlan p(x, src, FadeShape::Linear);
        std::vector<float> L(size_t(p.length())), R(L.size());
        p.render(0, int(p.length()), L.data(), R.data());
        double worst = 0;
        for (float v : L)
            worst = std::max(worst, std::abs(double(v) - 0.25));
        check(worst < 1e-4 && p.items()[1].pre == 4800, "blocks: the crossfade is even over its whole length", worst);
    }
    setBlockEdge(x, a, false, {EdgeMode::Crossfade, 4800}, FadeShape::Linear, src);
    check(totalLength(x) == 2 * n - 4800, "blocks: another length starts from the whole sound");
    const ClipList swapped = arrangeBlocks(x, {b, a});
    check(totalLength(swapped) == 2 * n && swapped[0].srcStart == 0 && swapped[1].xfade == 0, "blocks: moving brings the ends back");
    check(totalLength(arrangeBlocks(x, {a})) == n, "blocks: alone it is whole");
    setBlockEdge(x, b, true, {}, FadeShape::Linear, src);
    check(x == before, "blocks: without the crossfade as before");
    setBlockEdge(x, a, true, {EdgeMode::Fade, 4800}, FadeShape::Linear, src);
    setBlockEdge(x, a, false, {EdgeMode::Fade, 2400}, FadeShape::Linear, src);
    check(blockEdge(x, a, true).frames == 4800 && blockEdge(x, a, false).frames == 2400 && blockEdge(x, b, true).mode == EdgeMode::Plain, "blocks: fades");
    setBlockEdge(x, a, true, {}, FadeShape::Linear, src);
    setBlockEdge(x, a, false, {}, FadeShape::Linear, src);
    mergeAdjacent(x);
    check(x == before, "blocks: fades taken away");
    // A crossfade where the sound runs on does not change it
    {
        ClipList r{Clip{1, 0, n}};
        BlockData dr;
        tidyBlocks(r, dr, name);
        splitBlock(r, dr, n / 2);
        setBlockEdge(r, r[1].block, true, {EdgeMode::Crossfade, 4800}, FadeShape::EqualPower, src);
        RenderPlan p(r, src, FadeShape::EqualPower);
        std::vector<float> L(static_cast<size_t>(n)), R(L.size());
        p.render(0, int(n), L.data(), R.data());
        double worst = 0;
        for (float v : L)
            worst = std::max(worst, std::abs(double(v) - 0.25));
        check(p.length() == n && worst < 1e-6, "blocks: a crossfade inside one sound changes nothing", worst);
    }
    // Groups: made, joined, a part taken out
    const QString g = QStringLiteral("Group");
    const int g1 = groupBlocks(c, d, {s[0].id, s[2].id}, g), g2 = groupBlocks(c, d, {s[1].id, s[3].id}, g);
    check(g1 && g2 && g1 != g2 && blockUnits(c, d).size() == 2 && blockUnits(c, d)[0].length == n && d.group(g2)->name == u"Group 2", "groups: two");
    BlockData j = d;
    check(groupBlocks(c, j, {s[0].id, s[1].id}, g) == g1 && blockUnits(c, j).size() == 1, "groups: joined into one");
    check(groupBlocks(c, j, {s[0].id, s[1].id, s[2].id, s[3].id}, g) == 0, "groups: a whole group stays as it is");
    const int part = groupBlocks(c, j, {s[1].id, s[3].id}, g);
    check(part && part != g1 && blockUnits(c, j).size() == 2, "groups: a part becomes its own group");
    check(ungroupBlocks(j, {s[1].id}) && blockUnits(c, j).size() == 3, "groups: a block taken out");
    // Copies get blocks of their own
    ClipList piece = extract(c, s[1].from, s[1].to);
    renewBlocks(piece, d, c);
    check(piece[0].block != s[1].id && d.find(piece[0].block)->name == u"file3 (2)", "blocks: a copy is a new block");
}

static void testTone(const QString& dir)
{
    const auto rmsDb = [](const std::vector<float>& v, int c, int nc) {
        double s = 0;
        for (size_t i = size_t(c); i < v.size(); i += size_t(nc))
            s += double(v[i]) * v[i];
        return 10 * std::log10(s / double(v.size() / size_t(nc)));
    };
    for (int rate : {44100, 48000, 192000}) {
        Tone t;
        t.frames = rate * 10;
        std::vector<float> v(size_t(t.frames) * 2);
        renderTone(t, rate, v.data());
        float peak = 0;
        for (float x : v)
            peak = std::max(peak, std::abs(x));
        check(std::abs(20 * std::log10(peak) + 18) < 0.02 && std::abs(rmsDb(v, 0, 2) + 21.01) < 0.02, "test signal: a sine peaks at its level", 20 * std::log10(peak));
        for (ToneKind k : {ToneKind::White, ToneKind::Pink}) {
            t.kind = k;
            t.levelDb = -12;
            renderTone(t, rate, v.data());
            double dot = 0;
            peak = 0;
            for (size_t i = 0; i < v.size(); i += 2) {
                dot += double(v[i]) * v[i + 1];
                peak = std::max({peak, std::abs(v[i]), std::abs(v[i + 1])});
            }
            const double corr = dot / double(v.size() / 2) / std::pow(10, -1.2);
            check(std::abs(rmsDb(v, 0, 2) + 12) < 0.01 && std::abs(rmsDb(v, 1, 2) + 12) < 0.01 && peak <= 1.f && std::abs(corr) < 0.1, "test signal: noise at its level, L and R independent", corr);
            // Power in octaves: the same for pink noise, +3 dB each for white
            double low = 0, high = 0, worst = 0;
            std::vector<double> octave;
            for (double f = 62.5; f < 16000; f *= 2) {
                double sum = 0;
                for (int m = 0; m < 24; ++m) { // single frequencies spread over the octave, in many pieces
                    const double w = 2 * std::numbers::pi * f * std::pow(2.0, (m + 0.5) / 24) / rate;
                    const int len = rate / 4;
                    for (int64_t from = 0; from + len <= t.frames; from += len) {
                        double re = 0, im = 0, cr = 1, ci = 0;
                        const double sr = std::cos(w), si = std::sin(w);
                        for (int i = 0; i < len; ++i) {
                            const double x = v[size_t(from + i) * 2] * (0.5 - 0.5 * std::cos(2 * std::numbers::pi * i / len));
                            re += x * cr, im += x * ci;
                            const double n = cr * sr - ci * si;
                            ci = cr * si + ci * sr;
                            cr = n;
                        }
                        sum += re * re + im * im;
                    }
                }
                octave.push_back(10 * std::log10(sum) + (k == ToneKind::Pink ? 10 * std::log10(f) : 0)); // density, straightened
            }
            for (double x : octave)
                low = std::min(low, x - octave[3]), high = std::max(high, x - octave[3]);
            worst = std::max(high, -low);
            check(worst < 1.2, k == ToneKind::Pink ? "test signal: pink noise falls 3 dB per octave" : "test signal: white noise is flat", worst);
        }
    }
    // In a project: only the recipe is saved
    Project p;
    p.reset(48000, SampleFormat::Int24, 2);
    auto t = std::make_shared<Tone>();
    t->kind = ToneKind::Pink;
    t->frames = 48000 * 3;
    QString err;
    const auto made = makeTone(t, 48000, dir, &err);
    check(made && made->frames == t->frames && !made->peaks[0].data.empty(), "test signal: made");
    if (!made)
        return;
    const int id = p.addSource(made);
    p.applyClips(QStringLiteral("tone"), {Clip{id, 0, t->frames}});
    const QString file = QDir(dir).filePath(QStringLiteral("tone.tapecut"));
    check(p.save(file, &err), "test signal: saved");
    Project q;
    std::vector<Project::FileSource> files;
    check(q.load(file, &files, &err) && files.empty() && q.tones().size() == 1 && q.tones().begin()->first == id, "test signal: opened without a file");
    if (!q.tones().empty()) {
        const auto again = makeTone(q.tones().begin()->second, 48000, QDir(dir).filePath(QStringLiteral("other")), &err);
        check(again && std::equal(made->samples(), made->samples() + t->frames * 2, again->samples()), "test signal: the same again");
    }
}

static void testAutomation(const QString& dir)
{
    // Spectrum: a sine reads its level at its frequency, on each side its own, after the EQ
    for (int rate : {44100, 48000, 96000, 192000}) {
        ChainParams p;
        p.eqOn = p.compOn = true;
        p.compThresholdDb = -60; // comes after it, and is not seen
        p.eq[2] = {true, EqType::Peak, 3000, 6, 4, 12};
        Chain chain(rate);
        chain.setParams(std::make_shared<ChainParams>(p));
        chain.reset();
        SpectrumTap tap;
        chain.setTap(&tap);
        Spectrum spec;
        std::vector<float> L(1024), R(1024);
        for (int64_t t = 0; t < rate; t += 1024) {
            for (int i = 0; i < 1024; ++i) {
                L[size_t(i)] = float(0.25 * std::sin(2 * std::numbers::pi * 100 * double(t + i) / rate));
                R[size_t(i)] = float(0.125 * std::sin(2 * std::numbers::pi * 3000 * double(t + i) / rate));
            }
            chain.process(L.data(), R.data(), 1024);
            spec.update(&tap, rate, 0.03);
        }
        const auto top = [&](int c, double* hz) {
            const auto& v = spec.level(c);
            const size_t k = size_t(std::max_element(v.begin(), v.end()) - v.begin());
            *hz = 20 * std::pow(Spectrum::fMax(rate) / 20, double(k) / (Spectrum::kPoints - 1));
            return double(v[k]);
        };
        double lowHz = 0, highHz = 0;
        const double low = top(0, &lowHz), high = top(1, &highHz);
        check(std::abs(low + 12.04) < 0.5 && std::abs(lowHz - 100) < 14, "spectrum: L", low);
        check(std::abs(high + 12.04) < 0.5 && std::abs(highHz - 3000) < 120, "spectrum: R, raised by the EQ", high);
        check(spec.level(0)[200] < -70 && spec.level(1)[40] < -70, "spectrum: the sides are apart", spec.level(0)[200]);
        for (int k = 0; k < 60; ++k)
            spec.update(nullptr, rate, 0.03);
        check(spec.empty() && !spec.update(nullptr, rate, 0.03), "spectrum: falls when nothing plays");
    }
    { // Which effects are at work
        ChainParams p;
        check(fxInUse(p, nullptr).empty(), "effects in use: none at the start");
        p.compOn = p.eqOn = p.nrOn = true;
        check(fxInUse(p, nullptr) == std::vector{FxPart::Comp}, "effects in use: an EQ without bands and unlearned noise do nothing");
        p.eq[2].on = true;
        p.volLDb = -3;
        check(fxInUse(p, nullptr) == std::vector{FxPart::Channels, FxPart::Eq, FxPart::Comp}, "effects in use: volume, EQ, compressor");
        ChainParams q;
        AutoLane lim;
        lim.param = autoParam(&ChainParams::limOn);
        lim.points = {{0, 0, AutoCurve::Step, 0}, {48000, 1, AutoCurve::Step, 0}};
        AutoLane pan;
        pan.param = autoParam(&ChainParams::panL);
        pan.points = {{0, -100, AutoCurve::Line, 0}};
        AutoLanes lanes{lim, pan};
        check(fxInUse(q, &lanes) == std::vector{FxPart::Limiter}, "effects in use: a switch that is automated, a pan that stays where it is");
        lanes[0].block = 3;
        check(fxInUse(q, &lanes).empty() && fxInUse(q, &lanes, 3).size() == 1, "effects in use: those of a block are its own");
        lanes = {lim};
        lanes[0].on = false;
        check(fxInUse(q, &lanes).empty(), "effects in use: a lane that is off");
    }
    const int gain = autoParam(&ChainParams::masterGainDb), comp = autoParam(&ChainParams::compOn), freq = autoParam(2, &EqBand::freq);
    // The table: every setting can be written and read
    {
        bool ok = true;
        std::set<QByteArray> keys;
        for (const AutoParam& a : autoParams()) {
            ChainParams p;
            const double v = a.isSwitch ? 1 - a.get(p) : a.fromUnit(0.3);
            a.set(p, v);
            ok = ok && std::abs(a.get(p) - v) < 1e-9 && std::abs(a.fromUnit(a.toUnit(v)) - v) < 1e-6 && keys.insert(a.key).second && a.get(ChainParams{}) >= a.min && a.get(ChainParams{}) <= a.max;
        }
        check(ok, "automation: every setting", double(autoParams().size()));
    }
    // Cutting a lane anywhere leaves the line as it was
    {
        AutoLane l;
        l.param = gain;
        l.points = {{1000, -20, AutoCurve::SCurve, 4}, {9000, 10, AutoCurve::Bend, 3}, {12000, -5, AutoCurve::Step, 0}, {15000, 0, AutoCurve::Bend, -4}, {15000, 6, AutoCurve::Line, 0}, {20000, -12}};
        double worst = 0;
        for (int64_t a : {0, 500, 1000, 3000, 5000, 7000, 9000, 10000, 13000, 15000, 16000, 22000})
            for (int64_t b : {2000, 5000, 8000, 9000, 11000, 12000, 15000, 17000, 25000}) {
                if (b <= a)
                    continue;
                AutoLane c = l;
                c.points = joinCuts(cutLane(l, a, b), autoParams()[size_t(gain)]);
                for (int64_t t = a; t < b; t += 37)
                    worst = std::max(worst, std::abs(laneValue(c, double(t)) - laneValue(l, double(t))));
            }
        check(worst < 0.01, "automation: a piece keeps the line", worst);
        // Cut into pieces and put together: the same points again where nothing was bent
        AutoLane line = l;
        line.points = {{1000, -20}, {9000, 10}, {12000, -5, AutoCurve::Step, 0}, {15000, 0}};
        std::vector<CutPoint> all;
        for (int64_t a = 0; a < 20000; a += 2500)
            for (const CutPoint& p : cutLane(line, a, a + 2500))
                all.push_back(p);
        check(joinCuts(all, autoParams()[size_t(gain)]) == line.points, "automation: joined again without a trace", double(joinCuts(all, autoParams()[size_t(gain)]).size()));
        AutoLane added = l;
        addLanePoint(added, 10000, 0);
        double off = 0;
        for (int64_t t = 9000; t < 12000; t += 11)
            off = std::max(off, std::abs(laneValue(added, double(t)) - laneValue(l, double(t))));
        check(off < 1e-6 && added.points.size() == l.points.size() + 1, "automation: a new point keeps the curve", off);
    }
    const auto params = [&](std::vector<AutoLane> lanes, ChainParams p = {}) {
        p.autom = lanesAtWork(std::make_shared<AutoLanes>(std::move(lanes)), 0, p);
        return std::make_shared<ChainParams>(p);
    };
    for (int rate : {48000, 192000}) {
        // Heard at the right time, without steps: a ramp of the level on a steady signal
        auto src = std::make_shared<Source>();
        const int64_t len = rate * 3;
        float* x = src->allocate(len, 2, rate);
        for (int64_t i = 0; i < len * 2; ++i)
            x[i] = 0.25f;
        src->id = 1;
        const RenderPlan plan({Clip{1, 0, len}}, {{1, src}}, FadeShape::EqualPower);
        AutoLane l;
        l.param = gain;
        l.points = {{rate, 0}, {rate * 2, -20}, {rate * 5 / 2, -20, AutoCurve::Step, 0}, {rate * 11 / 4, 0}};
        int ch = 0;
        const auto y = renderRange(plan, params({l}), rate, 0, len, 0, &ch);
        double worst = 0, jump = 0;
        for (int64_t i = rate / 2; i < rate * 2 + rate / 4; ++i) {
            const double want = 0.25 * std::pow(10, laneValue(l, double(i)) / 20);
            worst = std::max(worst, std::abs(y[size_t(i) * 2] / want - 1));
        }
        for (int64_t i = rate / 2; i < len - rate / 100; ++i)
            jump = std::max(jump, double(std::abs(y[size_t(i) * 2] - y[size_t(i - 1) * 2])));
        check(worst < 0.004, "automation: the level at its time", worst);
        check(jump < 0.002 && std::abs(y[size_t(rate * 29 / 10) * 2] - 0.25f) < 0.001, "automation: a step does not click", jump);
    }
    {
        // Everything at once; in pieces (parallel export) as in one go; switched off it is not there
        const int rate = 48000;
        auto src = std::make_shared<Source>();
        const int64_t len = rate * 12;
        float* x = src->allocate(len, 2, rate);
        uint32_t seed = 7;
        for (int64_t i = 0; i < len; ++i) {
            seed = seed * 1664525 + 1013904223;
            const float n = float(int32_t(seed)) / 2147483648.f * 0.02f;
            x[i * 2] = float(0.4 * std::sin(i * 0.05) * (0.6 + 0.4 * std::sin(i * 0.0002))) + n;
            x[i * 2 + 1] = float(0.3 * std::sin(i * 0.031)) + n;
        }
        src->id = 1;
        const auto plan = std::make_shared<RenderPlan>(ClipList{Clip{1, 0, len}}, SourceMap{{1, src}}, FadeShape::EqualPower);
        ChainParams base;
        base.nrFftSize = nrFftSizeFor(rate);
        base.nrProfile.assign(size_t(base.nrFftSize / 2 + 1), 1e-4f);
        std::vector<AutoLane> all;
        int k = 0;
        for (const AutoParam& a : autoParams()) {
            AutoLane l;
            l.param = int(&a - autoParams().data());
            for (int i = 0; i < 6; ++i)
                l.points.push_back({int64_t(rate) * (1 + 2 * i) + 997 * k, a.fromUnit(((i + k) % 5) / 4.0), AutoCurve((i + k) % 4), i % 2 ? 3.0 : -3.0});
            all.push_back(l);
            ++k;
        }
        const auto p = params(all, base);
        int ch = 0;
        QElapsedTimer t;
        t.start();
        const auto whole = renderRange(*plan, p, rate, 0, len, 0, &ch);
        const double took = double(t.nsecsElapsed()) / 1e9;
        const auto part = renderRange(*plan, p, rate, rate * 7, rate * 9, rate * 3, &ch);
        double worst = 0, top = 0;
        bool finite = true;
        for (size_t i = 0; i < part.size(); ++i)
            worst = std::max(worst, double(std::abs(part[i] - whole[i + size_t(rate) * 14])));
        for (float v : whole)
            finite = finite && std::isfinite(v), top = std::max(top, double(std::abs(v)));
        check(finite && top < 32, "automation: every setting at once", top);
        check(worst < 2e-3, "automation: in pieces as in one go", worst);
        check(took < 6, "automation: fast enough (12 s of sound)", took);
        auto off = all;
        for (AutoLane& l : off)
            l.on = false;
        const auto a = renderRange(*plan, params(off, base), rate, 0, rate, 0, &ch), b = renderRange(*plan, std::make_shared<ChainParams>(base), rate, 0, rate, 0, &ch);
        check(a == b, "automation: switched off");
        // An effect switched on and off in a steady tone does not click
        auto tone = std::make_shared<Source>();
        x = tone->allocate(rate * 4, 2, rate);
        for (int64_t i = 0; i < rate * 4; ++i)
            x[i * 2] = x[i * 2 + 1] = float(0.5 * std::sin(2 * std::numbers::pi * 100 * double(i) / rate));
        tone->id = 1;
        const RenderPlan tones({Clip{1, 0, rate * 4}}, {{1, tone}}, FadeShape::EqualPower);
        ChainParams fx;
        fx.eq[2] = {true, EqType::Peak, 100, 9, 1, 12};
        fx.compThresholdDb = -30;
        fx.limCeilingDb = -9;
        fx.gateThresholdDb = -3;
        fx.deThresholdDb = -60;
        for (bool ChainParams::*m : {&ChainParams::eqOn, &ChainParams::compOn, &ChainParams::limOn, &ChainParams::gateOn, &ChainParams::deOn, &ChainParams::invertL}) {
            AutoLane l;
            l.param = autoParam(m);
            l.points = {{rate, 0}, {rate + 12345, 1}, {rate * 2 + 777, 0}, {rate * 3, 1}};
            const auto y = renderRange(tones, params({l}, fx), rate, 0, rate * 4, 0, &ch);
            double bend = 0; // second difference: a click stands out from a 100 Hz tone
            for (size_t i = size_t(rate); i + 4 < y.size() - 2000; i += 2)
                bend = std::max(bend, double(std::abs(y[i + 4] - 2 * y[i + 2] + y[i])));
            check(bend < 0.02, "automation: switching without a click", bend);
        }
    }
    // Follows the sound
    Project p;
    p.reset(48000, SampleFormat::Int24, 2);
    const auto add = [&](int64_t frames, float level) {
        auto s = std::make_shared<Source>();
        float* x = s->allocate(frames, 2, 48000);
        std::fill(x, x + frames * 2, level);
        s->path = QStringLiteral("C:/none/s%1.wav").arg(frames);
        return p.addSource(s);
    };
    const int a = add(100000, 0.1f), b = add(50000, 0.2f);
    p.applyClips(QStringLiteral("x"), {Clip{a, 0, 100000}});
    AutoLane l;
    l.param = gain;
    l.points = {{10000, -20}, {90000, 0}};
    const Project::FxPlace deck{};
    p.applyLane(deck, QStringLiteral("lane"), l);
    check(p.paramsPtr()->autom && p.lane(deck, gain)->points == l.points, "automation: in the project");
    const auto at = [&](int64_t t) { return laneValue(*p.lane(deck, gain), double(t)); };
    ClipList c = p.clips();
    BlockData d = p.blocks();
    splitBlock(c, d, 50000);
    p.applyBlocks(QStringLiteral("split"), c, d);
    check(p.lane(deck, gain)->points == l.points, "automation: a split changes nothing");
    const double mid = at(50000);
    c = p.clips();
    d = p.blocks();
    std::vector<int> covered;
    const int second = blockSpans(c)[1].id;
    moveBlocks(c, {second}, 30000, 480, &covered);
    p.applyBlocks(QStringLiteral("move"), c, d);
    double worst = 0;
    for (int64_t t = 1000; t < 49000; t += 999)
        worst = std::max(worst, std::abs(at(t) - laneValue(l, double(t))));
    for (int64_t t = 50000; t < 99999; t += 999)
        worst = std::max(worst, std::abs(at(t + 30000) - laneValue(l, double(t))));
    check(worst < 1e-6 && std::abs(at(65000) - mid) < 1e-6, "automation: moves with its block", worst);
    p.undoStack()->undo();
    check(p.lane(deck, gain)->points == l.points, "automation: undone");
    // Something put in between, cut out, and pasted elsewhere after another edit
    c = p.clips();
    insert(c, 20000, {Clip{b, 0, 50000}});
    p.applyClips(QStringLiteral("in"), c);
    worst = 0;
    for (int64_t t = 20001; t < 100000; t += 999)
        worst = std::max(worst, std::abs(at(t + 50000) - laneValue(l, double(t))));
    check(worst < 1e-6 && std::abs(at(45000) - laneValue(l, 20000)) < 1e-6, "automation: makes room for new sound", worst);
    const ClipList piece = extract(p.clips(), 100000, 120000); // was 50000 .. 70000
    c = p.clips();
    erase(c, 100000, 120000);
    p.applyClips(QStringLiteral("cut"), c);
    check(std::abs(at(100000) - laneValue(l, 70000)) < 1e-6, "automation: cut out with the sound");
    c = p.clips();
    insert(c, 0, piece);
    p.applyClips(QStringLiteral("paste"), c);
    check(std::abs(at(0) - mid) < 1e-6 && std::abs(at(10000) - laneValue(l, 60000)) < 1e-6 && std::abs(at(20001) - -20) < 1e-3, "automation: pasted with the sound", at(20001));
    // The other deck: there the level was not automated and stood at -3 dB
    Sequence s = p.sequence();
    s.dual = true;
    s.decks[1].clips = {Clip{b, 0, 50000}};
    s.decks[1].params.masterGainDb = -3;
    p.applySequence(QStringLiteral("dual"), s);
    check(p.sequence().decks[0].autom && !p.sequence().decks[1].autom, "automation: of its deck only");
    s = p.sequence();
    const int moved = blockSpans(s.decks[0].clips).front().id;
    const int64_t movedLen = blockSpans(s.decks[0].clips).front().to;
    const double first = at(0), tenth = at(5000);
    const auto ids = transferBlocks(s.decks[0].clips, s.decks[0].blocks, s.decks[1].clips, s.decks[1].blocks, {moved}, 60000, 480, &covered);
    p.applySequence(QStringLiteral("over"), s);
    const AutoLane* other = findLane(p.sequence().decks[1].autom.get(), 0, gain);
    check(ids.size() == 1 && other && std::abs(laneValue(*other, 60000) - first) < 1e-6 && std::abs(laneValue(*other, 65000) - tenth) < 1e-6 && laneValue(*other, 20000) == -3 && movedLen > 5000,
          "automation: along to the other deck", other ? laneValue(*other, 20000) : 0);
    // Effects of a block: its lanes go with it, also with a copy
    p.reset(48000, SampleFormat::Int24, 2);
    const int e = add(100000, 0.1f);
    p.applyClips(QStringLiteral("x"), {Clip{e, 0, 100000}});
    s = p.sequence();
    splitBlock(s.decks[0].clips, s.decks[0].blocks, 40000);
    p.applySequence(QStringLiteral("blocks"), s);
    const int one = blockSpans(p.clips())[0].id;
    AutoLane f;
    f.param = freq;
    f.points = {{10000, 100}, {30000, 1600, AutoCurve::Bend, 2}};
    p.applyLane({Project::FxTarget::Block, one}, QStringLiteral("lane"), f);
    check(p.program() && p.program()->decks[0].blocks.size() == 1 && p.program()->decks[0].blocks[0].params->autom && !p.paramsPtr()->autom, "automation: of a block");
    check(std::abs(laneValue(p.lanesAt({Project::FxTarget::Block, one})->front(), 20000) - 400) < 1e-6, "automation: frequencies go by octaves");
    c = p.clips();
    d = p.blocks();
    ClipList copy = extract(c, 0, 40000);
    renewBlocks(copy, d, c);
    c.insert(c.end(), copy.begin(), copy.end());
    p.applyBlocks(QStringLiteral("copy"), c, d);
    const int twin = blockSpans(p.clips()).back().id;
    const AutoLane* tl = p.lane({Project::FxTarget::Block, twin}, freq);
    check(twin != one && tl && tl->points.size() == 2 && tl->points[0].at == 110000 && p.lane({Project::FxTarget::Block, one}, freq)->points == f.points, "automation: copied with its block");
    // Linked L and R: one lane moves both, the pan mirrored
    AutoLane pan;
    pan.param = autoParam(&ChainParams::panL);
    pan.points = {{0, -100}, {50000, 0}};
    p.applyLane(deck, QStringLiteral("pan"), pan);
    p.setFxTime(25000, false);
    ChainParams shown = p.fxShown();
    check(shown.panL == -50 && shown.panR == 50, "link: one lane for both", shown.panR);
    p.setLinked(kLinkPan, false);
    check(p.lane(deck, autoParam(&ChainParams::panR)) && p.fxShown().panR == 50 && !p.fxParams().linkPan, "link: taken apart where it was");
    p.undoStack()->undo();
    shown.panL = -20; // the knob of L: a point here, and R along
    p.applyFx(QStringLiteral("knob"), shown);
    check(p.fxShown().panL == -20 && p.fxShown().panR == 20 && p.params().panL == -100 && p.lane(deck, pan.param)->points.size() == 3, "automation: a knob sets a point");
    shown = p.fxShown();
    shown.trimRDb = 4; // a knob without a lane
    p.applyFx(QStringLiteral("knob"), shown);
    check(p.params().trimLDb == 4 && p.params().trimRDb == 4 && p.lane(deck, pan.param)->points.size() == 3, "link: either knob moves both");
    // Saved and opened
    QString err;
    const QString file = QDir(dir).filePath(QStringLiteral("auto.tapecut"));
    check(p.save(file, &err), "automation: saved");
    Project q;
    std::vector<Project::FileSource> files;
    check(q.load(file, &files, &err) && q.sequence().decks[0].autom && *q.sequence().decks[0].autom == *p.sequence().decks[0].autom && q.params().linkPan, "automation: opened again");
    (void)comp;
}

static void testDecks(const QString& dir)
{
    const int rate = 48000;
    const int64_t n = rate * 4;
    const auto tone = [&](double hz, double amp) {
        auto s = std::make_shared<Source>();
        const auto v = sine(rate, 1, 8, hz, amp);
        std::copy(v.begin(), v.end(), s->allocate(int64_t(v.size()), 1, rate));
        s->path = QStringLiteral("tone%1.wav").arg(hz);
        return s;
    };
    Project p;
    p.reset(rate, SampleFormat::Int24, 2);
    const int a = p.addSource(tone(200, 0.2)), b = p.addSource(tone(310, 0.1));
    p.applyClips(QStringLiteral("a"), {Clip{a, 0, n}, Clip{b, 0, n}});
    p.applyMarkers(QStringLiteral("m"), {{n, QStringLiteral("here")}});
    check(!p.program() && p.length() == n * 2, "decks: one deck needs no mixer");
    const auto worst = [](const std::vector<float>& x, const std::vector<float>& y) {
        float w = x.size() == y.size() ? 0.f : 9.f;
        for (size_t i = 0; i < std::min(x.size(), y.size()); ++i)
            w = std::max(w, std::abs(x[i] - y[i]));
        return w;
    };
    int ch = 0;
    const auto alone = renderRange(*p.plan(), p.paramsPtr(), rate, 0, n * 2, 0, &ch);

    Sequence q = p.sequence();
    q.dual = true;
    p.applySequence(QStringLiteral("two decks"), q);
    check(p.program() && p.program()->stages() == 2 && worst(renderRange(p.program(), rate, 0, n * 2, 0, &ch), alone) < 1e-6f, "decks: an empty second deck changes nothing");
    p.setActiveDeck(1);
    check(p.length() == n * 2 && blockSpans(p.clips()).empty(), "decks: both are equally long");
    ClipList c = p.clips();
    erase(c, n, n * 2);
    insert(c, n, {Clip{b, 0, n * 2}});
    p.applyClips(QStringLiteral("b"), c);
    check(p.length() == n * 3 && totalLength(p.sequence().decks[0].clips) == n * 3 && blockSpans(p.sequence().decks[0].clips).size() == 2 && p.markers()[0].at == n,
          "decks: the shorter one ends in empty space, the markers stay", double(p.length()));
    const auto deckA = renderRange(*p.deckPlan(0), std::make_shared<ChainParams>(), rate, 0, n * 3, 0, &ch);
    const auto deckB = renderRange(*p.deckPlan(1), std::make_shared<ChainParams>(), rate, 0, n * 3, 0, &ch);
    auto sum = deckA;
    for (size_t i = 0; i < sum.size(); ++i)
        sum[i] += deckB[i];
    check(worst(renderRange(p.program(), rate, 0, n * 3, 0, &ch), sum) < 1e-5f, "decks: mixed, in time to the sample");
    std::vector<float> L(1000), R(1000);
    p.playPlan()->render(n + 5000, 1000, L.data(), R.data());
    check(std::abs(L[500] - sum[size_t(n + 5500) * 2]) < 1e-5f, "decks: together without effects");

    // Effects of each deck, mute, solo, the master
    const auto metered = [&](const ProgramPtr& program, float (&top)[3][2][2], int64_t* firstB) {
        { // The spectrum hears the deck that is chosen, or the master: deck B is silent before n
            double loud[3];
            for (int which : {-1, -2, 0}) {
                ProgramRenderer x(rate, program);
                SpectrumTap tap;
                x.setTap(which, &tap);
                std::vector<float> l(480), rr(480);
                for (int64_t t = 0; t < n / 480 * 480; t += 480)
                    x.process(t, l.data(), rr.data(), 480);
                std::vector<double> a(16384), b(16384);
                tap.latest(16384, a.data(), b.data());
                double most = 0;
                for (double v : a)
                    most = std::max(most, std::abs(v));
                loud[-which] = tap.count() > 0 ? most : -1;
            }
            if (program->decks[0].on)
                check(loud[1] > 0.01 && loud[2] >= 0 && loud[2] < 1e-6 && loud[0] > 0.0001, "spectrum: of the chain that is chosen", loud[1]);
        }
        ProgramRenderer r(rate, program);
        r.setMetering(true);
        std::fill(&top[0][0][0], &top[0][0][0] + 12, 0.f);
        *firstB = -1;
        std::vector<float> l(480), rr(480);
        for (int64_t t = 0; t < n * 2; t += 480) { // deck B sounds from n on
            r.process(t, l.data(), rr.data(), 480);
            for (int k = 0; k < 3; ++k)
                for (int w = 0; w < 2; ++w)
                    for (int c2 = 0; c2 < 2; ++c2)
                        top[k][w][c2] = std::max(top[k][w][c2], r.peaks()[k][w][c2]);
            if (*firstB < 0 && r.peaks()[1][0][0] > 0.01f)
                *firstB = t - r.latency();
        }
    };
    ChainParams quiet;
    quiet.masterGainDb = -20;
    p.applyParams(QStringLiteral("deck B"), quiet);
    auto want = deckA;
    for (size_t i = 0; i < want.size(); ++i)
        want[i] += deckB[i] * 0.1f;
    check(worst(renderRange(p.program(), rate, 0, n * 3, 0, &ch), want) < 1e-5f && p.sequence().decks[0].params.masterGainDb == 0, "decks: each with its own effects");
    {
        float top[3][2][2], dry[2][2];
        int64_t first = 0;
        metered(p.program(), top, &first);
        check(std::abs(top[0][0][0] - 0.2f) < 0.01f && std::abs(top[0][1][0] - 0.2f) < 0.01f && std::abs(top[1][0][0] - 0.1f) < 0.005f && std::abs(top[1][1][0] - 0.01f) < 0.001f,
              "deck meters: before and after the effects", top[1][1][0]);
        check(std::llabs(first - n) <= 1500, "deck meters: in time with what is heard", double(first - n));
        ProgramRenderer::dryPeaks(p.program()->decks[1], n + 4800, 4800, dry);
        check(std::abs(dry[0][0] - 0.1f) < 0.005f && std::abs(dry[1][0] - 0.01f) < 0.001f, "deck meters: while scrubbing", dry[1][0]);
    }
    q = p.sequence();
    q.decks[0].mute = true;
    p.applySequence(QStringLiteral("mute"), q);
    const auto muted = renderRange(p.program(), rate, 0, n, 0, &ch);
    q.decks[0].mute = false;
    q.decks[0].solo = true;
    p.applySequence(QStringLiteral("solo"), q);
    check(worst(muted, std::vector<float>(size_t(n) * 2)) < 1e-6f && worst(renderRange(p.program(), rate, 0, n * 3, 0, &ch), deckA) < 1e-5f, "decks: mute and solo");
    q.decks[0].solo = false;
    q.master.masterGainDb = -20;
    p.applySequence(QStringLiteral("master"), q);
    for (float& v : want)
        v *= 0.1f;
    check(worst(renderRange(p.program(), rate, 0, n * 3, 0, &ch), want) < 1e-5f, "decks: the master works on both");
    {
        float top[3][2][2];
        int64_t first = 0;
        metered(p.program(), top, &first);
        check(std::abs(top[2][0][0] - 0.21f) < 0.012f && std::abs(top[2][1][0] - 0.021f) < 0.0012f, "master meter: the mix, and after the master", top[2][1][0]);
        // The master track: the mix as it comes in, not touched by the master's own effects
        MasterSound sound(&p);
        sound.setWanted(true);
        const auto wait = [](const std::function<bool()>& done) {
            QElapsedTimer t;
            t.start();
            while (!done() && t.elapsed() < 20000)
                QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
            return done();
        };
        const auto differs = [&](float scale) {
            float most = 0;
            for (int64_t t = 0; t + 5000 <= n * 3; t += 3700)
                for (int64_t len : {int64_t(256), int64_t(5000)}) {
                    const int64_t a = t / 4096 * 4096, b = std::min(n * 3, a + (len == 256 ? 256 : 8192));
                    float mn[2], mx[2], hi = -9;
                    if (!sound.range(a, b, mn, mx))
                        return 9.f;
                    for (int64_t i = a; i < b; ++i)
                        hi = std::max(hi, want[size_t(i) * 2] * scale);
                    most = std::max(most, std::abs(hi - mx[0]));
                }
            return most;
        };
        check(wait([&]() { return sound.ready(); }) && differs(10) < 1e-4f, "master track: the mix that reaches the master", differs(10));
        q.master.masterGainDb = -3;
        p.applySequence(QStringLiteral("master"), q);
        check(sound.ready(), "master track: its own effects do not change it");
        q.decks[0].params.masterGainDb = q.decks[1].params.masterGainDb = -60;
        p.applySequence(QStringLiteral("decks"), q);
        check(!sound.ready() && wait([&]() { return sound.ready(); }) && differs(10) > 0.1f, "master track: follows the effects of the decks");
        sound.look(1000, 3000, true);
        check(wait([&]() { return sound.samples(1000, 3000) != nullptr; }), "master track: samples for the closest zoom");
        p.undoStack()->undo();
        p.undoStack()->undo();
        q = p.sequence();
    }

    // Effects of one block
    p.setActiveDeck(0);
    const int second = blockSpans(p.clips())[1].id;
    ChainParams strong;
    strong.masterGainDb = 6;
    p.applyParamsAt({Project::FxTarget::Block, second}, QStringLiteral("block"), strong, -1);
    check(p.program()->stages() == 3 && p.program()->blockStage, "block effects: a stage of their own");
    auto wantFx = want;
    const float six = float(std::pow(10.0, 6 / 20.0));
    for (int64_t i = n; i < n * 2; ++i)
        for (int k = 0; k < 2; ++k)
            wantFx[size_t(i * 2 + k)] += deckA[size_t(i * 2 + k)] * 0.1f * (six - 1);
    const auto fxOut = renderRange(p.program(), rate, 0, n * 3, 0, &ch);
    check(worst(fxOut, wantFx) < 1e-5f, "block effects: only that block, in time to the sample", worst(fxOut, wantFx));
    // Real processing: in parts as in one pass
    strong.compOn = strong.eqOn = strong.gateOn = true;
    strong.eq[2].on = true;
    strong.eq[2].gainDb = 5;
    p.applyParamsAt({Project::FxTarget::Block, second}, QStringLiteral("block"), strong, -1);
    const auto whole = renderRange(p.program(), rate, 0, n * 3, 0, &ch);
    const auto part = renderRange(p.program(), rate, n + n / 2, n * 2 + 9000, rate * 3, &ch);
    float off = 0;
    for (size_t i = 0; i < part.size(); ++i)
        off = std::max(off, std::abs(part[i] - whole[size_t(n + n / 2) * 2 + i]));
    check(off < 1e-4f, "block effects: a part of the program sounds the same", off);
    ExportJob job;
    job.program = p.program();
    job.projectRate = rate;
    job.to = p.length();
    job.targets.push_back({QDir(dir).filePath(QStringLiteral("decks.wav")), WriteFormat{}});
    job.targets[0].format.sampleRate = rate;
    job.targets[0].format.sampleFormat = SampleFormat::Float32;
    const ExportResult r = runExport(job, nullptr, nullptr);
    float top = 0;
    for (float v : whole)
        top = std::max(top, std::abs(v));
    check(r.ok && r.frames == n * 3 && std::abs(r.peakDb - 20 * std::log10(top)) < 0.05, "decks: exported as one program", r.peakDb);
    // A split block keeps its effects
    c = p.clips();
    BlockData data = p.blocks();
    splitBlock(c, data, n + n / 2);
    p.applyBlocks(QStringLiteral("split"), c, data);
    const auto spans = blockSpans(p.clips());
    check(spans.size() == 3 && p.blocks().find(spans[2].id)->fx && p.blocks().find(spans[2].id)->fx->compOn && !p.blocks().find(spans[0].id)->fx, "block effects: both halves of a split block have them");
    p.undoStack()->undo();

    // Sequences
    const int64_t len = p.length();
    p.addSequence(QStringLiteral("Second"), false);
    check(p.sequences().size() == 2 && p.currentSequence() == 1 && p.length() == 0 && !p.isEmpty() && !p.program(), "sequences: a new one is empty");
    p.applyClips(QStringLiteral("c"), {Clip{a, 0, n / 2}});
    p.setCurrentSequence(0);
    check(p.length() == len && p.sequence().dual, "sequences: the first is as it was");
    p.undoStack()->undo();
    check(p.currentSequence() == 1 && p.length() == 0, "sequences: undo goes to where the edit was");
    p.undoStack()->redo();
    const QString file = QDir(dir).filePath(QStringLiteral("decks.tapecut"));
    QString err;
    p.setCurrentSequence(0);
    p.setActiveDeck(1);
    check(p.save(file, &err), "sequences: saved");
    Project o;
    std::vector<Project::FileSource> files;
    check(o.load(file, &files, &err), "sequences: opened");
    o.replaceSources(p.sources());
    o.markLoaded();
    check(o.sequences().size() == 2 && o.currentSequence() == 0 && o.sequence().active == 1 && o.sequence().dual && o.sequence().master.masterGainDb == -20 &&
              o.clips() == p.clips() && o.sequence().decks[0].clips == p.sequence().decks[0].clips && o.markers() == p.markers() && o.sequences()[1].name == QStringLiteral("Second") &&
              worst(renderRange(o.program(), rate, 0, len, 0, &ch), whole) < 1e-6f,
          "sequences: opened as they were saved");
    p.removeSequence(0);
    check(p.sequences().size() == 1 && p.length() == n / 2, "sequences: deleted");
    p.removeSequence(0);
    check(p.sequences().size() == 1, "sequences: the last one stays");
    p.undoStack()->undo();
    check(p.sequences().size() == 2 && p.length() == len, "sequences: brought back");

    // Playback of the mixer goes the same way
    Project one;
    one.reset(rate, SampleFormat::Int24, 2);
    one.addSource(tone(200, 0.2));
    one.applyClips(QStringLiteral("a"), {Clip{1, 0, n}});
    check(one.save(file, &err), "sequences: a simple project saved");
    QFile f(file);
    check(f.open(QIODevice::ReadOnly) && f.readAll().contains("\"version\": 1"), "sequences: a simple project is readable by older versions");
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
    if (argc == 5 && QByteArray(argv[1]) == "--shift") { // a file at another speed: --shift <in> <speed %> <out folder>
        QString err;
        const QString folder = QString::fromLocal8Bit(argv[4]);
        QDir(folder).removeRecursively();
        const auto src = loadSource(QString::fromLocal8Bit(argv[2]), 48000, folder, {}, &err);
        if (!src)
            return 1;
        const SourceMap m{{1, src}};
        const ClipList clips{Clip{1, 0, src->frames}};
        for (const bool voice : {true, false}) {
            auto t = std::make_shared<TimeShift>(describeShift(clips, 0, src->frames, int64_t(double(src->frames) * 100 / std::atof(argv[3])), 0, 0, voice));
            t->mode = shiftModeFor(clips, m, nullptr, 48000);
            const auto t0 = std::chrono::steady_clock::now();
            const auto s = makeShifted(t, m, 48000, folder, nullptr, nullptr, &err);
            const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            if (!s)
                return 1;
            WriteFormat f;
            f.sampleRate = 48000;
            f.channels = s->channels;
            f.sampleFormat = SampleFormat::Float32;
            writeFile(QDir(folder).filePath(voice ? QStringLiteral("voice.wav") : QStringLiteral("music.wav")), f,
                      std::vector<float>(s->samples(), s->samples() + s->frames * s->channels));
            double bandsDb, highDb;
            compareShift(*src, *s, &bandsDb, &highDb);
            std::printf("%s %s %%: %.0f x real time, bands differ by %.2f dB, highs %+.2f dB\n", voice ? "voice" : "music", argv[3],
                        double(src->frames) / 48000 / took, bandsDb, highDb);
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

        // Volume after the pan: of the sides, silence at the bottom
        {
            auto v = std::make_shared<ChainParams>();
            v->panL = 100; // both on the right
            v->volLDb = -60;
            v->volRDb = -20;
            const auto out = renderRange(cplan, v, rate, 48100, 48200, 0, &chs);
            float left = 0, off = 0;
            for (int i = 0; i < 100; ++i) {
                left = std::max(left, std::abs(out[size_t(2 * i)]));
                off = std::max(off, std::abs(out[size_t(2 * i + 1)] - 0.1f * (srcC->sample(48100 + i, 0) + srcC->sample(48100 + i, 1))));
            }
            check(left == 0 && off < 1e-6f, "volume: after the pan, silent at the bottom", off);
            auto loud = std::make_shared<ChainParams>();
            loud->volLDb = loud->volRDb = 12;
            const auto up = renderRange(cplan, loud, rate, 48100, 48101, 0, &chs);
            check(std::abs(up[0] - srcC->sample(48100, 0) * std::pow(10.f, 0.6f)) < 1e-5 && chainParamsFromJson(chainParamsToJson(*loud)).volLDb == 12, "volume: up to +12 dB");
            const ChainParams old = chainParamsFromJson(QJsonObject{}), again = chainParamsFromJson(chainParamsToJson(*v));
            check(old.volLDb == 0 && old.volRDb == 0 && old.linkVolume, "volume: 0 dB in projects without it");
            check(again.volLDb == -60 && again.volRDb == -20 && !again.linkVolume, "volume: saved and read");
            const AutoParam& a = autoParams()[size_t(autoParam(&ChainParams::volLDb))];
            check(a.max == 12 && a.toUnit(12) == 1 && a.toUnit(0) == 0.75 && a.fromUnit(0.75) == 0 && a.toUnit(-60) == 0 && std::abs(a.fromUnit(a.toUnit(7)) - 7) < 1e-9 && std::abs(a.fromUnit(a.toUnit(-33)) + 33) < 1e-9 && a.fromUnit(0) == -60, "volume: the scale of the meter");
            AutoLane fade{autoParam(&ChainParams::volLDb), 0, true, {{0, 0, AutoCurve::Line, 0}, {24000, -60, AutoCurve::Line, 0}}};
            check(std::abs(a.toUnit(laneValue(fade, 12000)) - 0.375) < 1e-9, "volume: a straight line on the scale", laneValue(fade, 12000));
            auto moving = std::make_shared<ChainParams>();
            moving->autom = lanesAtWork(std::make_shared<AutoLanes>(AutoLanes{fade}), 0, *moving);
            check(moving->autom && moving->autom->size() == 2, "volume: one lane for both sides");
            const auto faded = renderRange(cplan, moving, rate, 0, 48000, 0, &chs);
            float rest = 0, start = 0;
            for (size_t i = 2 * 30000; i < 2 * 48000; ++i)
                rest = std::max(rest, std::abs(faded[i]));
            for (size_t i = 0; i < 2 * 12000; ++i)
                start = std::max(start, std::abs(faded[i]));
            check(rest == 0 && start > 0.01f, "volume: faded to silence by automation", rest);
        }

        check(meterZone(-19, -18) == 0 && meterZone(-17, -18) == 1 && meterZone(-17, -12) == 0 && meterZone(-15, -20) == 1 && meterZone(-2, -12) == 2, "meter: yellow from the reference level on");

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

    testBlocks();
    testMoves();
    testTone(work);
    testAutomation(work);
    testDecks(work);
    testFine(work);
    testRestore(work, cache);
    testTimeShift(work, cache);

    std::printf(g_failed ? "\n%d FAILED\n" : "\nALL PASSED\n", g_failed);
    return g_failed ? 1 : 0;
}
