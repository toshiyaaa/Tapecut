// SPDX-License-Identifier: GPL-3.0-only
#include "Automation.h"

#include "ChainParams.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace tc {

double AutoParam::get(const ChainParams& p) const
{
    if (band >= 0)
        return bandFlag ? double(p.eq[size_t(band)].*bandFlag) : p.eq[size_t(band)].*bandValue;
    return flag ? double(p.*flag) : p.*value;
}

void AutoParam::set(ChainParams& p, double v) const
{
    if (isSwitch) {
        (band >= 0 ? p.eq[size_t(band)].*bandFlag : p.*flag) = v >= 0.5;
        return;
    }
    (band >= 0 ? p.eq[size_t(band)].*bandValue : p.*value) = std::clamp(v, min, max);
}

double AutoParam::toUnit(double v) const
{
    v = std::clamp(v, min, max);
    if (meter)
        return volumeFrac(v);
    return log ? std::log(v / min) / std::log(max / min) : (v - min) / (max - min);
}

double AutoParam::fromUnit(double u) const
{
    u = std::clamp(u, 0.0, 1.0);
    if (isSwitch)
        return u >= 0.5 ? 1 : 0;
    if (meter)
        return std::clamp(volumeDb(u), min, max);
    return log ? min * std::pow(max / min, u) : min + u * (max - min);
}

const std::vector<AutoParam>& autoParams()
{
    using P = AutoParam;
    using C = ChainParams;
    static const std::vector<AutoParam> list = [] {
        std::vector<AutoParam> v;
        const auto value = [&v](const char* key, P::Stage s, P::Group g, double lo, double hi, double C::*m, bool log = false) {
            v.push_back({key, s, g, lo, hi, log, false, m, nullptr, -1, nullptr, nullptr});
        };
        const auto flag = [&v](const char* key, P::Stage s, P::Group g, bool C::*m) {
            v.push_back({key, s, g, 0, 1, false, true, nullptr, m, -1, nullptr, nullptr});
        };
        value("gain", P::Tone, P::GOutput, -24, 24, &C::masterGainDb);
        value("levelL", P::Channels, P::GChannels, -12, 12, &C::trimLDb);
        value("levelR", P::Channels, P::GChannels, -12, 12, &C::trimRDb);
        value("panL", P::Channels, P::GChannels, -100, 100, &C::panL);
        value("panR", P::Channels, P::GChannels, -100, 100, &C::panR);
        for (const auto& [key, member] : {std::pair{"volumeL", &C::volLDb}, std::pair{"volumeR", &C::volRDb}}) {
            value(key, P::Channels, P::GChannels, kMeterFloorDb, kVolumeTopDb, member);
            v.back().meter = true;
        }
        flag("invertL", P::Channels, P::GChannels, &C::invertL);
        flag("invertR", P::Channels, P::GChannels, &C::invertR);
        flag("nrOn", P::Noise, P::GNoise, &C::nrOn);
        value("nrReduction", P::Noise, P::GNoise, 0, 40, &C::nrReductionDb);
        value("nrSensitivity", P::Noise, P::GNoise, -6, 18, &C::nrSensitivityDb);
        flag("gateOn", P::Tone, P::GGate, &C::gateOn);
        value("gateThreshold", P::Tone, P::GGate, -90, 0, &C::gateThresholdDb);
        value("gateRange", P::Tone, P::GGate, 0, 90, &C::gateRangeDb);
        value("gateAttack", P::Tone, P::GGate, 0.1, 50, &C::gateAttackMs, true);
        value("gateHold", P::Tone, P::GGate, 0, 1000, &C::gateHoldMs);
        value("gateRelease", P::Tone, P::GGate, 5, 2000, &C::gateReleaseMs, true);
        flag("eqOn", P::Tone, P::GEq, &C::eqOn);
        static const char* const names[kEqBands][4] = {{"eq1On", "eq1Freq", "eq1Gain", "eq1Q"}, {"eq2On", "eq2Freq", "eq2Gain", "eq2Q"},
                                                       {"eq3On", "eq3Freq", "eq3Gain", "eq3Q"}, {"eq4On", "eq4Freq", "eq4Gain", "eq4Q"},
                                                       {"eq5On", "eq5Freq", "eq5Gain", "eq5Q"}, {"eq6On", "eq6Freq", "eq6Gain", "eq6Q"}};
        for (int b = 0; b < kEqBands; ++b) {
            v.push_back({names[b][0], P::Tone, P::GEq, 0, 1, false, true, nullptr, nullptr, b, nullptr, &EqBand::on});
            v.push_back({names[b][1], P::Tone, P::GEq, 20, 20000, true, false, nullptr, nullptr, b, &EqBand::freq, nullptr});
            v.push_back({names[b][2], P::Tone, P::GEq, -18, 18, false, false, nullptr, nullptr, b, &EqBand::gainDb, nullptr});
            v.push_back({names[b][3], P::Tone, P::GEq, 0.1, 18, true, false, nullptr, nullptr, b, &EqBand::q, nullptr});
        }
        flag("deOn", P::Tone, P::GDeEsser, &C::deOn);
        value("deFreq", P::Tone, P::GDeEsser, 2000, 12000, &C::deFreqHz, true);
        value("deThreshold", P::Tone, P::GDeEsser, -60, 0, &C::deThresholdDb);
        value("deRange", P::Tone, P::GDeEsser, 0, 24, &C::deRangeDb);
        flag("compOn", P::Tone, P::GComp, &C::compOn);
        value("compThreshold", P::Tone, P::GComp, -60, 0, &C::compThresholdDb);
        value("compRatio", P::Tone, P::GComp, 1.5, 20, &C::compRatio);
        value("compKnee", P::Tone, P::GComp, 0, 24, &C::compKneeDb);
        value("compAttack", P::Tone, P::GComp, 0.1, 200, &C::compAttackMs, true);
        value("compRelease", P::Tone, P::GComp, 5, 2000, &C::compReleaseMs, true);
        value("compMakeup", P::Tone, P::GComp, -12, 24, &C::compMakeupDb);
        flag("limOn", P::Tone, P::GOutput, &C::limOn);
        value("limCeiling", P::Tone, P::GOutput, -12, 0, &C::limCeilingDb);
        value("limRelease", P::Tone, P::GOutput, 1, 1000, &C::limReleaseMs, true);
        flag("ditherOn", P::Silence, P::GOutput, &C::drOn);
        value("ditherThreshold", P::Silence, P::GOutput, -120, -50, &C::drThresholdDb);
        return v;
    }();
    return list;
}

