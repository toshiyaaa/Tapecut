// SPDX-License-Identifier: GPL-3.0-only
#include "Restore.h"

#include "../dsp/Declick.h"
#include "../dsp/Fft.h"
#include "FineResampler.h"

#include <QCoreApplication>
#include <QFile>
#include <QTemporaryFile>

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <thread>

namespace tc {

namespace {

using Bins = std::vector<std::complex<double>>;
constexpr double kPi = std::numbers::pi;

double db(double power) { return 10.0 * std::log10(std::max(power, 1e-30)); }

std::vector<double> rootHann(int n)
{
    std::vector<double> w(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i)
        w[size_t(i)] = std::sin(kPi * i / n);
    return w;
}

int cores() { return int(std::clamp(std::thread::hardware_concurrency(), 1u, 16u)); }

// work(0) .. work(count - 1) on several threads
void parallel(int64_t count, std::atomic<bool>* cancel, const std::function<void(int64_t)>& work)
{
    std::atomic<int64_t> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < int(std::min<int64_t>(cores(), count)); ++t)
        pool.emplace_back([&]() {
            for (int64_t i = next++; i < count && !(cancel && cancel->load()); i = next++)
                work(i);
        });
    for (auto& t : pool)
        t.join();
}

// Overlapping spectra (three quarters) of all channels, changed by `work`, back into the same samples
void spectra(std::vector<std::vector<double>>& x, int n, std::atomic<bool>* cancel, const std::function<void(std::vector<Bins>&)>& work)
{
    const int hop = n / 4;
    const std::vector<double> w = rootHann(n);
    const int64_t len = int64_t(x[0].size());
    Fft fft(n);
    std::vector<std::vector<double>> y(x.size(), std::vector<double>(x[0].size(), 0.0));
    std::vector<Bins> bins(x.size(), Bins(size_t(n / 2 + 1)));
    std::vector<double> t(static_cast<size_t>(n));
    for (int64_t at = hop - n; at < len; at += hop) {
        if (cancel && cancel->load())
            return;
        for (size_t c = 0; c < x.size(); ++c) {
            for (int i = 0; i < n; ++i)
                t[size_t(i)] = at + i >= 0 && at + i < len ? x[c][size_t(at + i)] * w[size_t(i)] : 0.0;
            fft.forwardReal(t.data(), bins[c].data());
        }
        work(bins);
        for (size_t c = 0; c < x.size(); ++c) {
            fft.inverseReal(bins[c].data(), t.data());
            for (int i = int(std::max<int64_t>(0, -at)); i < n && at + i < len; ++i)
                y[c][size_t(at + i)] += 0.5 * t[size_t(i)] * w[size_t(i)];
        }
    }
    x.swap(y);
}

// Exponential integral, for the log-spectral estimator (Abramowitz & Stegun 5.1.53, 5.1.56)
double expInt(double x)
{
    if (x < 1.0)
        return -std::log(std::max(x, 1e-10)) - 0.57721566 + x * (0.99999193 + x * (-0.24991055 + x * (0.05519968 + x * (-0.00976004 + x * 0.00107857))));
    return std::exp(-x) / x * (x * x + 2.334733 * x + 0.250621) / (x * x + 3.330657 * x + 1.681534);
}

double at(const std::vector<double>& v, double bin)
{
    const size_t i = size_t(std::clamp(bin, 0.0, double(v.size() - 1)));
    const size_t j = std::min(i + 1, v.size() - 1);
    return v[i] + (v[j] - v[i]) * std::clamp(bin - double(i), 0.0, 1.0);
}

// Mean over a part of an octave to either side
std::vector<double> smoothed(const std::vector<double>& v, double octaves)
{
    std::vector<double> sum(v.size() + 1, 0.0), out(v.size());
    for (size_t i = 0; i < v.size(); ++i)
        sum[i + 1] = sum[i] + v[i];
    const double r = std::pow(2.0, octaves);
    for (size_t i = 0; i < v.size(); ++i) {
        const size_t a = size_t(double(i) / r), b = std::min(v.size(), size_t(std::ceil(double(i) * r)) + 1);
        out[i] = (sum[b] - sum[a]) / double(b - a);
    }
    return out;
}

// Mains hum: lines at 50 or 60 Hz and their multiples that are there most of the time
std::vector<double> findHum(const RenderPlan& plan, int rate, int64_t from, int64_t to, std::atomic<bool>* cancel)
{
    const int n = rate > 50000 ? 131072 : 65536;
    if (to - from < 4LL * n)
        return {};
    const int count = int(std::min<int64_t>(48, (to - from) / n));
    const double hz = double(rate) / n;
    const int top = int(850.0 / hz) + 40;
    std::vector<std::vector<float>> p(static_cast<size_t>(count), std::vector<float>(static_cast<size_t>(top)));
    const std::vector<double> w = rootHann(n);
    parallel(count, cancel, [&](int64_t k) {
        std::vector<float> l(static_cast<size_t>(n)), r(l);
        std::vector<double> t(static_cast<size_t>(n));
        Bins b(size_t(n / 2 + 1));
        Fft fft(n);
        plan.render(from + (to - from - n) * k / std::max(1, count - 1), n, l.data(), r.data());
        for (const auto* x : {&l, &r}) {
            for (int i = 0; i < n; ++i)
                t[size_t(i)] = double((*x)[size_t(i)]) * w[size_t(i)] * w[size_t(i)];
            fft.forwardReal(t.data(), b.data());
            for (int i = 0; i < top; ++i)
                p[size_t(k)][size_t(i)] += float(std::norm(b[size_t(i)]));
        }
    });
    if (cancel && cancel->load())
        return {};
    std::vector<double> med(static_cast<size_t>(top));
    std::vector<float> col(static_cast<size_t>(count));
    for (int i = 0; i < top; ++i) {
        for (int k = 0; k < count; ++k)
            col[size_t(k)] = p[size_t(k)][size_t(i)];
        std::nth_element(col.begin(), col.begin() + count / 4, col.end()); // there three quarters of the time
        med[size_t(i)] = col[size_t(count / 4)];
    }
    std::vector<double> best;
    for (double base : {50.0, 60.0}) {
        std::vector<double> lines;
        for (int h = 1; h <= 16 && base * h < 830; ++h) {
            const int a = int((base * h - 0.4 * std::min(h, 4)) / hz), b = int((base * h + 0.4 * std::min(h, 4)) / hz) + 1;
            const int m = int(std::max_element(med.begin() + a, med.begin() + b + 1) - med.begin());
            std::vector<double> around;
            for (int i = std::max(1, m - int(14 / hz)); i <= m + int(14 / hz); ++i)
                if (std::abs(i - m) * hz > 4)
                    around.push_back(med[size_t(i)]);
            std::nth_element(around.begin(), around.begin() + long(around.size() / 2), around.end());
            if (med[size_t(m)] > 1e-9 && db(med[size_t(m)]) - db(around[around.size() / 2]) > 14) {
                const double x = db(med[size_t(m - 1)]), y = db(med[size_t(m)]), z = db(med[size_t(m + 1)]);
                lines.push_back((m + std::clamp((x - z) / (2 * (x - 2 * y + z) - 1e-9), -0.5, 0.5)) * hz);
            }
        }
        if (lines.size() >= 2 && lines[0] < base * 2.5 && lines.size() > best.size())
            best = lines;
    }
    return best;
}

void notch(std::vector<double>& x, double f, int rate)
{
    const double w = 2 * kPi * f / rate, alpha = std::sin(w) / (2 * f / 2.0); // 2 Hz wide
    const double a0 = 1 + alpha, b0 = 1 / a0, b1 = -2 * std::cos(w) / a0, a2 = (1 - alpha) / a0;
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    for (double& v : x) {
        const double y = b0 * v + b1 * x1 + b0 * x2 - b1 * y1 - a2 * y2;
        x2 = x1; x1 = v; y2 = y1; y1 = y;
        v = y;
    }
}

} // namespace

