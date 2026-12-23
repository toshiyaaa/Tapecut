// SPDX-License-Identifier: GPL-3.0-only
#include "Declick.h"

#include "Fft.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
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

// The parts of the sources heard in the range (a part used twice is searched once), in pieces
std::vector<Task> tasksFor(const RenderPlan& plan, int64_t a, int64_t b, int64_t part)
{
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
    for (auto& [id, v] : ranges) {
        std::sort(v.begin(), v.end());
        std::vector<std::pair<int64_t, int64_t>> joined;
        for (const auto& r : v) {
            if (!joined.empty() && r.first <= joined.back().second)
                joined.back().second = std::max(joined.back().second, r.second);
            else
                joined.push_back(r);
        }
        const auto* it = any[id];
        for (const auto& r : joined)
            for (int64_t t = std::max<int64_t>(0, r.first); t < std::min(r.second, it->src->frames); t += part)
                for (int c = 0; c < it->src->channels; ++c)
                    tasks.push_back({id, it->src, it->repairs, c, t, std::min({r.second, it->src->frames, t + part})});
    }
    return tasks;
}

// Reads each piece with `margin` more on both sides (orig) and lets `search` change it (buf).
template <typename Search>
std::vector<Click> searchAll(const RenderPlan& plan, int64_t a, int64_t b, int64_t part, int64_t margin, Click::Kind kind,
                             const Search& search, std::atomic<int>* progress, std::atomic<bool>* cancel, int already)
{
    const std::vector<Task> tasks = tasksFor(plan, a, b, part);
    std::vector<Click> clicks;
    std::mutex lock;
    std::atomic<size_t> next{0}, done{0};
    const auto worker = [&]() {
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
            search(buf, margin, n - margin, found);
            {
                std::lock_guard g(lock);
                for (const Found& f : found) {
                    Click c;
                    c.kind = kind;
                    c.source = t.source;
                    c.patch.channel = t.channel;
                    const int64_t s = std::max<int64_t>(f.start, -base), e = std::min(f.start + f.len, t.src->frames - base);
                    if (e <= s)
                        continue;
                    c.patch.start = base + s;
                    c.patch.samples.assign(buf.begin() + long(s), buf.begin() + long(e));
                    if (t.rep && t.rep->hasDc()) // patches are kept with the offset in
                        for (int64_t i = s; i < e; ++i)
                            c.patch.samples[size_t(i - s)] += t.rep->dcAt(t.channel, base + i);
                    double top = 0;
                    int64_t where = s;
                    for (int64_t i = s; i < e; ++i) {
                        const double v = std::abs(orig[size_t(i)] - (kind == Click::Kind::Hit ? 0.0f : buf[size_t(i)]));
                        if (v > top) {
                            top = v;
                            where = i;
                        }
                    }
                    c.at = base + where; // source frame for now
                    c.scoreDb = f.score;
                    c.levelDb = top > 0 ? 20.0 * std::log10(top) : -200.0;
                    clicks.push_back(std::move(c));
                }
            }
            ++done;
            if (progress)
                *progress = already + int(done.load() * 500 / tasks.size()); // the two searches are half each
        }
    };
    std::vector<std::thread> pool;
    for (unsigned i = 0; i < std::max(1u, std::thread::hardware_concurrency()); ++i)
        pool.emplace_back(worker);
    for (auto& t : pool)
        t.join();

    // Source frames to timeline frames (the first place that uses them)
    std::erase_if(clicks, [&](Click& c) {
        for (const auto& it : plan.items()) {
            const int64_t t = it.start + c.at - it.srcStart;
            if (it.sourceId != c.source || !it.src || t < std::max(a, it.start - it.pre) || t >= std::min(b, it.start + it.length + it.post))
                continue;
            c.levelDb += 20.0 * std::log10(std::max(1e-6, it.gain));
            c.at = t;
            return false;
        }
        return true;
    });
    return clicks;
}

void sortByTime(std::vector<Click>& v)
{
    std::sort(v.begin(), v.end(), [](const Click& x, const Click& y) {
        return x.at != y.at ? x.at < y.at : x.patch.channel < y.patch.channel;
    });
}