template <class F>
static int findParam(F&& fits)
{
    const auto& v = autoParams();
    const auto it = std::find_if(v.begin(), v.end(), fits);
    return it == v.end() ? -1 : int(it - v.begin());
}
int autoParam(const char* key) { return findParam([&](const AutoParam& a) { return std::strcmp(a.key, key) == 0; }); }
int autoParam(double ChainParams::*value) { return findParam([&](const AutoParam& a) { return a.value && a.value == value; }); }
int autoParam(bool ChainParams::*flag) { return findParam([&](const AutoParam& a) { return a.flag && a.flag == flag; }); }
int autoParam(int band, double EqBand::*value) { return findParam([&](const AutoParam& a) { return a.band == band && a.bandValue && a.bandValue == value; }); }
int autoParam(int band, bool EqBand::*flag) { return findParam([&](const AutoParam& a) { return a.band == band && a.bandFlag && a.bandFlag == flag; }); }

static double bendAt(double k, double u) { return std::abs(k) < 1e-6 ? u : std::expm1(k * u) / std::expm1(k); }

double curveAt(AutoCurve curve, double bend, double u)
{
    u = std::clamp(u, 0.0, 1.0);
    switch (curve) {
    case AutoCurve::Step: return u < 1 ? 0 : 1;
    case AutoCurve::Bend: return bendAt(bend, u);
    case AutoCurve::SCurve: return u < 0.5 ? 0.5 * bendAt(bend, 2 * u) : 1 - 0.5 * bendAt(bend, 2 - 2 * u);
    default: return u;
    }
}

