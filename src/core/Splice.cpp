// SPDX-License-Identifier: GPL-3.0-only
#include "Splice.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace tc {

namespace {

float dot(const float* a, const float* b, int n)
{
    float s0 = 0, s1 = 0, s2 = 0, s3 = 0;
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        s0 += a[i] * b[i];
        s1 += a[i + 1] * b[i + 1];
        s2 += a[i + 2] * b[i + 2];
        s3 += a[i + 3] * b[i + 3];
    }
    for (; i < n; ++i)
        s0 += a[i] * b[i];
    return s0 + s1 + s2 + s3;
}

// A stretch of the input in memory, also at a quarter or so of the rate for the search
class Window {
public:
    Window(const SpliceJob& job) : m_job(job), q(std::max(1, job.rate / 12000)), m_size((job.rate * 3 / q) * q)
    {
        for (int c = 0; c < job.channels; ++c) {
            full[c].resize(size_t(m_size));
            low[c].resize(size_t(m_size / q));
        }
        m_sum.resize(size_t(m_size / q + 1));
    }
    void need(int64_t a, int64_t b)
    {
        if (a >= start && b <= start + m_size && m_loaded)
            return;
        start = a - m_job.rate / 10;
        float* p[2] = {full[0].data(), full[1].data()};
        m_job.read(start, m_size, p);
        const int n = m_size / q;
        for (int c = 0; c < m_job.channels; ++c)
            for (int k = 0; k < n; ++k) {
                float s = 0;
                for (int i = 0; i < q; ++i)
                    s += full[c][size_t(k * q + i)];
                low[c][size_t(k)] = s / float(q);
            }
        m_sum[0] = 0;
        for (int k = 0; k < n; ++k) {
            double e = 0;
            for (int c = 0; c < m_job.channels; ++c)
                e += double(low[c][size_t(k)]) * low[c][size_t(k)];
            m_sum[size_t(k + 1)] = m_sum[size_t(k)] + e;
        }
        m_loaded = true;
    }
    double energy(int k, int n) const { return std::max(0.0, m_sum[size_t(k + n)] - m_sum[size_t(k)]); }
    double meanEnergy(int n) const { return m_sum.back() * n / double(m_sum.size() - 1); }
    float at(int c, int64_t f) const { return full[c][size_t(f - start)]; }

    std::vector<float> full[2], low[2];
    int64_t start = 0;

private:
    const SpliceJob& m_job;

public:
    const int q;

private:
    const int m_size;
    bool m_loaded = false;
    std::vector<double> m_sum;
};

} // namespace