// ---- Hits

// Brings x[s, e) down, frequency by frequency, to the sound just before and after it. The
// result goes to y; both ends are blended over `fade` samples outside the range.
void reduceHit(const std::vector<float>& x, std::vector<float>& y, int64_t s, int64_t e, int64_t fade, int rate)
{
    int n = 256;
    while (n < rate / 50)
        n *= 2;
    const int hop = n / 4, bins = n / 2 + 1;
    const int64_t around = rate * 3 / 10, size = int64_t(x.size());
    std::vector<double> w(static_cast<size_t>(n)), frame(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i)
        w[size_t(i)] = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * i / n);
    Fft fft(n);
    std::vector<std::complex<double>> spec(static_cast<size_t>(bins));
    const auto analyse = [&](int64_t p) {
        for (int i = 0; i < n; ++i)
            frame[size_t(i)] = p + i >= 0 && p + i < size ? double(x[size_t(p + i)]) * w[size_t(i)] : 0.0;
        fft.forwardReal(frame.data(), spec.data());
    };
    // What each frequency usually has there: a high percentile, so that a voice keeps its strength
    const auto usual = [&](int64_t from, int64_t to) {
        std::vector<std::vector<float>> all(static_cast<size_t>(bins));
        for (int64_t p = from; p + n <= to; p += hop) {
            analyse(p);
            for (int k = 0; k < bins; ++k)
                all[size_t(k)].push_back(float(std::norm(spec[size_t(k)])));
        }
        std::vector<double> out(static_cast<size_t>(bins), 0.0);
        for (int k = 0; k < bins; ++k)
            if (auto& v = all[size_t(k)]; !v.empty()) {
                const auto m = v.begin() + long(v.size() * 7 / 10);
                std::nth_element(v.begin(), m, v.end());
                out[size_t(k)] = *m;
            }
        return out;
    };
    const auto before = usual(s - around, s), after = usual(e, e + around);
    const int64_t o0 = s - fade, o1 = e + fade;
    std::vector<double> sum(size_t(o1 - o0), 0.0), norm(size_t(o1 - o0), 0.0);
    for (int64_t p = o0 - n + hop; p < o1; p += hop) {
        analyse(p);
        const double u = std::clamp(double(p + n / 2 - s) / double(std::max<int64_t>(1, e - s)), 0.0, 1.0);
        for (int k = 0; k < bins; ++k) {
            const double have = std::norm(spec[size_t(k)]);
            const double want = 1.5 * ((1.0 - u) * before[size_t(k)] + u * after[size_t(k)]);
            if (have > want)
                spec[size_t(k)] *= std::sqrt(want / have);
        }
        fft.inverseReal(spec.data(), frame.data());
        for (int i = 0; i < n; ++i)
            if (const int64_t o = p + i - o0; o >= 0 && o < o1 - o0) {
                sum[size_t(o)] += frame[size_t(i)] * w[size_t(i)];
                norm[size_t(o)] += w[size_t(i)] * w[size_t(i)];
            }
    }
    for (int64_t i = std::max<int64_t>(0, o0); i < std::min(size, o1); ++i) {
        const double v = sum[size_t(i - o0)] / std::max(1e-9, norm[size_t(i - o0)]);
        const double m = std::min({1.0, double(i - o0 + 1) / double(fade + 1), double(o1 - i) / double(fade + 1)});
        y[size_t(i)] = float(m * v + (1.0 - m) * double(y[size_t(i)]));
    }
}