static double between(const AutoParam& param, const AutoPoint& p, const AutoPoint& q, double t)
{
    if (q.at <= p.at || p.value == q.value)
        return p.value;
    if (param.isSwitch || p.curve == AutoCurve::Step)
        return p.value;
    const double f = curveAt(p.curve, p.bend, (t - double(p.at)) / double(q.at - p.at));
    if (param.meter)
        return param.fromUnit(param.toUnit(p.value) + (param.toUnit(q.value) - param.toUnit(p.value)) * f);
    if (param.log)
        return p.value * std::pow(q.value / p.value, f);
    return p.value + (q.value - p.value) * f;
}

double laneValue(const AutoLane& lane, double t, bool before)
{
    const auto& v = lane.points;
    if (v.empty())
        return 0;
    // The first point after t (`before`: at or after)
    const auto it = std::partition_point(v.begin(), v.end(), [&](const AutoPoint& p) { return before ? double(p.at) < t : double(p.at) <= t; });
    if (it == v.begin())
        return v.front().value;
    if (it == v.end())
        return v.back().value;
    const AutoPoint& p = *(it - 1);
    if (before && double(it->at) == t && p.curve != AutoCurve::Step && !autoParams()[size_t(lane.param)].isSwitch)
        return it->value; // where the line arrives
    return between(autoParams()[size_t(lane.param)], p, *it, t);
}

int laneSegment(const AutoLane& lane, int64_t t)
{
    const auto it = std::partition_point(lane.points.begin(), lane.points.end(), [&](const AutoPoint& p) { return p.at <= t; });
    return int(it - lane.points.begin()) - 1;
}

// The part u0..u1 of the way from p to the next point: its points without the last one
static std::vector<AutoPoint> partOf(const AutoPoint& p, double u0, double u1, int64_t at, int64_t to, double value, double middle)
{
    AutoPoint a = p;
    a.at = at;
    a.value = value;
    if (p.curve == AutoCurve::Bend)
        a.bend = p.bend * (u1 - u0);
    if (p.curve != AutoCurve::SCurve || (u0 <= 0 && u1 >= 1))
        return {a};
    a.curve = AutoCurve::Bend;
    if (u1 <= 0.5 || u0 >= 0.5) {
        a.bend = (u1 <= 0.5 ? 2 : -2) * p.bend * (u1 - u0);
        return {a};
    }
    a.bend = 2 * p.bend * (0.5 - u0);
    AutoPoint b = a;
    b.at = at + int64_t(std::llround(double(to - at) * (0.5 - u0) / (u1 - u0)));
    b.value = middle;
    b.bend = -2 * p.bend * (u1 - 0.5);
    return {a, b};
}

int addLanePoint(AutoLane& lane, int64_t t, double still)
{
    auto& v = lane.points;
    if (v.empty()) {
        v.push_back({t, still});
        return 0;
    }
    const int i = laneSegment(lane, t);
    if (i >= 0 && v[size_t(i)].at == t)
        return i;
    AutoPoint n{t, laneValue(lane, double(t))};
    if (i >= 0) {
        AutoPoint& p = v[size_t(i)];
        n.curve = p.curve;
        n.bend = p.bend;
        if (p.curve == AutoCurve::Bend && i + 1 < int(v.size())) {
            const double u = double(t - p.at) / double(v[size_t(i) + 1].at - p.at);
            n.bend = p.bend * (1 - u);
            p.bend *= u;
        }
    } else {
        n.curve = v.front().curve == AutoCurve::Step ? AutoCurve::Step : AutoCurve::Line;
    }
    v.insert(v.begin() + i + 1, n);
    return i + 1;
}

