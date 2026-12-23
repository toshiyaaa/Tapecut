// SPDX-License-Identifier: GPL-3.0-only
#include "Chain.h"
#include "Spectrum.h"

#include "Fft.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <vector>

namespace tc {

namespace {

double dbToGain(double db) { return std::pow(10.0, db / 20.0); }
double gainToDb(double g) { return g > 1e-12 ? 20.0 * std::log10(g) : -240.0; }
double timeCoef(double ms, int rate) { return ms <= 0.0 ? 0.0 : std::exp(-1.0 / (ms * 0.001 * rate)); }

// ---------------------------------------------------------------- biquad

struct Coefs {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
};

struct BandCoefs {
    Coefs c[2];
    int stages = 0;
};

BandCoefs designBand(const EqBand& band, int rate)
{
    BandCoefs out;
    if (!band.on)
        return out;
    const double f = std::clamp(band.freq, 10.0, rate * 0.49);
    const double w0 = 2.0 * std::numbers::pi * f / rate;
    const double cw = std::cos(w0), sw = std::sin(w0);
    const auto make = [&](double q) {
        const double alpha = sw / (2.0 * std::max(q, 0.05));
        const double A = std::pow(10.0, band.gainDb / 40.0);
        double b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;
        switch (band.type) {
        case EqType::Peak:
            b0 = 1 + alpha * A; b1 = -2 * cw; b2 = 1 - alpha * A;
            a0 = 1 + alpha / A; a1 = -2 * cw; a2 = 1 - alpha / A;
            break;
        case EqType::LowShelf: {
            const double s = 2 * std::sqrt(A) * alpha;
            b0 = A * ((A + 1) - (A - 1) * cw + s); b1 = 2 * A * ((A - 1) - (A + 1) * cw); b2 = A * ((A + 1) - (A - 1) * cw - s);
            a0 = (A + 1) + (A - 1) * cw + s; a1 = -2 * ((A - 1) + (A + 1) * cw); a2 = (A + 1) + (A - 1) * cw - s;
            break;
        }
        case EqType::HighShelf: {
            const double s = 2 * std::sqrt(A) * alpha;
            b0 = A * ((A + 1) + (A - 1) * cw + s); b1 = -2 * A * ((A - 1) + (A + 1) * cw); b2 = A * ((A + 1) + (A - 1) * cw - s);
            a0 = (A + 1) - (A - 1) * cw + s; a1 = 2 * ((A - 1) - (A + 1) * cw); a2 = (A + 1) - (A - 1) * cw - s;
            break;
        }
        case EqType::HighPass:
            b0 = (1 + cw) / 2; b1 = -(1 + cw); b2 = (1 + cw) / 2;
            a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
            break;
        case EqType::LowPass:
            b0 = (1 - cw) / 2; b1 = 1 - cw; b2 = (1 - cw) / 2;
            a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
            break;
        }
        return Coefs{b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0};
    };
    const bool pass = band.type == EqType::HighPass || band.type == EqType::LowPass;
    if (pass && band.slope >= 24) {
        out.c[0] = make(0.54119610);
        out.c[1] = make(1.30656296);
        out.stages = 2;
    } else {
        if (!pass && std::abs(band.gainDb) < 1e-9)
            return out; // flat
        out.c[0] = make(band.q);
        out.stages = 1;
    }
    return out;
}

double coefsResponseDb(const Coefs& c, int rate, double freq)
{
    const double w = 2.0 * std::numbers::pi * freq / rate;
    const std::complex<double> z1 = std::polar(1.0, -w), z2 = z1 * z1;
    const std::complex<double> num = c.b0 + c.b1 * z1 + c.b2 * z2;
    const std::complex<double> den = 1.0 + c.a1 * z1 + c.a2 * z2;
    return gainToDb(std::abs(num / den));
}

struct BiquadState {
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    inline double run(const Coefs& c, double x)
    {
        const double y = c.b0 * x + c.b1 * x1 + c.b2 * x2 - c.a1 * y1 - c.a2 * y2;
        x2 = x1; x1 = x; y2 = y1; y1 = y;
        return y;
    }
};

// ---------------------------------------------------------------- noise reduction (STFT gain)

class NoiseReducer {
public:
    explicit NoiseReducer(int rate)
        : m_n(nrFftSizeFor(rate)), m_h(m_n / 4), m_fft(m_n), m_window(size_t(m_n)),
          m_gain(size_t(m_n / 2 + 1), 1.0), m_target(size_t(m_n / 2 + 1), 1.0)
    {
        for (int i = 0; i < m_n; ++i) // periodic sqrt-Hann for analysis and synthesis
            m_window[size_t(i)] = std::sqrt(0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * i / m_n));
        const double frameRate = double(rate) / m_h;
        m_attack = 1.0 - std::exp(-1.0 / (0.005 * frameRate)); // gains fall quickly
        m_release = 1.0 - std::exp(-1.0 / (0.080 * frameRate)); // and rise slowly
        for (auto& ch : m_ch) {
            ch.in.assign(size_t(m_n), 0.0);
            ch.acc.assign(size_t(m_n), 0.0);
            ch.ready.assign(size_t(m_h), 0.0);
            ch.delay.assign(size_t(m_n), 0.0f);
        }
        m_fill = m_n - m_h;
        m_bins.resize(size_t(m_n / 2 + 1));
        m_frame.resize(size_t(m_n));
        for (auto& b : m_spec)
            b.resize(size_t(m_n / 2 + 1));
    }
    int latency() const { return m_n; }
    int fftSize() const { return m_n; }