QJsonObject restoreOptionsToJson(const RestoreOptions& o)
{
    return {{QStringLiteral("noise"), o.noise}, {QStringLiteral("clarity"), o.clarity}, {QStringLiteral("treble"), o.treble},
            {QStringLiteral("clicks"), o.clicks}, {QStringLiteral("hum"), o.hum}};
}

RestoreOptions restoreOptionsFromJson(const QJsonObject& o)
{
    const auto percent = [&](const char* key) { return std::clamp(o.value(QLatin1String(key)).toInt(50), 0, 100); };
    return {percent("noise"), percent("clarity"), percent("treble"), o.value(u"clicks").toBool(true), o.value(u"hum").toBool(true)};
}

RestoreOptions restorePreset(int strength)
{
    if (strength <= 0)
        return {25, 25, 30, true, true};
    if (strength == 1)
        return {50, 50, 50, true, true};
    return {85, 85, 80, true, true};
}

bool analyseForRestore(const RenderPlan& planIn, const SourceMap& sources, const RepairsPtr& repairs, int rate, int64_t from, int64_t to,
                       bool linked, RestoreAnalysis* out, std::atomic<int>* progress, std::atomic<bool>* cancel)
{
    RestoreAnalysis& a = *out;
    a = {};
    a.from = from;
    a.to = to;
    a.rate = rate;
    a.linked = linked;
    a.fft = rate > 100000 ? 8192 : rate > 50000 ? 4096 : 2048;
    const auto stop = [&]() { return cancel && cancel->load(); };
    // Clicks first: they would count as sound at every frequency
    std::atomic<int> part{0};
    const auto clicks = findClicks(planIn, rate, from, to, &part, cancel);
    if (stop())
        return false;
    PeakChoice choice;
    choice.hits = false;
    std::vector<Click> chosen;
    for (const auto& place : wantedPlaces(clicks, choice, rate)) {
        ++a.clicks;
        for (size_t i : place)
            chosen.push_back(clicks[i]);
    }
    a.repairs = chosen.empty() ? repairs : addRepairs(repairs, sources, patchesFor(chosen));
    const RenderPlan plan = planIn.withRepairs(a.repairs);
    if (progress)
        *progress = 500;
    a.hum = findHum(plan, rate, from, to, cancel);
    if (stop())
        return false;
    if (progress)
        *progress = 600;

    const int n = a.fft, hop = n / 2, half = n / 2 + 1;
    a.segment = 30LL * rate;
    const int64_t segments = std::max<int64_t>(1, (to - from + a.segment / 2) / a.segment);
    std::vector<std::vector<double>> mean(static_cast<size_t>(segments), std::vector<double>(static_cast<size_t>(half), 0.0));
    std::vector<int64_t> counted(static_cast<size_t>(segments), 0);
    for (auto& v : a.noise)
        v.assign(size_t(segments), {});
    const std::vector<double> w = rootHann(n);
    std::atomic<int64_t> finished{0};
    parallel(segments, cancel, [&](int64_t s) {
        const int64_t s0 = from + s * a.segment, s1 = s + 1 == segments ? to : s0 + a.segment;
        const int frames = int(std::max<int64_t>(1, (s1 - s0 - n) / hop + 1));
        std::vector<float> x[2];
        for (auto& v : x)
            v.resize(size_t(std::max<int64_t>(n, s1 - s0)));
        plan.render(s0, int(x[0].size()), x[0].data(), x[1].data());
        for (auto& v : x) {
            if (a.hum.empty())
                break;
            std::vector<double> d(v.begin(), v.end());
            for (double f : a.hum)
                notch(d, f, rate);
            std::copy(d.begin(), d.end(), v.begin());
        }
        Fft fft(n);
        Bins bins(static_cast<size_t>(half));
        std::vector<double> t(static_cast<size_t>(n)), run(static_cast<size_t>(half)), recent(static_cast<size_t>(half) * 6);
        for (int c = 0; c < 2; ++c) {
            std::vector<float> power;
            power.reserve(size_t(frames) * size_t(half));
            int used = 0;
            for (int f = 0; f < frames && !stop(); ++f) {
                double e = 0;
                for (int i = 0; i < n; ++i) {
                    t[size_t(i)] = double(x[c][size_t(int64_t(f) * hop + i)]) * w[size_t(i)];
                    e += t[size_t(i)] * t[size_t(i)];
                }
                if (e < n * 1e-12) // digital silence says nothing about the noise
                    continue;
                fft.forwardReal(t.data(), bins.data());
                for (int k = 0; k < half; ++k) {
                    const double p = std::norm(bins[size_t(k)]);
                    mean[size_t(s)][size_t(k)] += p;
                    double& oldest = recent[size_t(used % 6) * size_t(half) + size_t(k)]; // mean of six frames
                    run[size_t(k)] = used == 0 ? p : 0.0;
                    oldest = p;
                    for (int i = 0; used > 0 && i < std::min(6, used + 1); ++i)
                        run[size_t(k)] += recent[size_t(i) * size_t(half) + size_t(k)] / std::min(6, used + 1);
                    power.push_back(float(run[size_t(k)]));
                }
                ++used;
            }
            counted[size_t(s)] += used;
            if (used < 20)
                continue;
            // The quiet moments of every frequency; lines (a held note, hum) are not noise
            std::vector<float> col(static_cast<size_t>(used)), low(static_cast<size_t>(half)), &res = a.noise[c][size_t(s)];
            for (int k = 0; k < half; ++k) {
                for (int f = 0; f < used; ++f)
                    col[size_t(f)] = power[size_t(f) * size_t(half) + size_t(k)];
                std::nth_element(col.begin(), col.begin() + used / 10, col.end());
                low[size_t(k)] = col[size_t(used / 10)] * 1.8f; // the quiet tenth of plain noise lies this far under its mean
            }
            res.resize(size_t(half));
            std::vector<float> near;
            for (int k = 0; k < half; ++k) {
                const int r = std::min(40, 2 + k / 12);
                near.assign(low.begin() + std::max(0, k - r), low.begin() + std::min(half, k + r + 1));
                std::nth_element(near.begin(), near.begin() + long(near.size() / 2), near.end());
                res[size_t(k)] = near[near.size() / 2];
            }
        }
        if (progress)
            *progress = 600 + int(++finished * 390 / segments);
    });
    if (stop())
        return false;

    // Stretches without a pause look noisier than they are: held to the quieter ones
    std::vector<double> noise(static_cast<size_t>(half), 0.0);
    double noisePower = 0;
    for (auto& ch : a.noise) {
        std::vector<const std::vector<float>*> good;
        for (const auto& v : ch)
            if (!v.empty())
                good.push_back(&v);
        std::vector<float> limit(static_cast<size_t>(half), 0.0f), col;
        for (int k = 0; k < half && !good.empty(); ++k) {
            col.clear();
            for (const auto* v : good)
                col.push_back((*v)[size_t(k)]);
            std::nth_element(col.begin(), col.begin() + long(col.size() / 4), col.end());
            limit[size_t(k)] = col[col.size() / 4];
            noise[size_t(k)] += limit[size_t(k)] / 2.0;
        }
        for (auto& v : ch) {
            if (v.empty())
                v = limit;
            for (int k = 0; k < half; ++k)
                v[size_t(k)] = std::min(v[size_t(k)], limit[size_t(k)] * 2.5f);
        }
    }
    double sumW = 0;
    for (double v : w)
        sumW += v * v;
    for (double v : noise)
        noisePower += v;
    a.noiseDb = db(2 * noisePower / (n * sumW));

    // The sound itself
    std::vector<double> all(static_cast<size_t>(half), 0.0);
    int64_t total = 0;
    for (size_t s = 0; s < mean.size(); ++s) {
        total += counted[s];
        for (int k = 0; k < half; ++k)
            all[size_t(k)] += mean[s][size_t(k)];
    }
    a.tone.assign(size_t(half), 0.0);
    a.lift.assign(size_t(half), 0.0);
    if (total == 0)
        return true;
    for (int k = 0; k < half; ++k)
        a.tone[size_t(k)] = std::max(0.0, all[size_t(k)] / double(total) - noise[size_t(k)]);
    a.tone = smoothed(a.tone, 1.0 / 12);
    const std::vector<double> floorNow = smoothed(noise, 1.0 / 12);
    const double hz = double(rate) / n;

    // Where the sound ends: from there on it is lost in the noise, or falls off a cliff
    const auto level = [&](double f1, double f2) {
        double s = 0;
        int c = 0;
        for (int k = std::max(1, int(f1 / hz)); k <= std::min(half - 1, int(f2 / hz)); ++k, ++c)
            s += a.tone[size_t(k)];
        return c ? s / c : 0.0;
    };
    const double mid = level(500, 2000);
    a.bandwidth = 0;
    for (int k = int(0.46 * rate / hz); k > int(500 / hz); --k) {
        const double f = k * hz, fall = db(mid) - 12.0 * std::max(0.0, std::log2(f / 1000.0)) - 14.0;
        if (a.tone[size_t(k)] > 0.6 * floorNow[size_t(k)] && db(a.tone[size_t(k)]) > fall && a.tone[size_t(k)] > 1e-12 * n) {
            a.bandwidth = f;
            break;
        }
    }

    // The balance most good recordings have, by third octaves (dB): even up to 1 kHz, then gently down
    const auto usual = [](double f) {
        if (f < 80)
            return -6.0 * std::log2(80 / f);
        return f < 1000 ? 0.0 : -3.0 * std::log2(f / 1000);
    };
    const auto third = [&](double f) { return db(level(f / 1.122, f * 1.122) * f); };
    std::vector<double> f3, d3;
    double offset = 0;
    int used = 0;
    for (double f = 100; f < a.bandwidth * 0.85; f *= std::pow(2.0, 1.0 / 3)) {
        f3.push_back(f);
        d3.push_back(usual(f) - third(f));
        if (f >= 250 && f <= 2100) {
            offset += d3.back();
            ++used;
        }
    }
    if (used > 3) {
        offset /= used;
        for (double& v : d3)
            v = std::clamp(v - offset, -6.0, 12.0);
        for (int pass = 0; pass < 2; ++pass) { // broad strokes only
            const std::vector<double> v = d3;
            for (size_t i = 0; i < v.size(); ++i)
                d3[i] = (v[i > 0 ? i - 1 : 0] + 2 * v[i] + v[std::min(i + 1, v.size() - 1)]) / 4;
        }
        for (int k = 1; k < half; ++k)
            a.lift[size_t(k)] = at(d3, std::log2(std::max(1.0, k * hz / 100.0)) * 3);
        a.lift[0] = a.lift[1];
    }
    if (progress)
        *progress = 1000;
    return true;
}