// Searches x[from, to) and writes the reduced sound to y (a copy of x).
void searchHits(const std::vector<float>& x, std::vector<float>& y, int64_t from, int64_t to, int rate, std::vector<Found>& out,
                std::atomic<bool>* cancel)
{
    const int64_t h = std::max(1, rate / 400); // 2.5 ms
    const int64_t blocks = int64_t(x.size()) / h;
    std::vector<float> p(size_t(blocks), 0.0f);
    for (int64_t k = 0; k < blocks; ++k)
        for (int64_t i = k * h; i < (k + 1) * h; ++i)
            p[size_t(k)] = std::max(p[size_t(k)], std::abs(x[size_t(i)]));
    const auto top = [&](int64_t a, int64_t b) { // highest of the blocks [a, b)
        float t = 0;
        for (int64_t k = std::max<int64_t>(0, a); k < std::min(b, blocks); ++k)
            t = std::max(t, p[size_t(k)]);
        return t;
    };
    std::vector<int64_t> peaks;
    for (int64_t k = from / h; k < std::min(blocks, (to + h - 1) / h); ++k)
        if (p[size_t(k)] > 0.0158f && k * h >= from && k * h < to && top(k - 20, k) < p[size_t(k)] && top(k + 1, k + 21) <= p[size_t(k)])
            peaks.push_back(k);
    std::sort(peaks.begin(), peaks.end(), [&p](int64_t a, int64_t b) { return p[size_t(a)] > p[size_t(b)]; });
    const int64_t fade = rate / 200;
    std::vector<float> ref;
    for (const int64_t k : peaks) {
        if (cancel && cancel->load())
            return;
        const float peak = p[size_t(k)];
        // How loud it is around: 90 % of the 10 ms pieces within two seconds are below this
        ref.clear();
        for (int64_t j = k - 800; j < k + 800; j += 4)
            if ((j + 4 <= k - 24 || j >= k + 120) && j >= 0 && j + 4 <= blocks)
                ref.push_back(top(j, j + 4));
        if (ref.empty())
            continue;
        const auto m = ref.begin() + long(ref.size() * 9 / 10);
        std::nth_element(ref.begin(), m, ref.end());
        const float usual = std::max(*m, 0.003f);
        const double score = 20.0 * std::log10(double(peak / usual));
        if (score < hitScoreFor(10))
            continue;
        // Extent
        int64_t s = k, e = k + 1;
        const float low = std::max(usual, peak * 0.03f);
        while (k - s < 24 && s > 1 && top(s - 2, s) > low)
            --s;
        const int64_t rise0 = s;
        while (e - k < 120 && e + 4 < blocks && top(e, e + 4) > std::max(usual, peak * 0.01f))
            ++e;
        // Sudden, and gone at once: a syllable swells and stays
        int64_t first = rise0;
        while (first < k && p[size_t(first)] < std::max(peak * 0.1f, usual))
            ++first;
        int64_t loud = 0;
        for (int64_t j = s; j < e; ++j)
            loud += top(j - 1, j + 2) > std::max(peak * 0.25f, usual * 1.26f);
        if (k - first > 8 || loud > 32)
            continue;
        int64_t a = std::max<int64_t>((s - 1) * h, 0), b = std::min((e + 1) * h, int64_t(x.size()));
        for (const Found& f : out) { // next to one found already
            if (f.start < k * h + h && f.start + f.len > k * h)
                a = b;
            else if (f.start + f.len <= k * h)
                a = std::max(a, f.start + f.len + fade);
            else
                b = std::min(b, f.start - fade);
        }
        if (b - a < h)
            continue;
        reduceHit(x, y, a, b, fade, rate);
        out.push_back({a - fade, b - a + 2 * fade, score});
    }
}

} // namespace

double clickScoreFor(int sensitivity)
{
    // 1: 26 dB … 5: 14 dB … 10: 5 dB
    const int s = std::clamp(sensitivity, 1, 10);
    return s <= 5 ? 26.0 - 3.0 * (s - 1) : 14.0 - 1.8 * (s - 5);
}

double hitScoreFor(int sensitivity)
{
    // 1: 20 dB … 5: 10 dB … 10: 5 dB above the sound around it
    const int s = std::clamp(sensitivity, 1, 10);
    return s <= 5 ? 20.0 - 2.5 * (s - 1) : 10.0 - 1.0 * (s - 5);
}