    void setParams(const ChainParams& p)
    {
        m_on = p.nrOn && p.nrFftSize == m_n && int(p.nrProfile.size()) == m_n / 2 + 1;
        if (p.nrFftSize == m_n && int(p.nrProfile.size()) == m_n / 2 + 1)
            m_profile = p.nrProfile; // also while it is off: automation may turn it on
        setAmounts(p);
    }
    void setAmounts(const ChainParams& p)
    {
        m_alpha = std::pow(10.0, p.nrSensitivityDb / 10.0);
        m_floor = dbToGain(-std::max(0.0, p.nrReductionDb));
    }
    void automate(const ChainParams& p) // the profile stays
    {
        m_on = p.nrOn && p.nrFftSize == m_n && int(p.nrProfile.size()) == m_n / 2 + 1;
        setAmounts(p);
    }

    void process(float* const* io, int channels, int n)
    {
        for (int i = 0; i < n; ++i) {
            for (int c = 0; c < channels; ++c) {
                Ch& ch = m_ch[c];
                const float x = io[c][i];
                ch.in[size_t(m_fill)] = x;
                const float delayed = ch.delay[size_t(m_delayPos)];
                ch.delay[size_t(m_delayPos)] = x;
                io[c][i] = m_exact ? delayed : float(ch.ready[size_t(m_fill - (m_n - m_h))]);
            }
            m_delayPos = (m_delayPos + 1) % m_n;
            if (++m_fill == m_n) {
                frame(channels);
                m_fill = m_n - m_h;
            }
        }
    }

    void reset()
    {
        for (auto& ch : m_ch) {
            std::fill(ch.in.begin(), ch.in.end(), 0.0);
            std::fill(ch.acc.begin(), ch.acc.end(), 0.0);
            std::fill(ch.ready.begin(), ch.ready.end(), 0.0);
            std::fill(ch.delay.begin(), ch.delay.end(), 0.0f);
        }
        std::fill(m_gain.begin(), m_gain.end(), 1.0);
        m_fill = m_n - m_h;
        m_delayPos = 0;
        m_exact = true;
    }

private:
    void frame(int channels)
    {
        // Settled at 1 and switched off: the exact delay path is used (no change to the sound).
        const bool settled = !m_on && std::all_of(m_gain.begin(), m_gain.end(), [](double g) { return g > 0.99999; });
        const int bins = m_n / 2 + 1;
        if (settled) {
            if (!m_exact)
                std::fill(m_gain.begin(), m_gain.end(), 1.0);
            m_exact = true;
            for (int c = 0; c < channels; ++c) { // keep the overlap-add state clean for the next switch-on
                std::fill(m_ch[c].acc.begin(), m_ch[c].acc.end(), 0.0);
                std::copy(m_ch[c].in.begin() + m_h, m_ch[c].in.end(), m_ch[c].in.begin());
            }
            return;
        }
        if (m_exact) {
            // Switching on: start the overlap-add from the current input so the change is smooth.
            // The overlap-add holds what the three previous frames would have left at unity gain.
            m_exact = false;
            for (int c = 0; c < channels; ++c) {
                Ch& ch = m_ch[c];
                for (int i = 0; i < m_n; ++i) {
                    double w2 = 0;
                    for (int j = 1; j <= 3; ++j)
                        if (i + j * m_h < m_n)
                            w2 += m_window[size_t(i + j * m_h)] * m_window[size_t(i + j * m_h)];
                    ch.acc[size_t(i)] = ch.in[size_t(i)] * w2 * 0.5;
                }
            }
        }
        for (int c = 0; c < channels; ++c) {
            for (int i = 0; i < m_n; ++i)
                m_frame[size_t(i)] = m_ch[c].in[size_t(i)] * m_window[size_t(i)];
            m_fft.forwardReal(m_frame.data(), m_spec[c].data());
        }
        for (int k = 0; k < bins; ++k) {
            double target = 1.0;
            if (m_on) {
                double px = 0;
                for (int c = 0; c < channels; ++c)
                    px += std::norm(m_spec[c][size_t(k)]);
                px /= channels;
                const double pn = m_profile[size_t(k)] * m_alpha;
                target = px > 1e-30 ? std::sqrt(std::max(0.0, 1.0 - pn / px)) : 0.0;
                target = std::max(target, m_floor);
            }
            m_target[size_t(k)] = target;
        }
        for (int k = 0; k < bins; ++k) { // a little smoothing across frequency
            const double t = m_on ? (m_target[size_t(std::max(0, k - 1))] + 2 * m_target[size_t(k)] + m_target[size_t(std::min(bins - 1, k + 1))]) / 4.0 : 1.0;
            double& g = m_gain[size_t(k)];
            g += (t - g) * (t < g ? m_attack : m_release);
        }
        for (int c = 0; c < channels; ++c) {
            Ch& ch = m_ch[c];
            for (int k = 0; k < bins; ++k)
                m_bins[size_t(k)] = m_spec[c][size_t(k)] * m_gain[size_t(k)];
            m_fft.inverseReal(m_bins.data(), m_frame.data());
            for (int i = 0; i < m_n; ++i)
                ch.acc[size_t(i)] += m_frame[size_t(i)] * m_window[size_t(i)] * 0.5; // sqrt-Hann^2 at 75% overlap sums to 2
            std::copy(ch.acc.begin(), ch.acc.begin() + m_h, ch.ready.begin());
            std::copy(ch.acc.begin() + m_h, ch.acc.end(), ch.acc.begin());
            std::fill(ch.acc.end() - m_h, ch.acc.end(), 0.0);
            std::copy(ch.in.begin() + m_h, ch.in.end(), ch.in.begin());
        }
    }