std::vector<float> restorePiece(const RenderPlan& planIn, const RestoreAnalysis& a, const RestoreOptions& o, int channels, int outRate,
                                int64_t from, int64_t frames, std::atomic<bool>* cancel)
{
    const RenderPlan plan = o.clicks ? planIn.withRepairs(a.repairs) : planIn;
    const int rate = a.rate;
    const int64_t lead = 2LL * rate; // everything has settled by then
    const int64_t len = lead + (frames * rate + outRate - 1) / outRate + rate / 4;
    std::vector<float> in[2];
    for (auto& v : in)
        v.resize(size_t(len));
    plan.render(from - lead, int(len), in[0].data(), in[1].data());
    std::vector<std::vector<double>> x(static_cast<size_t>(channels));
    for (size_t c = 0; c < x.size(); ++c) {
        x[c].assign(in[c].begin(), in[c].end());
        if (channels == 1)
            for (size_t i = 0; i < x[0].size(); ++i)
                x[0][i] = 0.5 * (double(in[0][i]) + double(in[1][i]));
        if (o.hum)
            for (double f : a.hum)
                notch(x[c], f, rate);
    }

    const int half = a.fft / 2 + 1;
    // Balance: the loudness stays
    std::vector<double> eq(static_cast<size_t>(half), 1.0), tone = a.tone;
    if (o.clarity > 0) {
        double before = 0, after = 0;
        for (int k = 0; k < half; ++k) {
            eq[size_t(k)] = std::pow(10.0, a.lift[size_t(k)] * o.clarity / 100.0 * 0.8 / 20.0);
            before += a.tone[size_t(k)];
            after += a.tone[size_t(k)] * eq[size_t(k)] * eq[size_t(k)];
        }
        const double g = after > 0 ? std::sqrt(before / after) : 1.0;
        for (int k = 0; k < half; ++k) {
            eq[size_t(k)] *= g;
            tone[size_t(k)] *= eq[size_t(k)] * eq[size_t(k)];
        }
    }
    if (o.noise > 0 || o.clarity > 0) {
        const double least = std::pow(10.0, -o.noise * 0.24 / 20.0), over = 1.0 + o.noise * 0.006;
        const int segments = int(a.noise[0].size());
        std::vector<std::vector<double>> last(x.size(), std::vector<double>(static_cast<size_t>(half), 1.0)), gain = last;
        int64_t pos = from - lead - a.fft / 4;
        spectra(x, a.fft, cancel, [&](std::vector<Bins>& bins) {
            const double seg = std::clamp(double(pos - a.from) / double(a.segment) - 0.5, 0.0, double(std::max(0, segments - 1)));
            const size_t s0 = size_t(seg), s1 = std::min(s0 + 1, size_t(std::max(0, segments - 1)));
            const double u = seg - double(s0);
            pos += a.fft / 4;
            for (size_t c = 0; c < bins.size() && o.noise > 0; ++c)
                for (int k = 0; k < half; ++k) {
                    const size_t i = size_t(k);
                    double floorNow = a.noise[c][s0][i] * (1 - u) + a.noise[c][s1][i] * u;
                    if (channels == 1) // of the sum of both: never more than their mean
                        floorNow = 0.5 * (floorNow + a.noise[1][s0][i] * (1 - u) + a.noise[1][s1][i] * u);
                    floorNow = std::max(floorNow * over, 1e-20);
                    // Ephraim & Malah 1985: decision-directed, log-spectral amplitude
                    const double post = std::min(std::norm(bins[c][i]) / floorNow, 1e6);
                    const double prio = std::max(0.98 * last[c][i] + 0.02 * std::max(post - 1.0, 0.0), 1e-3);
                    const double r = prio / (1.0 + prio);
                    const double g = std::min(1.0, r * std::exp(0.5 * expInt(r * post)));
                    last[c][i] = g * g * post;
                    gain[c][i] = std::max(g, least);
                }
            for (size_t c = 0; c < bins.size(); ++c)
                for (int k = 0; k < half; ++k) {
                    const size_t i = size_t(k);
                    const double g = a.linked && bins.size() == 2 ? std::max(gain[0][i], gain[1][i]) : gain[c][i];
                    bins[c][i] *= g * eq[i];
                }
        });
    }

    // The new sample rate, without the greater part of what only led in
    const int64_t skip = lead - rate; // one second stays
    std::vector<std::vector<double>> y(x.size());
    for (size_t c = 0; c < x.size(); ++c) {
        if (outRate == rate) {
            y[c].assign(x[c].begin() + skip, x[c].end());
            continue;
        }
        std::vector<float> f(x[c].begin() + skip, x[c].end()), res;
        FineResampler(1, rate, outRate).process(f.data(), int64_t(f.size()), true, res);
        y[c].assign(res.begin(), res.end());
    }

    // Overtones: the top octave moved up, again and again, along the slope it would have gone on with
    const double end = a.bandwidth;
    const double top = std::min({end * 4, outRate * 0.47, 40000.0});
    if (o.treble > 0 && end >= 2500 && top > end * 1.05) {
        const int n = outRate > 100000 ? 8192 : outRate > 50000 ? 4096 : 2048;
        const double hz = double(outRate) / n, inHz = double(rate) / a.fft;
        const int first = int(end * 0.92 / hz), lastBin = std::min(n / 2 - 1, int(top / hz));
        const int shift = std::max(4, int(end * 0.46 / hz) / 4 * 4); // whole turns from frame to frame
        double ref = 0;
        int count = 0;
        for (double f = end * 0.7; f < end * 0.92; f += inHz, ++count)
            ref += at(tone, f / inHz);
        ref /= std::max(1, count);
        const double level = std::pow(10.0, (o.treble - 100) * 0.12 / 20.0);
        std::vector<int> source(size_t(n / 2 + 1), 0);
        Bins g(size_t(n / 2 + 1)); // with the phase that fits the piece to the one before
        const int64_t origin = (from - a.from) / rate * outRate + int64_t(std::llround(double((from - a.from) % rate) * outRate / rate)) - outRate;
        for (int k = first; k <= lastBin; ++k) {
            int s = k - shift;
            while (s >= first)
                s -= shift;
            const double f = k * hz;
            const double want = ref * std::pow(f / (end * 0.8), -3.0);
            const double have = std::max(at(tone, s * hz / inHz), ref * 0.02);
            const double there = at(tone, std::min(f / inHz, double(half - 1)));
            const double in1 = std::clamp((f - end * 0.92) / (end * 0.08), 0.0, 1.0), out1 = std::clamp((top - f) / (top * 0.1), 0.0, 1.0);
            const double missing = f / inHz < half - 1 ? std::max(0.0, want - there) : want;
            source[size_t(k)] = s;
            const int64_t turn = (((k - s) * origin) % n + n) % n;
            g[size_t(k)] = std::polar(level * in1 * out1 * std::min(4.0, std::sqrt(missing / have)), 2 * kPi * double(turn) / n);
        }
        spectra(y, n, cancel, [&](std::vector<Bins>& bins) {
            for (Bins& b : bins)
                for (int k = lastBin; k >= first; --k)
                    b[size_t(k)] += g[size_t(k)] * b[size_t(source[size_t(k)])];
        });
    }

    std::vector<float> out(size_t(frames * channels), 0.0f);
    for (size_t c = 0; c < y.size(); ++c)
        for (int64_t i = 0; i < frames && i + outRate < int64_t(y[c].size()); ++i)
            out[size_t(i * channels) + c] = float(y[c][size_t(i + outRate)]);
    return out;
}