std::vector<Click> findClicks(const RenderPlan& plan, int rate, int64_t a, int64_t b, std::atomic<int>* progress, std::atomic<bool>* cancel)
{
    const int64_t margin = rate / 5;
    auto clicks = searchAll(plan, a, b, int64_t(rate) * 8, margin, Click::Kind::Needle,
                            [&](std::vector<float>& buf, int64_t from, int64_t to, std::vector<Found>& found) {
                                searchPart(buf, from, to, margin, rate, found, cancel);
                            }, progress, cancel, 0);
    sortByTime(clicks);
    return clicks;
}

std::vector<Click> findHits(const RenderPlan& plan, int rate, int64_t a, int64_t b, const std::vector<Click>& needles,
                            std::atomic<int>* progress, std::atomic<bool>* cancel)
{
    auto have = std::make_shared<RepairMap>();
    for (const auto& it : plan.items())
        if (it.repairs)
            (*have)[it.sourceId] = it.repairs;
    const RenderPlan clean = plan.withRepairs(addRepairs(have, {}, patchesFor(needles)));
    auto hits = searchAll(clean, a, b, int64_t(rate) * 20, int64_t(rate) * 5 / 2, Click::Kind::Hit,
                          [&](std::vector<float>& buf, int64_t from, int64_t to, std::vector<Found>& found) {
                              const std::vector<float> x = buf;
                              searchHits(x, buf, from, to, rate, found, cancel);
                          }, progress, cancel, 500);
    sortByTime(hits);
    return hits;
}

std::vector<std::vector<size_t>> wantedPlaces(const std::vector<Click>& clicks, const PeakChoice& choice, int rate)
{
    const auto clear = [&](const Click& c) {
        if (c.kind == Click::Kind::Hit)
            return c.scoreDb >= hitScoreFor(choice.sensitivity);
        return c.scoreDb >= clickScoreFor(choice.sensitivity) && double(c.patch.samples.size()) * 1000.0 / rate <= choice.maxMs + 0.05;
    };
    std::vector<std::vector<size_t>> out;
    for (size_t i = 0; i < clicks.size(); ++i) {
        const Click& c = clicks[i];
        const bool hit = c.kind == Click::Kind::Hit;
        if (!(hit ? choice.hits : choice.needles) || (!hit && !clear(c)))
            continue;
        bool same = false;
        for (size_t k = out.size(); k-- > 0 && !same;) {
            const Click& o = clicks[out[k][0]];
            if (c.at - o.at > rate / 50)
                break;
            same = out[k].size() == 1 && o.kind == c.kind && o.source == c.source && o.patch.channel != c.patch.channel &&
                   c.at - o.at <= (hit ? rate / 50 : rate / 500);
            if (same)
                out[k].push_back(i);
        }
        if (!same)
            out.push_back({i});
    }
    // A hit reaches both channels: clear in one is enough
    std::erase_if(out, [&](const auto& g) { return std::none_of(g.begin(), g.end(), [&](size_t i) { return clear(clicks[i]); }); });
    return out;
}

std::map<int, std::vector<RepairPatch>> patchesFor(const std::vector<Click>& clicks)
{
    std::map<int, std::vector<RepairPatch>> out;
    for (const Click& c : clicks)
        if (c.kind == Click::Kind::Hit)
            out[c.source].push_back(c.patch);
    for (const Click& c : clicks) {
        if (c.kind == Click::Kind::Hit)
            continue;
        std::vector<RepairPatch> left{c.patch};
        for (const Click& t : clicks) {
            if (t.kind != Click::Kind::Hit || t.source != c.source || t.patch.channel != c.patch.channel)
                continue;
            std::vector<RepairPatch> rest;
            for (const RepairPatch& p : left) {
                if (p.end() <= t.patch.start || p.start >= t.patch.end()) {
                    rest.push_back(p);
                    continue;
                }
                if (p.start < t.patch.start)
                    rest.push_back({p.channel, p.start, {p.samples.begin(), p.samples.begin() + long(t.patch.start - p.start)}});
                if (p.end() > t.patch.end())
                    rest.push_back({p.channel, t.patch.end(), {p.samples.begin() + long(t.patch.end() - p.start), p.samples.end()}});
            }
            left = std::move(rest);
        }
        for (RepairPatch& p : left)
            out[c.source].push_back(std::move(p));
    }
    return out;
}

} // namespace tc