    struct Ch {
        std::vector<double> in, acc, ready;
        std::vector<float> delay;
    };
    int m_n, m_h;
    Fft m_fft;
    std::vector<double> m_window, m_gain, m_target, m_frame;
    std::vector<std::complex<double>> m_bins, m_spec[2];
    Ch m_ch[2];
    int m_fill = 0;
    int m_delayPos = 0;
    bool m_exact = true;
    bool m_on = false;
    std::vector<float> m_profile;
    double m_alpha = 1.0, m_floor = 0.25, m_attack = 0.5, m_release = 0.1;
};

// ---------------------------------------------------------------- limiter (look-ahead)

class Limiter {
public:
    explicit Limiter(int rate) : m_rate(rate), m_look(std::max(1, int(std::ceil(0.0015 * rate))))
    {
        for (auto& d : m_delay)
            d.assign(size_t(m_look), 0.0f);
        m_avg.assign(size_t(m_look), 1.0);
        m_dqVal.assign(size_t(m_look + 2), 1.0);
        m_dqIdx.assign(size_t(m_look + 2), 0);
        reset();
    }
    int latency() const { return m_look; }
    void setParams(const ChainParams& p)
    {
        if (p.limOn && !m_on)
            m_guardIn = m_look; // what is on its way was not measured yet
        m_on = p.limOn;
        m_ceiling = dbToGain(std::min(0.0, p.limCeilingDb));
        m_rel = 1.0 - timeCoef(std::max(1.0, p.limReleaseMs), m_rate);
    }
    void reset()
    {
        for (auto& d : m_delay)
            std::fill(d.begin(), d.end(), 0.0f);
        std::fill(m_avg.begin(), m_avg.end(), 1.0);
        m_sum = m_look;
        m_env = 1.0;
        m_head = m_tail = 0;
        m_index = 0;
        m_pos = 0;
        m_minGain = 1.0;
        m_guardIn = 0;
    }
    // Returns the deepest reduction of the block (dB, >= 0).
    float process(float* const* io, int channels, int n)
    {
        double deepest = 1.0;
        const int cap = m_look + 2;
        for (int i = 0; i < n; ++i) {
            double peak = 0;
            for (int c = 0; c < channels; ++c)
                peak = std::max(peak, double(std::abs(io[c][i])));
            const double req = (m_on && peak > m_ceiling) ? m_ceiling / peak : 1.0;
            // sliding minimum over the last look+1 requests
            while (m_head != m_tail && m_dqVal[size_t((m_tail + cap - 1) % cap)] >= req)
                m_tail = (m_tail + cap - 1) % cap;
            m_dqVal[size_t(m_tail)] = req;
            m_dqIdx[size_t(m_tail)] = m_index;
            m_tail = (m_tail + 1) % cap;
            while (m_dqIdx[size_t(m_head)] < m_index - m_look)
                m_head = (m_head + 1) % cap;
            const double held = m_dqVal[size_t(m_head)];
            m_env = held < m_env ? held : m_env + (held - m_env) * m_rel;
            m_sum += m_env - m_avg[size_t(m_pos)];
            m_avg[size_t(m_pos)] = m_env;
            const double g = std::min(1.0, m_sum / m_look);
            deepest = std::min(deepest, g);
            for (int c = 0; c < channels; ++c) {
                const float x = io[c][i];
                float y = m_delay[c][size_t(m_pos)] * float(g);
                m_delay[c][size_t(m_pos)] = x;
                if (m_on && m_guardIn <= 0) // guard against rounding
                    y = std::clamp(y, -float(m_ceiling), float(m_ceiling));
                io[c][i] = y;
            }
            m_pos = (m_pos + 1) % m_look;
            m_guardIn = std::max(0, m_guardIn - 1);
            ++m_index;
            if ((m_index & 0xFFFF) == 0) { // keep the running sum exact
                double s = 0;
                for (double v : m_avg) s += v;
                m_sum = s;
            }
        }
        return float(-gainToDb(deepest));
    }

private:
    int m_rate;
    int m_look;
    bool m_on = false;
    double m_ceiling = 1.0, m_rel = 0.001;
    std::vector<float> m_delay[2];
    std::vector<double> m_avg, m_dqVal;
    std::vector<int64_t> m_dqIdx;
    double m_sum = 0, m_env = 1, m_minGain = 1;
    int m_head = 0, m_tail = 0, m_pos = 0, m_guardIn = 0;
    int64_t m_index = 0;
};

} // namespace

