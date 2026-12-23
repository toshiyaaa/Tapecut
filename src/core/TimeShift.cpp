// SPDX-License-Identifier: GPL-3.0-only
#include "TimeShift.h"

#include "Tone.h"

#include "Project.h"
#include "Splice.h"
#include "rubberband/RubberBandStretcher.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>
#include <set>
#include <thread>

namespace tc {

static QString tr(const char* s) { return QCoreApplication::translate("tc::Source", s); }

int64_t OriginalProgram::fromNow(int64_t t) const
{
    if (knots.size() < 2 || t <= 0)
        return 0;
    for (size_t i = 1; i < knots.size(); ++i) {
        const auto [t1, o1] = knots[i];
        if (t > t1)
            continue;
        const auto [t0, o0] = knots[i - 1];
        return t1 == t0 ? o1 : o0 + int64_t(std::llround(double(t - t0) * double(o1 - o0) / double(t1 - t0)));
    }
    return knots.back().second;
}

static bool continues(const Clip& a, const Clip& b)
{
    return a.source == b.source && a.source >= 0 && b.srcStart == a.srcStart + a.length;
}

// [a, b) with the crossfade of its first clip kept (extract() drops it).
static ClipList slice(ClipList clips, int64_t a, int64_t b)
{
    splitAt(clips, a);
    splitAt(clips, b);
    const int ia = splitAt(clips, a), ib = splitAt(clips, b);
    return ClipList(clips.begin() + ia, clips.begin() + std::max(ia, ib));
}

OriginalProgram originalProgram(const ClipList& clips, const SourceMap& sources)
{
    OriginalProgram out;
    int64_t now = 0, orig = 0;
    out.knots.push_back({0, 0});
    for (const Clip& c : clips) {
        const auto found = sources.find(c.source);
        const TimeShiftPtr s = found != sources.end() && found->second ? found->second->shift : nullptr;
        if (!s) {
            out.clips.push_back(c);
            orig += c.length;
        } else {
            const double f = s->factor();
            const auto back = [&](int64_t x) { // exact at both ends of the part
                const int64_t o = x == s->outTo ? s->to : s->from + int64_t(std::llround(double(x - s->outFrom) / f));
                return std::clamp<int64_t>(o, 0, totalLength(s->clips));
            };
            const int64_t f0 = back(c.srcStart), f1 = std::max(f0, back(c.srcStart + c.length));
            ClipList piece = slice(s->clips, f0, f1);
            const auto scaled = [f](int64_t x) { return int64_t(std::llround(double(x) / f)); };
            const int64_t in = scaled(c.fadeIn), inAt = scaled(c.fadeInOffset), outLen = scaled(c.fadeOut), outAt = scaled(c.fadeOutOffset);
            int64_t t = 0;
            for (Clip& p : piece) {
                p.gainDb += c.gainDb;
                // Fades set after the time shift win over those from before it
                if (inAt + t < in) {
                    p.fadeIn = in;
                    p.fadeInOffset = inAt + t;
                    p.fadeInShape = c.fadeInShape;
                }
                t += p.length;
                if (const int64_t rest = outAt + (f1 - f0) - t; rest < outLen) {
                    p.fadeOut = outLen;
                    p.fadeOutOffset = rest;
                    p.fadeOutShape = c.fadeOutShape;
                }
            }
            if (!piece.empty())
                piece.front().xfade = std::max(piece.front().xfade, c.xfade);
            out.clips.insert(out.clips.end(), piece.begin(), piece.end());
            orig += f1 - f0;
        }
        now += c.length;
        out.knots.push_back({now, orig});
    }
    // Where the sound runs on again there is nothing to crossfade
    for (size_t i = 1; i < out.clips.size(); ++i)
        if (continues(out.clips[i - 1], out.clips[i]))
            out.clips[i].xfade = 0;
    mergeAdjacent(out.clips);
    return out;
}

ShiftMode shiftModeFor(const ClipList& clips, const SourceMap& sources, const RepairsPtr& repairs, int rate)
{
    bool mono = true;
    for (const Clip& c : clips)
        if (const auto s = sources.find(c.source); s != sources.end() && s->second)
            mono = mono && s->second->channels == 1;
    if (mono)
        return ShiftMode::Mono;
    // Do L and R hold the same sound anywhere within 3 ms of each other? Looks at 40 places.
    const RenderPlan plan(clips, sources, FadeShape::EqualPower, repairs);
    const int n = rate / 4, lag = rate * 3 / 1000, step = std::max(1, rate / 48000);
    std::vector<float> L(static_cast<size_t>(n)), R(static_cast<size_t>(n));
    std::vector<double> sum(size_t(2 * lag / step + 1), 0.0);
    double ll = 0, rr = 0;
    constexpr int kPlaces = 40;
    for (int k = 0; k < kPlaces; ++k) {
        const int64_t at = plan.length() <= n ? 0 : (plan.length() - n) * k / (kPlaces - 1);
        plan.render(at, n, L.data(), R.data());
        for (int i = lag; i < n - lag; i += step) {
            ll += double(L[size_t(i)]) * L[size_t(i)];
            rr += double(R[size_t(i)]) * R[size_t(i)];
        }
        for (size_t j = 0; j < sum.size(); ++j) {
            const int d = int(j) * step - lag;
            float s = 0;
            for (int i = lag; i < n - lag; i += step)
                s += L[size_t(i)] * R[size_t(i + d)];
            sum[j] += double(s);
        }
        if (plan.length() <= n)
            break;
    }
    double top = 0;
    for (double s : sum)
        top = std::max(top, std::abs(s));
    return ll > 0 && rr > 0 && top / std::sqrt(ll * rr) >= 0.15 ? ShiftMode::Linked : ShiftMode::Separate;
}

TimeShift describeShift(const ClipList& original, int64_t a, int64_t b, int64_t outLength, int64_t before, int64_t after, bool voice)
{
    TimeShift s;
    const int64_t x = std::max<int64_t>(0, a - before), y = std::min(totalLength(original), b + after);
    s.clips = extract(original, x, y);
    s.from = a - x;
    s.to = b - x;
    const double f = double(outLength) / double(std::max<int64_t>(1, b - a));
    s.voice = voice;
    // Speech: what is around the part stays as recorded, so the joins with the rest are seamless
    s.outFrom = voice ? a - x : int64_t(std::llround(double(a - x) * f));
    s.outTo = s.outFrom + outLength;
    s.frames = voice ? s.outTo + (y - b) : s.outTo + int64_t(std::llround(double(y - b) * f));
    return s;
}

bool renderShift(const TimeShift& shift, const SourceMap& sources, int rate, float* out, std::atomic<int64_t>* ready, std::atomic<bool>* cancel)
{
    using RubberBand::RubberBandStretcher;
    const RenderPlan plan(shift.clips, sources, shift.shape, shift.repairs);
    const int64_t in = plan.length();
    if (in <= 0 || shift.frames <= 0)
        return false;
    const int stride = shift.mode == ShiftMode::Mono ? 1 : 2;
    std::atomic<int64_t> done[2] = {0, 0};
    std::atomic<bool> failed{false};
    // Channels first .. first + count - 1, straight into their places in `out`
    const auto work = [&](int first, int count) {
        try {
            if (shift.voice) {
                std::vector<float> spare(65536);
                SpliceJob job;
                job.channels = count;
                job.rate = rate;
                job.from = job.before = shift.from;
                job.to = shift.to;
                job.after = in - shift.to;
                job.length = shift.outTo - shift.outFrom;
                job.read = [&](int64_t pos, int frames, float* const* to) {
                    for (int i = 0; i < frames; i += int(spare.size())) {
                        const int n = std::min(frames - i, int(spare.size()));
                        plan.render(pos + i, n, count == 2 || first == 0 ? to[0] + i : spare.data(),
                                    count == 2 ? to[1] + i : first == 1 ? to[0] + i : spare.data());
                    }
                };
                std::atomic<int64_t>* r = shift.mode != ShiftMode::Separate ? ready : nullptr;
                spliceSpeed(job, out + first, stride, r ? r : &done[first], cancel);
                return;
            }
            const int options = RubberBandStretcher::OptionProcessOffline | RubberBandStretcher::OptionEngineFiner |
                                (count == 2 ? RubberBandStretcher::OptionChannelsTogether : 0);
            RubberBandStretcher rb(size_t(rate), size_t(count), options, double(shift.frames) / double(in), 1.0);
            constexpr int kBlock = 4096;
            rb.setMaxProcessSize(kBlock);
            rb.setExpectedInputDuration(size_t(in));
            std::vector<float> L(kBlock), R(kBlock), ga(kBlock), gb(kBlock);
            const float* feed[2] = {first == 0 ? L.data() : R.data(), R.data()};
            float* got[2] = {ga.data(), gb.data()};
            for (int64_t p = 0; p < in; p += kBlock) { // at one speed the engine only needs the length here
                std::fill(L.begin(), L.end(), 0.0f);
                std::fill(R.begin(), R.end(), 0.0f);
                rb.study(feed, size_t(std::min<int64_t>(kBlock, in - p)), p + kBlock >= in);
            }
            int64_t at = 0;
            for (int64_t p = 0; p < in; p += kBlock) {
                if (cancel && *cancel)
                    return;
                const int n = int(std::min<int64_t>(kBlock, in - p));
                plan.render(p, n, L.data(), R.data());
                rb.process(feed, size_t(n), p + n >= in);
                for (int avail; (avail = rb.available()) > 0;) {
                    const size_t g = rb.retrieve(got, size_t(std::min(avail, kBlock)));
                    for (size_t i = 0; i < g && at < shift.frames; ++i, ++at)
                        for (int c = 0; c < count; ++c)
                            out[at * stride + first + c] = got[c][i];
                    if (g == 0)
                        break;
                }
                done[first] = at;
                if (ready && shift.mode != ShiftMode::Separate)
                    *ready = at;
            }
            for (; at < shift.frames; ++at) // a frame or two at most
                for (int c = 0; c < count; ++c)
                    out[at * stride + first + c] = 0.0f;
            done[first] = shift.frames;
        } catch (...) {
            failed = true;
        }
    };
    if (shift.mode == ShiftMode::Separate) {
        std::atomic<bool> over{false};
        std::thread other([&]() { work(1, 1); });
        std::thread watch([&]() { // what both have finished
            while (!over) {
                if (ready)
                    *ready = std::min(done[0].load(), done[1].load());
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        });
        work(0, 1);
        other.join();
        over = true;
        watch.join();
    } else {
        work(0, stride);
    }
    if (failed || (cancel && *cancel))
        return false;
    if (ready)
        *ready = shift.frames;
    return true;
}

std::shared_ptr<Source> makeShifted(const TimeShiftPtr& shift, const SourceMap& sources, int rate, const QString& cacheDir,
                                    std::atomic<int>* progress, std::atomic<bool>* cancel, QString* error)
{
    auto src = std::make_shared<Source>();
    QCryptographicHash h(QCryptographicHash::Sha1);
    h.addData("splice 1, rubberband 4.0.0 R3 / 2");
    h.addData(QJsonDocument(timeShiftToJson(*shift, sources)).toJson(QJsonDocument::Compact));
    std::set<int> ids;
    for (const Clip& c : shift->clips)
        if (c.source >= 0)
            ids.insert(c.source);
    for (int id : ids) {
        const auto s = sources.find(id);
        if (s == sources.end() || !s->second) {
            *error = tr("The audio file it was made from is missing.");
            return nullptr;
        }
        if (s->second->tone)
            h.addData(QJsonDocument(toneToJson(*s->second->tone)).toJson(QJsonDocument::Compact));
        else
            h.addData(sourceKey(s->second->path, rate).toLatin1());
        if (src->path.isEmpty()) {
            src->path = s->second->path;
            src->original = s->second->original;
        }
    }
    QDir().mkpath(cacheDir);
    const QString base = QDir(cacheDir).filePath(QString::fromLatin1(h.result().toHex().left(24)));
    const int channels = shift->mode == ShiftMode::Mono ? 1 : 2;
    const QString path = src->path;
    const AudioInfo original = src->original;
    if (reuseCache(*src, base) && src->rate == rate && src->frames == shift->frames && src->channels == channels) {
        src->path = path;
        src->original = original;
        src->shift = shift;
        return src;
    }
    src = std::make_shared<Source>();
    src->path = path;
    src->original = original;
    src->shift = shift;
    src->rate = rate;
    src->channels = channels;
    src->frames = shift->frames;
    const QString part = base + QStringLiteral(".part");
    {
        QFile f(part);
        const qint64 bytes = shift->frames * channels * 4;
        float* out = nullptr;
        if (f.open(QIODevice::ReadWrite | QIODevice::Truncate) && f.resize(bytes))
            out = reinterpret_cast<float*>(f.map(0, bytes));
        if (!out) {
            *error = tr("The cache file cannot be written: %1").arg(f.errorString());
            f.close();
            f.remove();
            return nullptr;
        }
        std::atomic<int64_t> ready{0};
        std::atomic<bool> over{false};
        std::thread watch([&]() {
            while (!over) {
                if (progress)
                    *progress = int(ready.load() * 1000 / shift->frames);
                std::this_thread::sleep_for(std::chrono::milliseconds(30));
            }
        });
        const bool ok = renderShift(*shift, sources, rate, out, &ready, cancel);
        over = true;
        watch.join();
        f.unmap(reinterpret_cast<uchar*>(out));
        f.close();
        if (!ok) {
            f.remove();
            *error = cancel && *cancel ? tr("Cancelled.") : tr("The speed could not be changed.");
            return nullptr;
        }
    }
    QFile::remove(base + QStringLiteral(".f32"));
    if (!QFile::rename(part, base + QStringLiteral(".f32"))) {
        QFile::remove(part);
        *error = tr("The cache file cannot be written.");
        return nullptr;
    }
    return finishCache(*src, base, error) ? src : nullptr;
}

ClipList placeShift(const ClipList& clips, const OriginalProgram& original, int64_t a, int64_t b, int madeId, const TimeShift* made, int64_t joinFrames)
{
    ClipList mid;
    if (made) {
        Clip c;
        c.source = madeId;
        c.srcStart = made->outFrom;
        c.length = made->outTo - made->outFrom;
        mid.push_back(c);
    } else {
        mid = slice(original.clips, original.fromNow(a), original.fromNow(b));
    }
    ClipList head = slice(clips, 0, a), tail = slice(clips, b, totalLength(clips));
    if (made && !head.empty()) {
        const ClipList was = slice(clips, a, b);
        mid.front().xfade = std::max(was.front().xfade, joinFrames);
    }
    if (made && !tail.empty())
        tail.front().xfade = std::max(tail.front().xfade, joinFrames);
    ClipList out = head;
    out.insert(out.end(), mid.begin(), mid.end());
    out.insert(out.end(), tail.begin(), tail.end());
    for (size_t i = 1; i < out.size(); ++i)
        if (continues(out[i - 1], out[i]))
            out[i].xfade = 0;
    mergeAdjacent(out);
    return out;
}

} // namespace tc