bool spliceSpeed(const SpliceJob& job, float* out, int stride, std::atomic<int64_t>* ready, std::atomic<bool>* cancel)
{
    Window w(job);
    const int q = w.q, ch = job.channels;
    const auto ms = [&](double x) { return int(std::lround(x * job.rate / 1000.0 / q)); }; // in steps of q frames
    const int fadeQ = ms(10), minJump = ms(4), maxJump = ms(25), late = ms(20), lateAfter = ms(15), hop = std::max(1, ms(4));
    const double speed = double(job.to - job.from) / double(job.length);
    int64_t op = 0, ip = job.from - job.before; // next frame out, and where it is read
    const int64_t partOut = job.before, endOut = job.before + job.length, total = endOut + job.after;

    const auto copy = [&](int64_t until) {
        while (op < until) {
            const int n = int(std::min<int64_t>(until - op, job.rate));
            w.need(ip, ip + n);
            for (int c = 0; c < ch; ++c)
                for (int i = 0; i < n; ++i)
                    out[(op + i) * stride + c] = w.at(c, ip + i);
            op += n;
            ip += n;
        }
        if (ready)
            *ready = op;
    };
    copy(partOut);
    while (op < endOut) {
        if (cancel && *cancel)
            return false;
        // How far the input is behind where it should be (faster: grows, and a piece is left out)
        const double behind = double(job.from) + double(op - partOut) * speed - double(ip);
        const int64_t rest = endOut - op;
        const int64_t atEnd = job.to - (ip + rest); // the jump that is still missing when nothing else is joined
        const bool last = std::llabs(atEnd) <= int64_t(maxJump) * q;
        if (last && atEnd == 0) {
            copy(endOut);
            break;
        }
        const int dir = last ? (atEnd > 0 ? 1 : -1) : (speed > 1 ? 1 : -1);
        const int fade = int(std::min<int64_t>(int64_t(fadeQ) * q, rest));
        // Look from here to where it would be 20 ms out of time (or half a second)
        int64_t horizon = last ? rest - fade : int64_t((double(late) * q - behind * dir) / std::abs(speed - 1.0));
        horizon = std::clamp<int64_t>(horizon, 0, std::min<int64_t>(job.rate / 2, rest - fade));
        w.need(ip - (maxJump + 4) * q, ip + horizon + fade + (maxJump + 8) * q);
        const double ref = w.meanEnergy(fadeQ) + 1e-9;
        const int base = int((ip - w.start) / q);
        double best = 1e30;
        int64_t bestAt = 0;
        int bestJump = 0;
        const int blocks = int(horizon / q);
        for (int t = 0; t <= blocks; t += hop) {
            const double err = (behind * dir + double(t) * q * std::abs(speed - 1.0)) / q; // positive: due
            const int a = base + t;
            const double ex = w.energy(a, fadeQ);
            int j0 = minJump, j1 = maxJump;
            if (last)
                j0 = j1 = int(std::llabs(atEnd) / q);
            for (int j = j0; j <= j1; ++j) {
                const double after = err - j;
                if (!last && std::abs(after) > lateAfter)
                    continue;
                const int b = a + dir * j;
                const double ey = w.energy(b, fadeQ);
                double c = 0;
                for (int k = 0; k < ch; ++k)
                    c += double(dot(&w.low[k][size_t(a)], &w.low[k][size_t(b)], fadeQ));
                const double diff = std::max(0.0, ex + ey - 2 * c);
                double cost = std::min(diff / (ex + ey + 1e-12), diff / (2 * ref));
                if (cost >= best)
                    continue;
                // A burst inside the piece would be lost, or heard twice
                const int lo = std::min(a, b), hi = std::max(a, b) + fadeQ, part = std::max(1, fadeQ / 4);
                double top = 0;
                for (int k = lo; k + part <= hi; k += part)
                    top = std::max(top, w.energy(k, part));
                cost += 0.4 * std::clamp((top - std::max(ex, ey)) / ref, 0.0, 1.0);
                if (!last)
                    cost += 0.03 * (after * after) / double(lateAfter * lateAfter) + 0.02 * double(minJump) / j;
                if (cost < best) {
                    best = cost;
                    bestAt = int64_t(t) * q;
                    bestJump = j;
                }
            }
        }
        if (best > 1e29) { // cannot happen while the limits above fit together; keeps the time right in any case
            bestAt = horizon;
            bestJump = std::clamp(int(std::lround((behind * dir + double(horizon) * std::abs(speed - 1.0)) / q)), minJump, maxJump);
        }
        copy(op + bestAt);
        // To the frame, at the full rate
        int64_t jump = last ? atEnd : int64_t(dir) * bestJump * q;
        const auto corr = [&](int64_t j, double* xx, double* yy) {
            double c = 0, x = 0, y = 0;
            for (int k = 0; k < ch; ++k) {
                const float* a = &w.full[k][size_t(ip - w.start)];
                const float* b = &w.full[k][size_t(ip + j - w.start)];
                c += double(dot(a, b, fade));
                x += double(dot(a, a, fade));
                y += double(dot(b, b, fade));
            }
            *xx = x;
            *yy = y;
            return c;
        };
        double x, y;
        if (!last) {
            double top = -1e30;
            const int64_t around = jump;
            for (int64_t j = around - q; j <= around + q; ++j) {
                const double c = corr(j, &x, &y), like = 2 * c / (x + y + 1e-20);
                if (like > top) {
                    top = like;
                    jump = j;
                }
            }
        }
        const double c = corr(jump, &x, &y);
        const double rho = std::clamp(c / std::sqrt(x * y + 1e-30), 0.0, 1.0);
        for (int i = 0; i < fade; ++i) {
            const double g = 0.5 - 0.5 * std::cos(std::numbers::pi * (i + 0.5) / fade), h = 1.0 - g;
            const double level = 1.0 / std::sqrt(g * g + h * h + 2 * rho * g * h); // the loudness stays, alike or not
            for (int k = 0; k < ch; ++k)
                out[(op + i) * stride + k] = float(level * (h * w.at(k, ip + i) + g * w.at(k, ip + jump + i)));
        }
        op += fade;
        ip += jump + fade;
        if (ready)
            *ready = op;
    }
    ip = job.to;
    copy(total);
    return true;
}

} // namespace tc