// ---------------------------------------------------------------- chain

struct Chain::Impl {
    explicit Impl(int r) : rate(r), nr(r), lim(r) {}
    int rate;
    ChainParamsPtr params;
    NoiseReducer nr;
    Limiter lim;
    // EQ
    std::array<EqBand, kEqBands> eqDesigned{};
    std::array<BandCoefs, kEqBands> eqCoefs{};
    BiquadState eqState[kEqBands][2][2];
    // Gate
    double gateEnv = 0, gateGain = 1;
    int64_t gateHoldLeft = 0;
    bool gateOpen = false;
    // Compressor
    double compEnv = 0;
    // De-esser
    double deDesigned = 0;
    Coefs deHp{}, deLp{};
    BiquadState deState[2][2];   // high band: two Butterworth high-pass stages (Linkwitz-Riley 24 dB/oct), two channels
    BiquadState deLpState[2][2]; // low band: the matching low-pass stages
    double deEnv = 0, deGr = 0;
    std::vector<float> deBand[2];
    // Dither removal
    double drEnv = 0, drGain = 1;
    int64_t drHoldLeft = 0;

    // Automation: the settings of the moment, worked out every `step` frames
    ChainParams now;
    std::vector<const AutoLane*> lanes[4]; // by AutoParam::Stage
    bool automated = false, eqMoves = false, limMoves = false;
    int step = 64;
    bool fresh = true;                          // nothing to glide from
    ChainParams::Matrix matrix;
    double gain = 1, makeup = 0;
    double mixGate = 0, mixEq = 0, mixDe = 0, mixComp = 0; // how far a stage is faded in
    std::vector<float> dry[2];
    // Where the sound came from: from frame `count` on the time was `time`
    struct Span { int64_t count, time; int speed; };
    std::vector<Span> spans;
    int64_t count = 0;
    int64_t timeOf(int64_t frame) const
    {
        const Span* s = &spans.front();
        for (const Span& x : spans)
            if (x.count <= frame)
                s = &x;
        return s->time + (frame - s->count) * s->speed;
    }
    void apply(AutoParam::Stage stage, int64_t frame, int n) // the end of the n frames: the glide arrives there
    {
        const double t = double(timeOf(frame)) + double(n) * spans.back().speed;
        for (const AutoLane* l : lanes[stage])
            autoParams()[size_t(l->param)].set(now, laneValue(*l, t, true));
    }
    void designEq(const ChainParams& p)
    {
        for (int b = 0; b < kEqBands; ++b)
            if (!(p.eq[size_t(b)] == eqDesigned[size_t(b)]) || eqCoefs[size_t(b)].stages == 0) {
                eqDesigned[size_t(b)] = p.eq[size_t(b)];
                eqCoefs[size_t(b)] = designBand(p.eq[size_t(b)], rate);
            }
    }
    float grGate = 0, grDe = 0, grComp = 0, grLim = 0;
    bool silent = false;

