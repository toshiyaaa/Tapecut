// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Automation: effect settings that change along the timeline. A lane holds the points of one setting;
// between two points the first one says how the value moves on.

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace tc {

struct ChainParams;
struct EqBand;

enum class AutoCurve { Line = 0, Step = 1, Bend = 2, SCurve = 3 };

struct AutoPoint {
    int64_t at = 0;
    double value = 0;
    AutoCurve curve = AutoCurve::Line; // up to the next point
    double bend = 0;                   // Bend: > 0 starts slowly, < 0 starts fast; SCurve: how strongly
    bool operator==(const AutoPoint&) const = default;
};
struct AutoLane {
    int param = 0;  // place in autoParams()
    int block = 0;  // 0: the deck or the master, else the effects of this block
    bool on = true; // off: the points stay, the setting on the panel counts
    std::vector<AutoPoint> points; // in order; two at the same time make a jump
    bool operator==(const AutoLane&) const = default;
};
using AutoLanes = std::vector<AutoLane>;
using AutoLanesPtr = std::shared_ptr<const AutoLanes>;

// The settings that can be automated
struct AutoParam {
    enum Stage { Channels, Noise, Tone, Silence }; // where in the chain (which delay)
    enum Group { GChannels, GNoise, GGate, GEq, GDeEsser, GComp, GOutput };
    const char* key; // in project files
    Stage stage;
    Group group;
    double min, max;
    bool log;
    bool isSwitch;
    double ChainParams::*value;
    bool ChainParams::*flag;
    int band; // EQ (-1: none)
    double EqBand::*bandValue;
    bool EqBand::*bandFlag;
    bool meter = false; // drawn, and moving, on the scale of the level meter; silence at the bottom

    double get(const ChainParams& p) const;
    void set(ChainParams& p, double v) const;
    double toUnit(double v) const; // 0..1 as drawn
    double fromUnit(double u) const;
};
const std::vector<AutoParam>& autoParams();
int autoParam(const char* key); // -1: unknown
int autoParam(double ChainParams::*value);
int autoParam(bool ChainParams::*flag);
int autoParam(int band, double EqBand::*value);
int autoParam(int band, bool EqBand::*flag);

double curveAt(AutoCurve curve, double bend, double u); // 0..1 -> 0..1
// Value at time t; `before`: just before it (they differ at a jump)
double laneValue(const AutoLane& lane, double t, bool before = false);
int laneSegment(const AutoLane& lane, int64_t t); // the point before or at t (-1: none)
// A new point on the line, which keeps its form. Returns its index.
int addLanePoint(AutoLane& lane, int64_t t, double still);
// What a lane is in [a, b): with points at both ends (`soft`: they were not there before)
struct CutPoint { AutoPoint p; bool soft = false; };
std::vector<CutPoint> cutLane(const AutoLane& lane, int64_t a, int64_t b);
// Takes away the soft points that change nothing
std::vector<AutoPoint> joinCuts(const std::vector<CutPoint>& points, const AutoParam& param);

const AutoLane* findLane(const AutoLanes* lanes, int block, int param);
// The lanes at work for one chain (null: none), with those of R made from L where they are linked
AutoLanesPtr lanesAtWork(const AutoLanesPtr& lanes, int block, const ChainParams& p);
int linkedParam(int param, const ChainParams& p); // that of L when it is one of R and they are linked
AutoLanesPtr lanesWhere(const AutoLanesPtr& lanes, bool (*keep)(const AutoParam&));

// Which parts of a chain change the sound: switched on, moved away from where they do nothing, or automated
enum class FxPart { Channels, Noise, Gate, Eq, DeEsser, Comp, Limiter, Gain, Dither };
std::vector<FxPart> fxInUse(const ChainParams& p, const AutoLanes* lanes, int block = 0);

} // namespace tc
