// SPDX-License-Identifier: GPL-3.0-only
#include "Analysis.h"

#include "Chain.h"
#include "Fft.h"

#include <QMutexLocker>

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <numeric>

namespace tc {

double LevelAnalyzer::Biquad::run(double x)
{
    const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
    x2 = x1; x1 = x; y2 = y1; y1 = y;
    return y;
}

LevelAnalyzer::LevelAnalyzer(int rate) : m_rate(rate)
{
    m_rmsCoef = std::exp(-1.0 / (0.3 * rate));
    m_corrCoef = std::exp(-1.0 / (0.3 * rate));
    // K-weighting for any rate (the BS.1770 filters re-derived from their analog prototypes).
    {
        const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        const double K = std::tan(std::numbers::pi * f0 / rate);
        const double Vh = std::pow(10.0, G / 20.0), Vb = std::pow(Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        Biquad s{(Vh + Vb * K / Q + K * K) / a0, 2.0 * (K * K - Vh) / a0, (Vh - Vb * K / Q + K * K) / a0,
                 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0};
        m_k[0][0] = m_k[1][0] = s;
    }
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773;
        const double K = std::tan(std::numbers::pi * f0 / rate);
        const double a0 = 1.0 + K / Q + K * K;
        Biquad s{1.0, -2.0, 1.0, 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0};
        m_k[0][1] = m_k[1][1] = s;
    }
    m_blockLen = rate / 10;
    m_scopeStep = std::max(1, rate / 6000);
}

void LevelAnalyzer::process(const float* L, const float* R, int n, int channels)
{
    QMutexLocker lock(&m_lock);
    m_channels = channels;
    const float* io[2] = {L, R};
    for (int c = 0; c < channels; ++c) {
        float pk = m_peak[c];
        double ms = m_ms[c];
        for (int i = 0; i < n; ++i) {
            const float a = std::abs(io[c][i]);
            pk = std::max(pk, a);
            ms = m_rmsCoef * ms + (1.0 - m_rmsCoef) * double(a) * a;
            if (a >= 0.99997f) // the top 16-bit step
                m_clip[c] = true;
        }
        m_peak[c] = pk;
        m_ms[c] = ms;
        // VU needle: y'' = wn^2 (|x| - y) - 2 zeta wn y'. Semi-implicit Euler at the audio rate is stable here.
        constexpr double wn = 13.19, zeta = 0.8;
        const double dt = 1.0 / m_rate;
        double y = m_vuPos[c], v = m_vuVel[c];
        for (int i = 0; i < n; ++i) {
            v += (wn * wn * (std::abs(double(io[c][i])) - y) - 2.0 * zeta * wn * v) * dt;
            y += v * dt;
        }
        m_vuPos[c] = y;
        m_vuVel[c] = v;
    }
    for (int i = 0; i < n; ++i) {
        double sum = 0;
        for (int c = 0; c < channels; ++c) {
            const double k = m_k[c][1].run(m_k[c][0].run(io[c][i]));
            sum += k * k;
        }
        m_blockSum += sum;
        if (++m_blockFill >= m_blockLen) {
            m_blocks.push_back(m_blockSum / double(m_blockLen));
            m_blockSum = 0;
            m_blockFill = 0;
            if (m_blocks.size() >= 4) { // 400 ms gating blocks, 75 % overlap
                const size_t e = m_blocks.size();
                m_gatedBlocks.push_back((m_blocks[e - 1] + m_blocks[e - 2] + m_blocks[e - 3] + m_blocks[e - 4]) / 4.0);
            }
            if (m_blocks.size() > 64)
                m_blocks.erase(m_blocks.begin(), m_blocks.begin() + 32);
        }
    }
    if (channels == 2) {
        for (int i = 0; i < n; ++i) {
            const double l = L[i], r = R[i];
            m_lr = m_corrCoef * m_lr + (1 - m_corrCoef) * l * r;
            m_ll = m_corrCoef * m_ll + (1 - m_corrCoef) * l * l;
            m_rr = m_corrCoef * m_rr + (1 - m_corrCoef) * r * r;
        }
    }
    for (int i = 0; i < n; ++i) {
        if (++m_scopeCount >= m_scopeStep) {
            m_scopeCount = 0;
            if (m_scope.size() < 8192) {
                m_scope.push_back(L[i]);
                m_scope.push_back(channels == 2 ? R[i] : L[i]);
            }
        }
    }
}

static double lufsOf(double meanSquare) { return meanSquare > 1e-20 ? -0.691 + 10.0 * std::log10(meanSquare) : -200.0; }

MeterSnapshot LevelAnalyzer::take()
{
    QMutexLocker lock(&m_lock);
    MeterSnapshot s;
    s.channels = m_channels;
    for (int c = 0; c < 2; ++c) {
        s.peak[c] = m_peak[c];
        s.rms[c] = float(std::sqrt(m_ms[c]));
        // Average of a rectified sine is 2/pi of its peak; scaled so a sine reads its RMS (as a VU meter does).
        s.vu[c] = float(std::max(0.0, m_vuPos[c]) * (std::numbers::pi / (2.0 * std::numbers::sqrt2)));
        s.clipped[c] = m_clip[c];
        m_peak[c] = 0;
        m_clip[c] = false;
    }
    const double den = std::sqrt(m_ll * m_rr);
    s.correlation = den > 1e-12 ? float(std::clamp(m_lr / den, -1.0, 1.0)) : 0.0f;
    const auto meanOfLast = [this](size_t k) {
        if (m_blocks.empty()) return 0.0;
        const size_t n = std::min(k, m_blocks.size());
        return std::accumulate(m_blocks.end() - long(n), m_blocks.end(), 0.0) / double(k);
    };
    s.momentaryLufs = m_blocks.size() >= 4 ? lufsOf(meanOfLast(4)) : -200.0;
    s.shortTermLufs = m_blocks.size() >= 30 ? lufsOf(meanOfLast(30)) : -200.0;
    // Integrated: absolute gate -70 LUFS, then relative gate -10 LU.
    double sum = 0;
    int count = 0;
    for (double b : m_gatedBlocks)
        if (lufsOf(b) > -70.0) { sum += b; ++count; }
    if (count > 0) {
        const double rel = lufsOf(sum / count) - 10.0;
        double sum2 = 0;
        int count2 = 0;
        for (double b : m_gatedBlocks)
            if (lufsOf(b) > -70.0 && lufsOf(b) > rel) { sum2 += b; ++count2; }
        s.integratedLufs = count2 > 0 ? lufsOf(sum2 / count2) : -200.0;
    }
    s.scope.swap(m_scope);
    m_scope.clear();
    return s;
}

void LevelAnalyzer::resetIntegrated()
{
    QMutexLocker lock(&m_lock);
    m_gatedBlocks.clear();
    m_blocks.clear();
    m_blockSum = 0;
    m_blockFill = 0;
}

RangeLevels measureRange(const RenderPlan& plan, const ChainParams& params, int rate, int64_t a, int64_t b,
                         std::atomic<int>* progress, std::atomic<bool>* cancel)
{
    RangeLevels r;
    r.channels = params.outChannels == 1 ? 1 : 2;
    if (b <= a)
        return r;
    LevelAnalyzer an(rate);
    constexpr int kChunk = 65536;
    std::vector<float> L(kChunk), R(kChunk);
    double sumSq = 0, sumL = 0, sumR = 0;
    float peak = 0;
    for (int64_t t = a; t < b; t += kChunk) {
        if (cancel && cancel->load())
            return r;
        const int n = int(std::min<int64_t>(kChunk, b - t));
        plan.render(t, n, L.data(), R.data());
        for (int i = 0; i < n; ++i) {
            sumL += L[size_t(i)];
            sumR += R[size_t(i)];
        }
        if (r.channels == 1) {
            for (int i = 0; i < n; ++i)
                L[size_t(i)] = params.monoMode == MonoMode::Mix ? 0.5f * (L[size_t(i)] + R[size_t(i)])
                               : params.monoMode == MonoMode::Left ? L[size_t(i)] : R[size_t(i)];
        }
        for (int i = 0; i < n; ++i) {
            const float l = L[size_t(i)], rr = r.channels == 2 ? R[size_t(i)] : l;
            sumSq += r.channels == 2 ? 0.5 * (double(l) * l + double(rr) * rr) : double(l) * l;
            peak = std::max({peak, std::abs(l), std::abs(rr)});
        }
        an.process(L.data(), R.data(), n, r.channels);
        if (progress)
            *progress = int((t + n - a) * 1000 / (b - a));
    }
    const double frames = double(b - a);
    r.dc[0] = sumL / frames;
    r.dc[1] = sumR / frames;
    r.rmsDb = sumSq > 0 ? 10.0 * std::log10(sumSq / frames) : -200.0;
    r.peakDb = peak > 0 ? 20.0 * std::log10(double(peak)) : -200.0;
    r.lufs = an.take().integratedLufs;
    return r;
}

BlockLevels scanBlocks(const RenderPlan& plan, const ChainParams& params, int rate, int64_t a, int64_t b,
                       std::atomic<int>* progress, std::atomic<bool>* cancel)
{
    BlockLevels out;
    out.blockFrames = std::max(1, rate / 100);
    out.start = a;
    if (b <= a)
        return out;
    // The chain up to the compressor
    auto p = std::make_shared<ChainParams>(params);
    p->compOn = p->limOn = p->drOn = p->deListen = false;
    p->masterGainDb = 0;
    Chain chain(rate);
    chain.setParams(p);
    const int latency = Chain::latencyFor(rate);
    const int64_t feedFrom = std::max<int64_t>(0, a - latency - rate); // a second to settle
    const int64_t feedTo = b + latency;
    const int64_t blocks = (b - a + out.blockFrames - 1) / out.blockFrames;
    out.peak.assign(size_t(blocks), 0.0f);
    out.ms.assign(size_t(blocks), 0.0f);
    out.peakAt.assign(size_t(blocks), a);
    std::vector<double> sums(size_t(blocks), 0.0);
    std::vector<int> counts(size_t(blocks), 0);
    constexpr int kChunk = 32768;
    std::vector<float> L(kChunk), R(kChunk);
    for (int64_t t = feedFrom; t < feedTo; t += kChunk) {
        if (cancel && cancel->load())
            return out;
        const int n = int(std::min<int64_t>(kChunk, feedTo - t));
        plan.render(t, n, L.data(), R.data()); // past the end: silence
        const int ch = chain.process(L.data(), R.data(), n);
        for (int i = 0; i < n; ++i) {
            const int64_t when = t + i - latency; // the input frame this output belongs to
            if (when < a || when >= b)
                continue;
            const size_t k = size_t((when - a) / out.blockFrames);
            const float l = L[size_t(i)], r = ch == 2 ? R[size_t(i)] : l;
            const float pk = std::max(std::abs(l), std::abs(r));
            if (pk > out.peak[k]) {
                out.peak[k] = pk;
                out.peakAt[k] = when;
            }
            sums[k] += 0.5 * (double(l) * l + double(r) * r);
            ++counts[k];
        }
        if (progress)
            *progress = int(std::clamp<int64_t>((t + n - feedFrom) * 1000 / std::max<int64_t>(1, feedTo - feedFrom), 0, 1000));
    }
    for (size_t k = 0; k < sums.size(); ++k)
        out.ms[k] = counts[k] ? float(sums[k] / counts[k]) : 0.0f;
    return out;
}

PeakFind findPeaks(const BlockLevels& bl, double standOutDb)
{
    PeakFind f;
    const int n = int(bl.peak.size());
    if (n == 0)
        return f;
    const auto db = [](double v) { return v > 1e-12 ? 20.0 * std::log10(v) : -240.0; };
    std::vector<double> pk(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i)
        pk[size_t(i)] = db(bl.peak[size_t(i)]);
    // Mean square around each block (about 0.4 s), by prefix sums
    std::vector<double> pre(size_t(n) + 1, 0.0);
    for (int i = 0; i < n; ++i)
        pre[size_t(i) + 1] = pre[size_t(i)] + bl.ms[size_t(i)];
    const int half = 20;
    std::vector<double> typical;
    for (int i = 0; i < n; ++i) {
        f.loudestDb = std::max(f.loudestDb, pk[size_t(i)]);
        if (bl.ms[size_t(i)] > 1e-6)
            typical.push_back(10.0 * std::log10(double(bl.ms[size_t(i)])));
    }
    if (!typical.empty()) {
        std::nth_element(typical.begin(), typical.begin() + long(typical.size() / 2), typical.end());
        f.typicalDb = typical[typical.size() / 2];
    }
    std::vector<char> isPeak(size_t(n), 0);
    for (int i = 0; i < n; ++i) {
        if (pk[size_t(i)] < -45.0)
            continue;
        const int lo = std::max(0, i - half), hi = std::min(n, i + half + 1);
        const double local = (pre[size_t(hi)] - pre[size_t(lo)]) / double(hi - lo);
        const double localDb = local > 1e-12 ? 10.0 * std::log10(local) : -240.0;
        if (pk[size_t(i)] - localDb < standOutDb)
            continue;
        // Short: it is above the blocks a little further around it, not a loud passage
        double around = -240.0;
        for (int j = std::max(0, i - 15); j < std::min(n, i + 16); ++j)
            if (std::abs(j - i) > 2)
                around = std::max(around, pk[size_t(j)]);
        if (pk[size_t(i)] - around < 3.0)
            continue;
        isPeak[size_t(i)] = 1;
    }
    // One peak per 50 ms: the highest block
    for (int i = 0; i < n;) {
        if (!isPeak[size_t(i)]) {
            ++i;
            continue;
        }
        int best = i, j = i;
        while (j < n && j - best <= 5) {
            if (isPeak[size_t(j)] && pk[size_t(j)] > pk[size_t(best)])
                best = j;
            ++j;
        }
        f.at.push_back(bl.peakAt[size_t(best)]);
        f.db.push_back(float(pk[size_t(best)]));
        i = j;
    }
    // Threshold: just above the rest of the sound (99th percentile of the other blocks' peaks)
    std::vector<double> rest;
    for (int i = 0; i < n; ++i) {
        bool near = false;
        for (int j = std::max(0, i - 3); j < std::min(n, i + 4) && !near; ++j)
            near = isPeak[size_t(j)];
        if (!near && pk[size_t(i)] > -60.0)
            rest.push_back(pk[size_t(i)]);
    }
    double thr = f.loudestDb - 6.0;
    if (!rest.empty()) {
        std::sort(rest.begin(), rest.end());
        thr = rest[std::min(rest.size() - 1, size_t(double(rest.size()) * 0.99))] + 1.0;
    }
    if (!f.db.empty())
        thr = std::min(thr, double(*std::min_element(f.db.begin(), f.db.end())) - 1.0);
    f.thresholdDb = std::clamp(thr, -60.0, 0.0);
    return f;
}

std::vector<float> learnNoiseProfile(const RenderPlan& plan, const ChainParams& channelParams, int rate,
                                     int64_t a, int64_t b, std::atomic<bool>* cancel)
{
    const int n = nrFftSizeFor(rate);
    const int bins = n / 2 + 1;
    const bool whole = b <= a;
    if (whole) {
        a = 0;
        b = plan.length();
    }
    if (b - a < n)
        return {};
    // Only the channel stage of the chain is used, so the profile matches what the noise reduction sees.
    ChainParams cp;
    cp.outChannels = channelParams.outChannels;
    cp.monoMode = channelParams.monoMode;
    cp.invertL = channelParams.invertL;
    cp.invertR = channelParams.invertR;
    cp.invertMono = channelParams.invertMono;

    std::vector<double> window(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i)
        window[size_t(i)] = std::sqrt(0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * i / n));
    Fft fft(n);
    std::vector<float> L(static_cast<size_t>(n)), R(static_cast<size_t>(n));
    std::vector<double> frame(static_cast<size_t>(n));
    std::vector<std::complex<double>> spec(static_cast<size_t>(bins));