    // Runs a stage that automation may switch on and off: faded over about 13 ms
    template <class Wet, class Rest>
    void stage(bool on, double& mix, float* const* io, int channels, int n, Wet&& wet, Rest&& rest)
    {
        if (!automated || fresh)
            mix = on ? 1 : 0;
        if (mix <= 0 && !on) {
            rest();
            return;
        }
        if (mix >= 1 && on) {
            wet();
            return;
        }
        for (int c = 0; c < channels; ++c)
            dry[c].assign(io[c], io[c] + n);
        wet();
        const double to = std::clamp(mix + (on ? 0.1 : -0.1) * n / step, 0.0, 1.0);
        for (int c = 0; c < channels; ++c)
            for (int i = 0; i < n; ++i) {
                const float u = float(mix + (to - mix) * (i + 1) / n);
                io[c][i] = dry[c][size_t(i)] + (io[c][i] - dry[c][size_t(i)]) * u;
            }
        mix = to;
    }
};

// On to `to`, a little at a time where it jumps
static double glide(double from, double to, double part)
{
    const double most = 0.1 * part * std::max({1.0, std::abs(from), std::abs(to)});
    return from + std::clamp(to - from, -most, most);
}

Chain::Chain(int rate) : d(std::make_unique<Impl>(rate))
{
    d->params = std::make_shared<ChainParams>();
    setParams(d->params);
}

Chain::~Chain() = default;

int Chain::latencyFor(int rate)
{
    return nrFftSizeFor(rate) + std::max(1, int(std::ceil(0.0015 * rate)));
}

void Chain::setParams(const ChainParamsPtr& p)
{
    if (!p)
        return;
    d->params = p;
    d->nr.setParams(*p);
    const bool was = d->automated;
    d->automated = p->autom != nullptr;
    if (!d->automated || !was || !d->limMoves)
        d->lim.setParams(*p);
    if (d->automated && !was)
        d->fresh = true;
    for (auto& l : d->lanes)
        l.clear();
    d->eqMoves = d->limMoves = false;
    d->step = 64 * std::max(1, d->rate / 44100);
    if (d->automated) {
        d->now = *p;
        for (const AutoLane& l : *p->autom) {
            const AutoParam& a = autoParams()[size_t(l.param)];
            d->lanes[a.stage].push_back(&l); // kept alive by params
            d->eqMoves = d->eqMoves || a.band >= 0;
            d->limMoves = d->limMoves || a.value == &ChainParams::limCeilingDb || a.value == &ChainParams::limReleaseMs || a.flag == &ChainParams::limOn;
        }
    }
    if (!d->eqMoves)
        d->designEq(*p);
}

void Chain::reset()
{
    d->nr.reset();
    d->lim.reset();
    for (auto& band : d->eqState)
        for (auto& stage : band)
            for (auto& ch : stage)
                ch = {};
    d->gateEnv = 0;
    d->gateGain = d->params->gateOn ? dbToGain(-d->params->gateRangeDb) : 1.0;
    d->gateHoldLeft = 0;
    d->gateOpen = false;
    d->compEnv = 0;
    for (auto& st : d->deState)
        for (auto& ch : st)
            ch = {};
    for (auto& st : d->deLpState)
        for (auto& ch : st)
            ch = {};
    d->deEnv = d->deGr = 0;
    d->drEnv = 0;
    d->drGain = 1;
    d->drHoldLeft = 0;
    d->fresh = true;
    d->spans.clear();
    d->count = 0;
}

int Chain::process(float* L, float* R, int n)
{
    return process(L, R, n, d->spans.empty() ? 0 : d->timeOf(d->count));
}

