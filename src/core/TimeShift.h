// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Time shift: a part of the program made faster or slower at the same pitch. Speech is joined from pieces of the
// recording (Splice.h); music goes through the R3 engine of the Rubber Band Library.
// The result is a source of its own that remembers what it was made from. It is always made from the
// original sound in one pass, also when the speed is changed again, so repeated changes add no loss.

#include "Timeline.h"

#include <QByteArray>
#include <QString>

#include <atomic>
#include <memory>
#include <utility>
#include <vector>

namespace tc {

enum class ShiftMode {
    Mono = 0,     // every source has one channel
    Linked = 1,   // L and R share sound (stereo): kept in step, so the image stays
    Separate = 2, // L and R have nothing in common (a microphone each): each on its own
};

struct TimeShift {
    ClipList clips;       // what it is made from: the part and a little before and after it, never time-shifted clips
    RepairsPtr repairs;   // of those sources, as they were
    FadeShape shape = FadeShape::EqualPower; // of the crossfades in `clips`
    ShiftMode mode = ShiftMode::Linked;
    bool voice = true;    // speech; else music
    int64_t from = 0, to = 0;       // the part itself, in `clips`
    int64_t outFrom = 0, outTo = 0; // the same in the result
    int64_t frames = 0;             // length of the result
    double factor() const { return double(outTo - outFrom) / double(std::max<int64_t>(1, to - from)); }
    double speedPercent() const { return 100.0 / factor(); }
};
using TimeShiftPtr = std::shared_ptr<const TimeShift>;

inline constexpr double kMinSpeed = 50.0, kMaxShiftSpeed = 200.0; // per cent

// The program with every time-shifted clip put back to what it was made from.
struct OriginalProgram {
    ClipList clips;
    std::vector<std::pair<int64_t, int64_t>> knots; // position now, position in `clips`; straight lines between
    int64_t fromNow(int64_t t) const;
};
OriginalProgram originalProgram(const ClipList& clips, const SourceMap& sources);

ShiftMode shiftModeFor(const ClipList& clips, const SourceMap& sources, const RepairsPtr& repairs, int rate);

// Describes [a, b) of `original` made `outLength` frames long, with up to `before` / `after` frames around it.
TimeShift describeShift(const ClipList& original, int64_t a, int64_t b, int64_t outLength, int64_t before, int64_t after, bool voice);

// Makes the sound: `out` holds shift.frames frames, interleaved (one channel in Mono mode, else two).
// `ready`: frames finished so far. False: cancelled or failed.
bool renderShift(const TimeShift& shift, const SourceMap& sources, int rate, float* out,
                 std::atomic<int64_t>* ready = nullptr, std::atomic<bool>* cancel = nullptr);

// The same as a source with a cache file; made before: taken from the cache.
std::shared_ptr<Source> makeShifted(const TimeShiftPtr& shift, const SourceMap& sources, int rate, const QString& cacheDir,
                                    std::atomic<int>* progress, std::atomic<bool>* cancel, QString* error); // progress 0..1000

// Puts `made` (from describeShift with the same range) in the place of [a, b); null: the original comes back.
ClipList placeShift(const ClipList& clips, const OriginalProgram& original, int64_t a, int64_t b,
                    int madeId, const TimeShift* made, int64_t joinFrames);

} // namespace tc
