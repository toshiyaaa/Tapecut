// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Non-destructive edit list: the program is a row of clips, each a piece of a source
// (or silence) with its own gain and fades. Cutting only changes this list.

#include "Repair.h"
#include "Source.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace tc {

enum class FadeShape { Linear = 0, EqualPower = 1, Fast = 2, Slow = 3, SCurve = 4 };
inline constexpr int kFadeShapeCount = 5;
// Gain of a fade-in at x (0..1). A fade-out uses fadeCurve(shape, 1 - x).
double fadeCurve(FadeShape shape, double x);
QString fadeShapeName(FadeShape shape);

inline constexpr int kGapBlock = -1;

// The automation this clip lay under when it was last at rest (Follow.h): time there = place in the source + shift
struct FollowStamp {
    std::shared_ptr<const std::vector<struct AutoLane>> lanes; // null: new sound
    int64_t shift = 0;
    int block = 0;
    bool operator==(const FollowStamp&) const { return true; } // no difference between clips
};

struct Clip {
    int source = -1;          // -1: silence
    int64_t srcStart = 0;     // first frame in the source
    int64_t length = 0;       // frames
    // A fade may span several clips: the offsets say where in the curve this clip begins / ends.
    int64_t fadeIn = 0;       // whole fade-in length
    int64_t fadeInOffset = 0; // how far into the fade-in the clip starts
    int64_t fadeOut = 0;      // whole fade-out length
    int64_t fadeOutOffset = 0; // how far before the end of the fade-out the clip ends
    FadeShape fadeInShape = FadeShape::EqualPower;
    FadeShape fadeOutShape = FadeShape::EqualPower;
    double gainDb = 0.0;
    int64_t xfade = 0;        // crossfade with the previous clip: total frames, centred on the join
    // Without sound beyond the cut the two clips were laid over each other for the crossfade: what was
    // taken off the end of the previous clip and off the beginning of this one.
    int64_t xTrimBefore = 0, xTrim = 0;
    int block = 0;            // which block it belongs to (Blocks.h); 0: not said, kGapBlock: empty space between blocks
    int xShape = -1;          // curve of the crossfade (FadeShape); -1: the one from the settings
    FollowStamp follow;

    bool operator==(const Clip&) const = default;
};

using ClipList = std::vector<Clip>;

int64_t totalLength(const ClipList& clips);
int64_t clipStart(const ClipList& clips, int index);
// Index of the clip that contains frame t (t == length gives clips.size()).
int clipAt(const ClipList& clips, int64_t t);

// Editing helpers. All keep the list contiguous (clips play back to back).
int splitAt(ClipList& clips, int64_t t);                 // returns the index of the clip that starts at t
ClipList extract(const ClipList& clips, int64_t a, int64_t b);
void erase(ClipList& clips, int64_t a, int64_t b);
void insert(ClipList& clips, int64_t t, const ClipList& piece);
void mergeAdjacent(ClipList& clips);                     // joins pieces that continue each other

// Where timeline position t of `before` is after an edit made it `after`: the same sound,
// found by its source frame (the one nearest t when the sound is there more than once).
// When the sound at t was removed, the position moves to where the removed part was.
int64_t remapPosition(const ClipList& before, const ClipList& after, int64_t t);

// What happens at the join when a range is deleted.
enum class JoinMode { None = 0, Crossfade = 1, Fades = 2 };
struct JoinSettings {
    JoinMode mode = JoinMode::Crossfade;
    int64_t frames = 0; // crossfade length, or each fade's length
    FadeShape shape = FadeShape::EqualPower;
};
// Applies the join treatment at timeline position t (a clip boundary).
void treatJoin(ClipList& clips, int64_t t, const JoinSettings& js);
// Crossfade between clip i - 1 and clip i (0: none). Where the sound ends at the cut, the clips are laid over
// each other and the program gets shorter. Returns the length it got (at most a third of either clip on each side).
int64_t setJoin(ClipList& clips, int i, int64_t frames, const SourceMap& sources);
void restoreJoin(ClipList& clips, int i); // takes the crossfade away and brings back what was laid over
// Fades over a range (may cover several clips). Splits the clips at a and b.
void fadeInRange(ClipList& clips, int64_t a, int64_t b, FadeShape shape);
void fadeOutRange(ClipList& clips, int64_t a, int64_t b, FadeShape shape);
void clearFades(ClipList& clips, int64_t a, int64_t b);
// Clip gain over a range (splits at a and b).
void gainRange(ClipList& clips, int64_t a, int64_t b, double addDb);

// The edit list made ready for playback / export, with crossfade overlaps resolved.
class RenderPlan {
public:
    struct Item {
        SourcePtr src;      // null: silence (or a missing file)
        std::shared_ptr<const SourceRepairs> repairs; // null: none
        int sourceId = -1;
        int block = 0;
        bool missing = false; // the clip's file is not loaded
        int64_t start = 0;  // timeline
        int64_t srcStart = 0;
        int64_t length = 0;
        int64_t pre = 0, post = 0; // crossfade overlap before / after
        int64_t fadeIn = 0, fadeInOffset = 0, fadeOut = 0, fadeOutOffset = 0;
        FadeShape fadeInShape = FadeShape::Linear, fadeOutShape = FadeShape::Linear;
        FadeShape preShape = FadeShape::EqualPower, postShape = FadeShape::EqualPower; // linear where the same sound runs on over the join
        double gain = 1.0;
    };

    RenderPlan() = default;
    RenderPlan(const ClipList& clips, const SourceMap& sources, FadeShape crossfadeShape, const RepairsPtr& repairs = nullptr);

    RenderPlan withRepairs(const RepairsPtr& repairs) const; // the same edits, other repairs

    // Only the items `keep` says, at their places
    RenderPlan subset(const std::function<bool(const Item&)>& keep) const;
    // Several plans at once; each item is changed by its factor (one for each plan and item)
    static RenderPlan together(const std::vector<std::shared_ptr<const RenderPlan>>& plans, const std::function<double(int plan, const Item&)>& gain);

    int64_t length() const { return m_length; }
    bool empty() const { return m_length == 0; }
    // Mixes the program into L and R (both always filled; mono sources go to both).
    // Frames outside 0..length() are silence.
    void render(int64_t pos, int frames, float* L, float* R) const;

    const std::vector<Item>& items() const { return m_items; }
    // Gain of item i at timeline frame t (fades, crossfades and clip gain).
    double gainAt(int i, int64_t t) const;

private:
    void findEnds();
    std::vector<Item> m_items;
    std::vector<int64_t> m_ends; // start + length + post, for the search
    int64_t m_length = 0;
    FadeShape m_xShape = FadeShape::EqualPower;
};

using RenderPlanPtr = std::shared_ptr<const RenderPlan>;

} // namespace tc