int Chain::process(float* L, float* R, int n, int64_t pos, int late, int speed)
{
    d->grGate = d->grDe = d->grComp = d->grLim = 0;
    d->silent = false;
    int channels = 2;
    // Remembered also without automation, which may be switched on while playing
    if (d->spans.empty() || d->spans.back().speed != speed || d->timeOf(d->count) != pos)
        d->spans.push_back({d->count, pos, speed});
    const int nrLate = d->nr.latency(), limLate = d->lim.latency();
    while (d->spans.size() > 1 && d->spans[1].count <= d->count - late - nrLate - limLate)
        d->spans.erase(d->spans.begin());
    if (!d->automated) {
        channels = part(L, R, n);
    } else {
        for (int i = 0; i < n;) {
            // In steps on a fixed grid of the timeline, so that every part of a parallel export runs the same way
            const int64_t t = d->timeOf(d->count) % d->step;
            const int m = std::min(n - i, speed == 1 ? int(d->step - (t < 0 ? t + d->step : t)) : d->step);
            const int64_t in = d->count - late;
            d->apply(AutoParam::Channels, in, m);
            if (!d->lanes[AutoParam::Noise].empty()) {
                d->apply(AutoParam::Noise, in, m);
                d->nr.automate(d->now);
            }
            d->apply(AutoParam::Tone, in - nrLate, m);
            d->apply(AutoParam::Silence, in - nrLate - limLate, m);
            if (d->eqMoves)
                d->designEq(d->now);
            if (d->limMoves)
                d->lim.setParams(d->now);
            channels = part(L + i, R + i, m);
            d->fresh = false;
            d->count += m;
            i += m;
        }
        d->count -= n;
    }
    d->count += n;
    m_gateGr.store(d->grGate, std::memory_order_relaxed);
    m_deGr.store(d->grDe, std::memory_order_relaxed);
    m_compGr.store(d->grComp, std::memory_order_relaxed);
    m_limGr.store(d->grLim, std::memory_order_relaxed);
    m_drSilent.store(d->silent, std::memory_order_relaxed);
    return channels;
}