std::vector<CutPoint> cutLane(const AutoLane& lane, int64_t a, int64_t b)
{
    std::vector<CutPoint> out;
    const auto& v = lane.points;
    if (v.empty() || b <= a)
        return out;
    const AutoParam& param = autoParams()[size_t(lane.param)];
    const auto from = [&](int i, int64_t t0, int64_t t1, bool soft) { // the segment after point i, from t0 to t1
        const AutoPoint& p = v[size_t(i)];
        if (i + 1 >= int(v.size())) {
            AutoPoint q = p;
            q.at = t0;
            out.push_back({q, soft});
            return;
        }
        const AutoPoint& q = v[size_t(i) + 1];
        const double span = double(q.at - p.at);
        bool first = true;
        for (const AutoPoint& x : partOf(p, double(t0 - p.at) / span, double(t1 - p.at) / span, t0, t1, between(param, p, q, double(t0)), between(param, p, q, (double(p.at) + double(q.at)) / 2))) {
            out.push_back({x, first ? soft : false});
            first = false;
        }
    };
    int i = laneSegment(lane, a);
    if (i < 0) {
        AutoPoint p = v.front();
        p.at = a;
        p.curve = param.isSwitch ? AutoCurve::Step : AutoCurve::Line;
        out.push_back({p, true});
    } else {
        from(i, a, i + 1 < int(v.size()) ? std::min(b, v[size_t(i) + 1].at) : b, v[size_t(i)].at != a);
    }
    for (++i; i < int(v.size()) && v[size_t(i)].at < b; ++i)
        if (i + 1 < int(v.size()) && v[size_t(i) + 1].at > v[size_t(i)].at)
            from(i, v[size_t(i)].at, std::min(b, v[size_t(i) + 1].at), false);
        else
            out.push_back({v[size_t(i)], false});
    AutoPoint end{b, laneValue(lane, double(b), true), param.isSwitch ? AutoCurve::Step : AutoCurve::Line, 0};
    const bool there = std::any_of(v.begin(), v.end(), [&](const AutoPoint& p) { return p.at == b; });
    out.push_back({end, !there});
    return out;
}

std::vector<AutoPoint> joinCuts(const std::vector<CutPoint>& points, const AutoParam& param)
{
    std::vector<CutPoint> v = points;
    const auto same = [&](double a, double b) { return std::abs(param.toUnit(a) - param.toUnit(b)) < 1e-7; };
    for (bool again = true; again;) {
        again = false;
        for (size_t i = 0; i < v.size() && v.size() > 1; ++i) {
            const AutoPoint& p = v[i].p;
            const CutPoint *a = i > 0 ? &v[i - 1] : nullptr, *b = i + 1 < v.size() ? &v[i + 1] : nullptr;
            bool gone = false;
            if (b && b->p.at == p.at && same(b->p.value, p.value)) // the way on is that of the later one
                gone = true;
            else if (a && b && b->p.at == p.at && a->p.curve == AutoCurve::Step && same(a->p.value, p.value))
                gone = true; // held up to the jump
            else if (!v[i].soft)
                gone = false;
            else if (!a)
                gone = same(b->p.value, p.value);
            else if (!b)
                gone = same(a->p.value, p.value);
            else if (a->p.at == p.at)
                gone = false;
            else if (same(a->p.value, p.value) && (same(p.value, b->p.value) || (a->p.curve == AutoCurve::Step && p.curve == AutoCurve::Step)))
                gone = true;
            else if (!param.isSwitch && a->p.curve == AutoCurve::Line && p.curve == AutoCurve::Line && b->p.at > p.at) {
                const double u = double(p.at - a->p.at) / double(b->p.at - a->p.at);
                const double ua = param.toUnit(a->p.value), ub = param.toUnit(b->p.value);
                gone = std::abs(ua + (ub - ua) * u - param.toUnit(p.value)) < 1e-6;
            }
            if (gone) {
                if (b && b->p.at == p.at)
                    v[i + 1].soft = b->soft && v[i].soft;
                v.erase(v.begin() + long(i));
                again = true;
                break;
            }
        }
    }
    std::vector<AutoPoint> out;
    for (const CutPoint& c : v)
        out.push_back(c.p);
    return out;
}

const AutoLane* findLane(const AutoLanes* lanes, int block, int param)
{
    if (lanes)
        for (const AutoLane& l : *lanes)
            if (l.block == block && l.param == param)
                return &l;
    return nullptr;
}