    // Frames: every half frame, but at most about 4000 spread evenly over the range.
    const int64_t span = b - a - n;
    const int64_t hop = std::max<int64_t>(n / 2, span / 4000);
    std::vector<std::vector<float>> frames;
    std::vector<double> energy;
    for (int64_t pos = a; pos <= a + span; pos += hop) {
        if (cancel && cancel->load())
            return {};
        plan.render(pos, n, L.data(), R.data());
        // channel stage only (no noise reduction etc.): apply polarity / mono directly
        for (int i = 0; i < n; ++i) {
            if (cp.invertL) L[size_t(i)] = -L[size_t(i)];
            if (cp.invertR) R[size_t(i)] = -R[size_t(i)];
        }
        int chs = 2;
        if (cp.outChannels == 1) {
            chs = 1;
            for (int i = 0; i < n; ++i) {
                float m = cp.monoMode == MonoMode::Mix ? 0.5f * (L[size_t(i)] + R[size_t(i)]) : cp.monoMode == MonoMode::Left ? L[size_t(i)] : R[size_t(i)];
                L[size_t(i)] = cp.invertMono ? -m : m;
            }
        }
        std::vector<float> power(size_t(bins), 0.0f);
        double e = 0;
        for (int c = 0; c < chs; ++c) {
            const float* x = c == 0 ? L.data() : R.data();
            for (int i = 0; i < n; ++i)
                frame[size_t(i)] = x[i] * window[size_t(i)];
            fft.forwardReal(frame.data(), spec.data());
            for (int k = 0; k < bins; ++k) {
                const double p = std::norm(spec[size_t(k)]) / chs;
                power[size_t(k)] += float(p);
                e += p;
            }
        }
        frames.push_back(std::move(power));
        energy.push_back(e);
    }
    if (frames.empty())
        return {};
    std::vector<size_t> use(frames.size());
    std::iota(use.begin(), use.end(), size_t(0));
    if (whole) { // the quietest 10 % are taken as noise (silent digital frames are skipped)
        std::vector<size_t> audible;
        for (size_t i : use)
            if (energy[i] > 1e-14)
                audible.push_back(i);
        if (audible.empty())
            return {};
        std::sort(audible.begin(), audible.end(), [&energy](size_t x, size_t y) { return energy[x] < energy[y]; });
        audible.resize(std::max<size_t>(1, audible.size() / 10));
        use = audible;
    }
    std::vector<float> profile(size_t(bins), 0.0f);
    for (size_t i : use)
        for (int k = 0; k < bins; ++k)
            profile[size_t(k)] += frames[i][size_t(k)];
    for (float& p : profile)
        p /= float(use.size());
    return profile;
}

} // namespace tc
