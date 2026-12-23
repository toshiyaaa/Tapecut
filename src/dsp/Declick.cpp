// SPDX-License-Identifier: GPL-3.0-only
#include "Declick.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <mutex>
#include <numbers>
#include <thread>

namespace tc {

namespace {

constexpr int kOrder = 32;

double sumProducts(const float* a, const float* b, int64_t n)
{
    std::array<double, 8> s{};
    int64_t i = 0;
    for (; i + 8 <= n; i += 8)
        for (int k = 0; k < 8; ++k)
            s[size_t(k)] += double(a[i + k] * b[i + k]);
    double t = 0;
    for (; i < n; ++i)
        t += double(a[i] * b[i]);
    for (double v : s) t += v;
    return t;
}

// AR model of x: a[0] = 1, sum a[k] x[n-k] = prediction error. False: (nearly) silent.
bool fitAr(const float* x, int64_t n, std::array<double, kOrder + 1>& a, std::vector<float>& tmp)
{
    tmp.resize(size_t(n));
    for (int64_t i = 0; i < n; ++i)
        tmp[size_t(i)] = x[i];
    const int64_t taper = std::min<int64_t>(n / 4, 512);
    for (int64_t i = 0; i < taper; ++i) {
        const float w = float(0.5 - 0.5 * std::cos(std::numbers::pi * (double(i) + 0.5) / double(taper)));
        tmp[size_t(i)] *= w;
        tmp[size_t(n - 1 - i)] *= w;
    }
    std::array<double, kOrder + 1> r{};
    for (int k = 0; k <= kOrder; ++k)
        r[size_t(k)] = sumProducts(tmp.data(), tmp.data() + k, n - k);
    if (r[0] < 1e-12 * double(n))
        return false;
    r[0] *= 1.0 + 1e-7; // keeps the model stable on band-limited sound (MP3, resampled)
    a.fill(0);
    a[0] = 1;
    double err = r[0];
    for (int i = 1; i <= kOrder; ++i) {
        double acc = r[size_t(i)];
        for (int j = 1; j < i; ++j)
            acc += a[size_t(j)] * r[size_t(i - j)];
        const double k = -acc / err;
        for (int j = 1; j <= i / 2; ++j) {
            const double u = a[size_t(j)], v = a[size_t(i - j)];
            a[size_t(j)] = u + k * v;
            if (j != i - j)
                a[size_t(i - j)] = v + k * u;
        }
        a[size_t(i)] = k;
        err *= 1.0 - k * k;
        if (err <= 0)
            return false;
    }
    return true;
}

// Fills x[s, s+len) from the sound on both sides (needs `ctx` samples before and after).
void interpolate(float* x, int64_t s, int64_t len, int64_t ctx, std::vector<float>& tmp)
{
    const float left = x[s - 1], right = x[s + len];
    for (int64_t i = 0; i < len; ++i)
        x[s + i] = left + (right - left) * float(i + 1) / float(len + 1);
    float known = 0;
    for (int64_t i = 1; i <= ctx; ++i)
        known = std::max({known, std::abs(x[s - i]), std::abs(x[s + len - 1 + i])});
    std::array<double, kOrder + 1> a;
    std::vector<double> d(static_cast<size_t>(len)), chol(size_t(len) * (kOrder + 1));
    const std::vector<float> line(x + s, x + s + len);
    for (int pass = 0; pass < 3; ++pass) {
        if (!fitAr(x + s - ctx, 2 * ctx + len, a, tmp))
            return;
        std::array<double, kOrder + 1> b{};
        for (int k = 0; k <= kOrder; ++k)
            for (int l = 0; l + k <= kOrder; ++l)
                b[size_t(k)] += a[size_t(l)] * a[size_t(l + k)];
        for (int64_t i = 0; i < len; ++i) {
            double v = 0;
            for (int k = -kOrder; k <= kOrder; ++k)
                if (i + k < 0 || i + k >= len)
                    v -= b[size_t(std::abs(k))] * x[s + i + k];
            d[size_t(i)] = v;
        }
        // Banded Cholesky: chol[i][k] = L(i, i - k)
        const auto L = [&chol](int64_t i, int64_t k) -> double& { return chol[size_t(i * (kOrder + 1) + k)]; };
        for (int64_t i = 0; i < len; ++i)
            for (int64_t k = std::min<int64_t>(kOrder, i); k >= 0; --k) {
                double v = b[size_t(k)];
                const int64_t j = i - k;
                for (int64_t m = std::max<int64_t>({0, i - kOrder, j - kOrder}); m < j; ++m)
                    v -= L(i, i - m) * L(j, j - m);
                L(i, k) = k == 0 ? std::sqrt(std::max(v, 1e-12)) : v / L(j, 0);
            }
        for (int64_t i = 0; i < len; ++i) {
            for (int64_t k = 1; k <= std::min<int64_t>(kOrder, i); ++k)
                d[size_t(i)] -= L(i, k) * d[size_t(i - k)];
            d[size_t(i)] /= L(i, 0);
        }
        for (int64_t i = len - 1; i >= 0; --i) {
            for (int64_t k = 1; k <= kOrder && i + k < len; ++k)
                d[size_t(i)] -= L(i + k, k) * d[size_t(i + k)];
            d[size_t(i)] /= L(i, 0);
        }
        for (int64_t i = 0; i < len; ++i)
            x[s + i] = float(d[size_t(i)]);
    }
    for (int64_t i = 0; i < len; ++i)
        if (!(std::abs(x[s + i]) <= known * 1.1f)) { // never higher than the sound around it
            std::copy(line.begin(), line.end(), x + s);
            return;
        }
}

struct Found {
    int64_t start, len; // buffer
    double score;
};

double rmsOf(const float* x, int64_t n)
{
    return std::sqrt(sumProducts(x, x, n) / double(std::max<int64_t>(1, n)));
}

// Searches buf[from, to); buf has at least `margin` samples on both sides.
void searchPart(std::vector<float>& buf, int64_t from, int64_t to, int64_t margin, int rate, std::vector<Found>& out,
                std::atomic<bool>* cancel)
{
    const double minScore = clickScoreFor(10);
    const int64_t hop = rate / 20, side = rate / 20, bin = std::max(1, rate / 500);
    const int64_t gap = std::max(3, rate / 4000), pad = std::max(1, rate / 48000);
    const int64_t around = rate / 250;
    const int64_t maxLen = int64_t(kClickMaxMs * 0.001 * rate), ctx = std::min<int64_t>(margin - maxLen - side - hop, rate / 45);
    std::vector<float> tmp, ef, eb, m, med;
    std::vector<float> keep;
    std::array<double, kOrder + 1> a;
    for (int64_t s = from; s < to; s += hop) {
        if (cancel && cancel->load())
            return;
        const int64_t e = std::min(to, s + hop);
        const int64_t w0 = s - side, n = e + side - w0;
        std::vector<std::pair<int64_t, int64_t>> skip; // events looked at that are no clicks
        for (int iter = 0; iter < 60; ++iter) {
            if (!fitAr(&buf[size_t(w0)], n, a, tmp))
                break;
            ef.assign(size_t(n), 0.0f);
            eb.assign(size_t(n), 0.0f);
            const float* x = &buf[size_t(w0)];
            for (int k = 0; k <= kOrder; ++k) {
                const float c = float(a[size_t(k)]);
                float *f = ef.data(), *g = eb.data();
                for (int64_t i = 0; i < n; ++i) f[i] += c * x[i - k];
                for (int64_t i = 0; i < n; ++i) g[i] += c * x[i + k];
            }
            m.resize(size_t(n));
            for (int64_t i = 0; i < n; ++i)
                m[size_t(i)] = std::min(std::abs(ef[size_t(i)]), std::abs(eb[size_t(i)]));
            med.clear();
            for (int64_t i = 0; i < n; i += 3)
                med.push_back(std::abs(ef[size_t(i)]));
            std::nth_element(med.begin(), med.begin() + long(med.size() / 2), med.end());
            const double sigma = std::max(double(med[med.size() / 2]) / 0.6745, 1e-6);
            for (const auto& [p, q] : skip)
                for (int64_t i = std::max<int64_t>(0, p - w0); i < std::min(n, q - w0); ++i)
                    m[size_t(i)] = 0;

            std::vector<float> bins(size_t(n / bin + 1), 0.0f);
            for (int64_t i = 0; i < n; ++i)
                bins[size_t(i / bin)] = std::max(bins[size_t(i / bin)], m[size_t(i)]);

            bool repaired = false;
            while (true) {
                const auto first = m.begin() + (s - w0), last = m.begin() + (e - w0);
                const auto top = std::max_element(first, last);
                const double peak = *top;
                const int64_t pi = top - m.begin();
                if (peak < 5e-4)
                    break;
                // What else happens around it: the 4th highest of the 2 ms pieces. Voices, strings and
                // synthetic waves have regular pulses of their own; a click stands alone.
                std::array<float, 4> high{};
                for (int64_t k = 0; k < int64_t(bins.size()); ++k) {
                    if ((k + 2) * bin > pi - around && (k - 1) * bin < pi + around)
                        continue;
                    if (bins[size_t(k)] > high[3]) {
                        high[3] = bins[size_t(k)];
                        std::sort(high.begin(), high.end(), std::greater<>());
                    }
                }
                // Extent: as long as the prediction misses by more than the sound's own pulses
                const double thr = std::max({4.0 * sigma, 0.7 * double(high[3]), peak * 0.004});
                int64_t p = pi, q = pi + 1;
                for (int64_t i = pi - 1; i >= 0 && p - i <= gap; --i)
                    if (m[size_t(i)] > thr) p = i;
                for (int64_t i = pi + 1; i < n && i - q < gap; ++i)
                    if (m[size_t(i)] > thr) q = i + 1;
                const double score = 20.0 * std::log10(peak / std::max({4.0 * sigma, double(high[3]), 1e-5}));
                if (score < minScore)
                    break; // the highest one: nothing more here
                p = p + w0 - pad;
                q = q + w0 + pad;
                bool ok = q - p <= maxLen;
                // Joined with one found just before it
                double joined = score;
                for (const Found& f : out)
                    if (ok && f.start < q + gap && f.start + f.len + gap > p) {
                        p = std::min(p, f.start);
                        q = std::max(q, f.start + f.len);
                        joined = std::max(joined, f.score);
                        ok = q - p <= maxLen;
                    }
                if (ok) {
                    keep.assign(buf.begin() + long(p), buf.begin() + long(q));
                    interpolate(buf.data(), p, q - p, ctx, tmp);
                    double change = 0;
                    for (int64_t i = p; i < q; ++i)
                        change = std::max(change, double(std::abs(keep[size_t(i - p)] - buf[size_t(i)])));
                    // The start (or the end) of a sound, such as a drum or a clap: the sound after it is
                    // much louder than before. That is music, not a click.
                    const int64_t look = rate / 80; // longer than one period of a voice
                    const double before = rmsOf(&buf[size_t(p - look)], look), after = rmsOf(&buf[size_t(q)], look);
                    const bool onset = std::max(before, after) > 3.0 * std::min(before, after) && std::max(before, after) > 0.1 * change;
                    ok = change > 1e-3 && !onset;
                    if (!ok)
                        std::copy(keep.begin(), keep.end(), buf.begin() + long(p));
                }
                if (ok) {
                    std::erase_if(out, [&](const Found& f) { return f.start < q && f.start + f.len > p; });
                    out.push_back({p, q - p, joined});
                    repaired = true;
                    break; // the model again, without the click
                }
                // No click: leave it, look at the next highest
                const int64_t guard = kOrder;
                skip.push_back({p - guard, q + guard});
                for (int64_t i = std::max<int64_t>(0, p - guard - w0); i < std::min(n, q + guard - w0); ++i)
                    m[size_t(i)] = 0;
            }
            if (!repaired)
                break;
        }
    }
}

struct Task {
    int source;
    SourcePtr src;
    std::shared_ptr<const SourceRepairs> rep;
    int channel;
    int64_t from, to;
};

} // namespace

double clickScoreFor(int sensitivity)
{
    // 1: 26 dB … 5: 14 dB … 10: 5 dB
    const int s = std::clamp(sensitivity, 1, 10);
    return s <= 5 ? 26.0 - 3.0 * (s - 1) : 14.0 - 1.8 * (s - 5);
}

std::vector<Click> findClicks(const RenderPlan& plan, int rate, int64_t a, int64_t b, std::atomic<int>* progress, std::atomic<bool>* cancel)
{
    // The parts of the sources heard in the range (a part used twice is searched once)
    std::map<int, std::vector<std::pair<int64_t, int64_t>>> ranges;
    std::map<int, const RenderPlan::Item*> any;
    for (const auto& it : plan.items()) {
        const int64_t from = std::max(a, it.start - it.pre), to = std::min(b, it.start + it.length + it.post);
        if (!it.src || from >= to)
            continue;
        ranges[it.sourceId].push_back({it.srcStart + from - it.start, it.srcStart + to - it.start});
        any[it.sourceId] = &it;
    }
    std::vector<Task> tasks;
    const int64_t part = int64_t(rate) * 8;
    for (auto& [id, v] : ranges) {
        std::sort(v.begin(), v.end());
        std::vector<std::pair<int64_t, int64_t>> joined;
        for (const auto& r : v) {
            if (!joined.empty() && r.first <= joined.back().second)
                joined.back().second = std::max(joined.back().second, r.second);
            else
                joined.push_back(r);
        }
        v = joined;
        const auto* it = any[id];
        for (const auto& r : v)
            for (int64_t t = std::max<int64_t>(0, r.first); t < std::min(r.second, it->src->frames); t += part)
                for (int c = 0; c < it->src->channels; ++c)
                    tasks.push_back({id, it->src, it->repairs, c, t, std::min({r.second, it->src->frames, t + part})});
    }

    std::vector<Click> clicks;
    std::mutex lock;
    std::atomic<size_t> next{0}, done{0};
    const auto worker = [&]() {
        const int64_t margin = rate / 5;
        std::vector<float> buf, orig;
        while (true) {
            const size_t k = next++;
            if (k >= tasks.size() || (cancel && cancel->load()))
                return;
            const Task& t = tasks[k];
            const int64_t n = t.to - t.from + 2 * margin, base = t.from - margin;
            buf.resize(size_t(n));
            readRepaired(*t.src, t.rep.get(), t.channel, base, n, buf.data());
            orig = buf;
            std::vector<Found> found;
            searchPart(buf, margin, n - margin, margin, rate, found, cancel);
            {
                std::lock_guard g(lock);
                for (const Found& f : found) {
                    Click c;
                    c.source = t.source;
                    c.patch.channel = t.channel;
                    const int64_t s = std::max<int64_t>(f.start, -base), e = std::min(f.start + f.len, t.src->frames - base);
                    if (e <= s)
                        continue;
                    c.patch.start = base + s;
                    c.patch.samples.assign(buf.begin() + long(s), buf.begin() + long(e));
                    double top = 0;
                    int64_t where = s;
                    for (int64_t i = s; i < e; ++i)
                        if (std::abs(orig[size_t(i)] - buf[size_t(i)]) > top) {
                            top = std::abs(orig[size_t(i)] - buf[size_t(i)]);
                            where = i;
                        }
                    c.at = base + where; // source frame for now
                    c.scoreDb = f.score;
                    c.levelDb = top > 0 ? 20.0 * std::log10(top) : -200.0;
                    clicks.push_back(std::move(c));
                }
            }
            ++done;
            if (progress)
                *progress = int(done.load() * 1000 / tasks.size());
        }
    };
    std::vector<std::thread> pool;
    for (unsigned i = 0; i < std::max(1u, std::thread::hardware_concurrency()); ++i)
        pool.emplace_back(worker);
    for (auto& t : pool)
        t.join();

    // Source frames to timeline frames (the first place that uses them)
    std::erase_if(clicks, [&](Click& c) {
        for (size_t i = 0; i < plan.items().size(); ++i) {
            const auto& it = plan.items()[i];
            const int64_t t = it.start + c.at - it.srcStart;
            if (it.sourceId != c.source || !it.src || t < std::max(a, it.start - it.pre) || t >= std::min(b, it.start + it.length + it.post))
                continue;
            c.levelDb += 20.0 * std::log10(std::max(1e-6, it.gain));
            c.at = t;
            return false;
        }
        return true;
    });
    std::sort(clicks.begin(), clicks.end(), [](const Click& x, const Click& y) {
        return x.at != y.at ? x.at < y.at : x.patch.channel < y.patch.channel;
    });
    return clicks;
}

} // namespace tc