int Chain::part(float* L, float* R, int n)
{
    const ChainParams& p = d->automated ? d->now : *d->params;
    const int rate = d->rate;
    const double share = double(n) / d->step;

    // 1. Channels: polarity, level and pan of each, then mono.
    if (!d->lanes[AutoParam::Channels].empty()) {
        const ChainParams::Matrix to = p.channelMatrix();
        ChainParams::Matrix was = d->fresh ? to : d->matrix, next;
        const auto go = [&](float ChainParams::Matrix::*x) { next.*x = float(glide(was.*x, to.*x, share)); };
        go(&ChainParams::Matrix::ll), go(&ChainParams::Matrix::lr), go(&ChainParams::Matrix::rl), go(&ChainParams::Matrix::rr);
        for (int i = 0; i < n; ++i) {
            const float u = float(i + 1) / float(n);
            ChainParams::Matrix m;
            m.ll = was.ll + (next.ll - was.ll) * u;
            m.lr = was.lr + (next.lr - was.lr) * u;
            m.rl = was.rl + (next.rl - was.rl) * u;
            m.rr = was.rr + (next.rr - was.rr) * u;
            m.apply(L[i], R[i]);
        }
        d->matrix = next;
    } else if (const ChainParams::Matrix m = p.channelMatrix(); m.straight()) {
        if (m.ll != 1.0f)
            for (int i = 0; i < n; ++i) L[i] *= m.ll;
        if (m.rr != 1.0f)
            for (int i = 0; i < n; ++i) R[i] *= m.rr;
    } else {
        for (int i = 0; i < n; ++i) m.apply(L[i], R[i]);
    }
    int channels = 2;
    if (p.outChannels == 1) {
        channels = 1;
        switch (p.monoMode) {
        case MonoMode::Mix:
            for (int i = 0; i < n; ++i) L[i] = 0.5f * (L[i] + R[i]);
            break;
        case MonoMode::Left:
            break;
        case MonoMode::Right:
            std::copy(R, R + n, L);
            break;
        }
        if (p.invertMono)
            for (int i = 0; i < n; ++i) L[i] = -L[i];
    }
    float* io[2] = {L, R};

    // 2. Noise reduction (always runs: its delay is part of the fixed latency).
    d->nr.process(io, channels, n);

    // 3. Gate
    d->stage(p.gateOn, d->mixGate, io, channels, n, [&] {
        const double thr = dbToGain(p.gateThresholdDb), closeThr = dbToGain(p.gateThresholdDb - 4.0);
        const double floor = dbToGain(-std::max(0.0, p.gateRangeDb));
        const double att = 1.0 - timeCoef(std::max(0.05, p.gateAttackMs), rate);
        const double rel = 1.0 - timeCoef(std::max(1.0, p.gateReleaseMs), rate);
        const double det = timeCoef(5.0, rate);
        const int64_t hold = int64_t(p.gateHoldMs * 0.001 * rate);
        double minGain = 1.0;
        for (int i = 0; i < n; ++i) {
            double peak = std::abs(L[i]);
            if (channels == 2) peak = std::max(peak, double(std::abs(R[i])));
            d->gateEnv = std::max(peak, d->gateEnv * det);
            if (d->gateEnv >= thr) {
                d->gateOpen = true;
                d->gateHoldLeft = hold;
            } else if (d->gateEnv < closeThr) {
                if (d->gateHoldLeft > 0) --d->gateHoldLeft;
                else d->gateOpen = false;
            }
            const double target = d->gateOpen ? 1.0 : floor;
            d->gateGain += (target - d->gateGain) * (target > d->gateGain ? att : rel);
            const float g = float(d->gateGain);
            L[i] *= g;
            if (channels == 2) R[i] *= g;
            minGain = std::min(minGain, d->gateGain);
        }
        d->grGate = std::max(d->grGate, float(-gainToDb(minGain)));
    }, [&] { d->gateGain = 1.0; });

    // 4. EQ
    d->stage(p.eqOn, d->mixEq, io, channels, n, [&] {
        for (int b = 0; b < kEqBands; ++b) {
            const BandCoefs& bc = d->eqCoefs[size_t(b)];
            for (int s = 0; s < bc.stages; ++s)
                for (int c = 0; c < channels; ++c) {
                    BiquadState& st = d->eqState[b][s][c];
                    float* x = io[c];
                    for (int i = 0; i < n; ++i)
                        x[i] = float(st.run(bc.c[s], x[i]));
                }
        }
    }, [&] {
        if (d->automated) // it fades in from rest
            for (auto& band : d->eqState)
                for (auto& s : band)
                    for (auto& ch : s)
                        ch = {};
    });

    if (m_tap)
        m_tap->write(io[0], channels == 2 ? io[1] : io[0], n, channels);

    // 4b. De-esser: a Linkwitz-Riley crossover splits the sound at the frequency (low + high
    // add up to the input with a flat level); the high band is the side chain and only it is
    // lowered: out = low + high * g.
    d->stage(p.deOn, d->mixDe, io, channels, n, [&] {
        if (d->deDesigned != p.deFreqHz) {
            EqBand hp;
            hp.on = true;
            hp.type = EqType::HighPass;
            hp.freq = std::clamp(p.deFreqHz, 1000.0, rate * 0.45);
            hp.q = 0.707;
            hp.slope = 12;
            d->deHp = designBand(hp, rate).c[0];
            hp.type = EqType::LowPass;
            d->deLp = designBand(hp, rate).c[0];
            d->deDesigned = p.deFreqHz;
        }
        for (int c = 0; c < channels; ++c) {
            auto& band = d->deBand[c];
            if (int(band.size()) < n)
                band.resize(size_t(n));
            for (int i = 0; i < n; ++i) {
                const double x = io[c][i];
                band[size_t(i)] = float(d->deState[1][c].run(d->deHp, d->deState[0][c].run(d->deHp, x)));
                io[c][i] = float(d->deLpState[1][c].run(d->deLp, d->deLpState[0][c].run(d->deLp, x))); // the low band
            }
        }
        const double envAtt = timeCoef(0.5, rate), envRel = timeCoef(60.0, rate);
        const double grAtt = timeCoef(1.0, rate), grRel = timeCoef(80.0, rate);
        double deepest = 0;
        for (int i = 0; i < n; ++i) {
            double s = std::abs(d->deBand[0][size_t(i)]);
            if (channels == 2) s = std::max(s, double(std::abs(d->deBand[1][size_t(i)])));
            d->deEnv = s > d->deEnv ? envAtt * d->deEnv + (1 - envAtt) * s : envRel * d->deEnv + (1 - envRel) * s;
            const double target = std::clamp((gainToDb(d->deEnv) - p.deThresholdDb) * 0.75, 0.0, std::max(0.0, p.deRangeDb));
            d->deGr = target > d->deGr ? grAtt * d->deGr + (1 - grAtt) * target : grRel * d->deGr + (1 - grRel) * target;
            const float g = float(dbToGain(-d->deGr));
            for (int c = 0; c < channels; ++c) {
                const float bnd = d->deBand[c][size_t(i)];
                io[c][i] = p.deListen ? bnd : io[c][i] + bnd * g;
            }
            deepest = std::max(deepest, d->deGr);
        }
        d->grDe = std::max(d->grDe, float(deepest));
    }, [&] {
        d->deEnv = d->deGr = 0;
        if (d->automated)
            for (auto* states : {&d->deState, &d->deLpState})
                for (auto& s : *states)
                    for (auto& ch : s)
                        ch = {};
    });

    // 5. Compressor (feed-forward, stereo linked, smoothed in dB)
    d->stage(p.compOn, d->mixComp, io, channels, n, [&] {
        const double att = timeCoef(std::max(0.05, p.compAttackMs), rate);
        const double rel = timeCoef(std::max(1.0, p.compReleaseMs), rate);
        const double makeupTo = p.compAutoMakeup ? compAutoMakeupDb(p) : p.compMakeupDb;
        const double makeupFrom = d->automated && !d->fresh && d->mixComp > 0 ? d->makeup : makeupTo;
        d->makeup = makeupFrom == makeupTo ? makeupTo : makeupFrom + std::clamp(makeupTo - makeupFrom, -1.0 * share, 1.0 * share);
        const double makeupStep = (d->makeup - makeupFrom) / n;
        double deepest = 0;
        for (int i = 0; i < n; ++i) {
            double peak = std::abs(L[i]);
            if (channels == 2) peak = std::max(peak, double(std::abs(R[i])));
            const double x = gainToDb(peak);
            const double gr = std::max(0.0, x - compCurveDb(p, x));
            d->compEnv = gr > d->compEnv ? att * d->compEnv + (1 - att) * gr : rel * d->compEnv + (1 - rel) * gr;
            const float g = float(dbToGain(makeupFrom + makeupStep * (i + 1) - d->compEnv));
            L[i] *= g;
            if (channels == 2) R[i] *= g;
            deepest = std::max(deepest, d->compEnv);
        }
        d->grComp = std::max(d->grComp, float(deepest));
    }, [&] { d->compEnv = 0; });

    // 6. Master gain
    if (d->automated) {
        const double to = dbToGain(p.masterGainDb), was = d->fresh ? to : d->gain;
        d->gain = glide(was, to, share);
        if (was != 1.0 || d->gain != 1.0)
            for (int i = 0; i < n; ++i) {
                const float g = float(was + (d->gain - was) * (i + 1) / n);
                for (int c = 0; c < channels; ++c)
                    io[c][i] *= g;
            }
    } else if (std::abs(p.masterGainDb) > 1e-9) {
        const float g = float(dbToGain(p.masterGainDb));
        for (int c = 0; c < channels; ++c)
            for (int i = 0; i < n; ++i) io[c][i] *= g;
    }

    // 7. Limiter (always delays by its look-ahead)
    d->grLim = std::max(d->grLim, d->lim.process(io, channels, n));

    // 8. Dither removal: when the level stays below the threshold (dither, the last bits of
    // noise), the output fades to exact zeros; it opens at once when sound comes back.
    if (p.drOn) {
        const double thr = dbToGain(p.drThresholdDb);
        const double det = timeCoef(2.0, rate);
        const double fade = 1.0 - timeCoef(4.0, rate);
        const int64_t hold = int64_t(0.05 * rate);
        bool silent = false;
        for (int i = 0; i < n; ++i) {
            double peak = std::abs(L[i]);
            if (channels == 2) peak = std::max(peak, double(std::abs(R[i])));
            d->drEnv = std::max(peak, d->drEnv * det);
            if (d->drEnv >= thr) {
                d->drHoldLeft = hold;
                d->drGain = 1.0;
            } else if (d->drHoldLeft > 0) {
                --d->drHoldLeft;
            } else {
                d->drGain -= d->drGain * fade;
                if (d->drGain < 1e-4)
                    d->drGain = 0.0;
            }
            if (d->drGain < 1.0) {
                const float g = float(d->drGain);
                L[i] = g > 0 ? L[i] * g : 0.0f;
                if (channels == 2) R[i] = g > 0 ? R[i] * g : 0.0f;
                silent = silent || g == 0.0f;
            }
        }
        d->silent = d->silent || silent;
    } else {
        d->drGain = 1.0;
        d->drHoldLeft = 0;
    }

    if (channels == 1)
        std::copy(L, L + n, R);
    return channels;
}

double eqBandResponseDb(const EqBand& b, int rate, double freq)
{
    const BandCoefs bc = designBand(b, rate);
    double db = 0;
    for (int s = 0; s < bc.stages; ++s)
        db += coefsResponseDb(bc.c[s], rate, freq);
    return db;
}

double eqResponseDb(const ChainParams& p, int rate, double freq)
{
    double db = 0;
    for (const EqBand& b : p.eq)
        db += eqBandResponseDb(b, rate, freq);
    return db;
}

double compCurveDb(const ChainParams& p, double x)
{
    const double t = p.compThresholdDb, r = std::max(1.0, p.compRatio), w = std::max(0.0, p.compKneeDb);
    if (2 * (x - t) < -w)
        return x;
    if (w > 0 && 2 * std::abs(x - t) <= w)
        return x + (1.0 / r - 1.0) * (x - t + w / 2) * (x - t + w / 2) / (2 * w);
    return t + (x - t) / r;
}

double compAutoMakeupDb(const ChainParams& p)
{
    return (0.0 - compCurveDb(p, 0.0)) / 2.0;
}

} // namespace tc