int linkedParam(int param, const ChainParams& p)
{
    const AutoParam& a = autoParams()[size_t(param)];
    for (const LinkedPair& k : kLinkedPairs)
        if (a.value && a.value == k.right && p.*k.on)
            return autoParam(k.left);
    return param;
}

AutoLanesPtr lanesAtWork(const AutoLanesPtr& lanes, int block, const ChainParams& p)
{
    if (!lanes)
        return nullptr;
    auto out = std::make_shared<AutoLanes>();
    for (const AutoLane& l : *lanes) {
        if (l.block != block || !l.on || l.points.empty() || linkedParam(l.param, p) != l.param)
            continue;
        out->push_back(l);
        for (const LinkedPair& k : kLinkedPairs)
            if (p.*k.on && autoParams()[size_t(l.param)].value == k.left) {
                AutoLane r = l;
                r.param = autoParam(k.right);
                for (AutoPoint& x : r.points)
                    x.value = k.other(x.value);
                out->push_back(std::move(r));
            }
    }
    return out->empty() ? nullptr : AutoLanesPtr(out);
}

AutoLanesPtr lanesWhere(const AutoLanesPtr& lanes, bool (*keep)(const AutoParam&))
{
    if (!lanes)
        return nullptr;
    auto out = std::make_shared<AutoLanes>();
    for (const AutoLane& l : *lanes)
        if (keep(autoParams()[size_t(l.param)]))
            out->push_back(l);
    return out->empty() ? nullptr : AutoLanesPtr(out);
}

std::vector<FxPart> fxInUse(const ChainParams& p, const AutoLanes* lanes, int block)
{
    using C = ChainParams;
    // A lane that takes the setting to anything but `still`
    const auto moved = [&](int param, double still) {
        const AutoLane* l = findLane(lanes, block, linkedParam(param, p));
        return l && l->on && std::any_of(l->points.begin(), l->points.end(), [&](const AutoPoint& x) { return x.value != still; });
    };
    // An automated setting is read from its lane, not from the panel
    const auto automated = [&](int param) {
        const AutoLane* l = param < 0 ? nullptr : findLane(lanes, block, linkedParam(param, p));
        return l && l->on && !l->points.empty();
    };
    const auto on = [&](bool C::*flag) {
        const int param = autoParam(flag);
        return automated(param) ? moved(param, 0) : p.*flag;
    };
    const auto away = [&](double C::*value, double still) {
        const int param = autoParam(value);
        if (!automated(param))
            return p.*value != still;
        const int from = linkedParam(param, p); // R is read from the lane of L
        return moved(param, from != param && value == &C::panR ? -still : still);
    };
    std::vector<FxPart> out;
    const bool pan = p.outChannels == 2 && (away(&C::panL, -100) || away(&C::panR, 100));
    if (p.outChannels == 1 || on(&C::invertL) || on(&C::invertR) || away(&C::trimLDb, 0) || away(&C::trimRDb, 0) || pan || away(&C::volLDb, 0) || away(&C::volRDb, 0))
        out.push_back(FxPart::Channels);
    if (on(&C::nrOn) && !p.nrProfile.empty())
        out.push_back(FxPart::Noise);
    if (on(&C::gateOn))
        out.push_back(FxPart::Gate);
    bool band = false;
    for (int b = 0; b < kEqBands; ++b) {
        const int param = autoParam(b, &EqBand::on);
        band = band || (automated(param) ? moved(param, 0) : p.eq[size_t(b)].on);
    }
    if (on(&C::eqOn) && band)
        out.push_back(FxPart::Eq);
    if (on(&C::deOn))
        out.push_back(FxPart::DeEsser);
    if (on(&C::compOn))
        out.push_back(FxPart::Comp);
    if (on(&C::limOn))
        out.push_back(FxPart::Limiter);
    if (away(&C::masterGainDb, 0))
        out.push_back(FxPart::Gain);
    if (on(&C::drOn))
        out.push_back(FxPart::Dither);
    return out;
}

} // namespace tc