RestoreResult restoreToFile(const RenderPlan& plan, const RestoreAnalysis& a, const RestoreOptions& o, const QString& path,
                            const WriteFormat& formatIn, std::atomic<int>* progress, std::atomic<bool>* cancel)
{
    RestoreResult result;
    WriteFormat format = formatIn;
    format.fine = true;
    const int ch = format.channels, out = format.sampleRate;
    const int64_t total = int64_t(std::llround(double(a.to - a.from) * out / a.rate));
    // First into a temporary file: how loud it gets is known at the end
    QTemporaryFile temp;
    if (!temp.open()) {
        result.error = temp.errorString();
        return result;
    }
    constexpr int64_t kSeconds = 10;
    const int64_t piece = kSeconds * out, pieces = (total + piece - 1) / piece, join = out / 50;
    TruePeak peak(ch);
    std::vector<float> tail; // of the piece before, laid over the next one
    const auto stop = [&]() { return cancel && cancel->load(); };
    const int64_t batch = cores();
    for (int64_t p = 0; p < pieces && !stop(); p += batch) {
        const int64_t count = std::min(batch, pieces - p);
        std::vector<std::vector<float>> done(static_cast<size_t>(count));
        parallel(count, cancel, [&](int64_t i) {
            const int64_t k = p + i, frames = std::min(piece, total - k * piece) + (k + 1 < pieces ? join : 0);
            done[size_t(i)] = restorePiece(plan, a, o, ch, out, a.from + k * kSeconds * a.rate, frames, cancel);
        });
        if (stop())
            break;
        for (int64_t i = 0; i < count; ++i) {
            std::vector<float>& v = done[size_t(i)];
            const int64_t frames = std::min(piece, total - (p + i) * piece);
            for (size_t s = 0; s < std::min(tail.size(), v.size()); ++s) {
                const float u = float(s / size_t(ch)) / float(join);
                v[s] = tail[s] * (1 - u) + v[s] * u;
            }
            tail.assign(v.begin() + frames * ch, v.end());
            peak.add(v.data(), frames);
            const qint64 bytes = frames * ch * qint64(sizeof(float));
            if (temp.write(reinterpret_cast<const char*>(v.data()), bytes) != bytes) {
                result.error = temp.errorString();
                return result;
            }
        }
        if (progress)
            *progress = int((p + count) * 900 / pieces);
    }
    if (stop())
        return result;
    const double most = std::pow(10.0, -1.0 / 20.0);
    const float gain = peak.peak() > most ? float(most / peak.peak()) : 1.0f;
    result.loweredDb = -20.0 * std::log10(double(gain));
    auto writer = createWriter(path, format, &result.error);
    if (!writer)
        return result;
    temp.seek(0);
    std::vector<float> buf(static_cast<size_t>(65536 * ch));
    bool ok = true;
    for (int64_t pos = 0; pos < total && ok && !stop();) {
        const int64_t n = std::min<int64_t>(65536, total - pos);
        const qint64 bytes = n * ch * qint64(sizeof(float));
        ok = temp.read(reinterpret_cast<char*>(buf.data()), bytes) == bytes;
        for (float& v : buf)
            v *= gain;
        ok = ok && writer->write(buf.data(), n);
        pos += n;
        if (progress)
            *progress = 900 + int(pos * 100 / total);
    }
    ok = ok && !stop() && writer->finish();
    if (!ok) {
        result.error = stop() ? QString() : writer->error().isEmpty() ? temp.errorString() : writer->error();
        writer.reset();
        QFile::remove(path);
        return result;
    }
    result.ok = true;
    return result;
}

} // namespace tc
