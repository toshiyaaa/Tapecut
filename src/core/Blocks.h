// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Blocks: the program divided into named parts (an imported file, a part split off), so it stays visible what
// is what. Every clip belongs to a block, a block is one unbroken run of clips. Blocks can be put into
// groups, which need not lie side by side.

#include "../dsp/ChainParams.h"
#include "Timeline.h"

#include <QString>

#include <functional>
#include <vector>

namespace tc {

inline constexpr int kBlockColors = 8;

struct Block {
    int id = 0;
    QString name;
    int color = 0; // 0 .. kBlockColors - 1
    int group = 0; // 0: none
    ChainParamsPtr fx; // effects of its own (null: none)
    bool cut = false;  // did not fit into the range it was put in: marked with a plus while there is more of it
    bool operator==(const Block&) const = default;
};
struct BlockGroup {
    int id = 0;
    QString name;
    int color = 0;
    bool operator==(const BlockGroup&) const = default;
};
struct BlockData {
    std::vector<Block> blocks; // also those no clip uses now (the clipboard may bring them back)
    std::vector<BlockGroup> groups;
    bool operator==(const BlockData&) const = default;
    const Block* find(int id) const;
    Block* find(int id);
    const BlockGroup* group(int id) const;
    BlockGroup* group(int id);
};

struct BlockSpan {
    int id = 0;
    int first = 0, last = 0; // clips [first, last)
    int64_t from = 0, to = 0;
};
std::vector<BlockSpan> blockSpans(const ClipList& clips); // without the gaps
const BlockSpan* spanOf(const std::vector<BlockSpan>& spans, int id);
int blockAt(const ClipList& clips, int64_t t); // 0: none, a gap; the end belongs to the last block
// Empty space between blocks: silent, not part of any block
bool gapAt(const ClipList& clips, int64_t t, int64_t* from, int64_t* to);
bool closeGaps(ClipList& clips, int64_t a, int64_t b); // those in [a, b); what follows moves up

using SourceName = std::function<QString(int source)>;
// Gives every clip a block and every run a block of its own: what is cut off by something put in between
// becomes "name (2)". Without any blocks yet, each stretch of one source is one.
void tidyBlocks(ClipList& clips, BlockData& data, const SourceName& name);

int addBlock(BlockData& data, const QString& name, int group = 0, int color = -1); // returns its id; the name is made unique
bool splitBlock(ClipList& clips, BlockData& data, int64_t t);                      // false: nothing to split there
int blockFromRange(ClipList& clips, BlockData& data, int64_t a, int64_t b);        // the range as a block of its own
bool joinBlocks(ClipList& clips, const std::vector<int>& ids);                     // those side by side become one
void renewBlocks(ClipList& piece, BlockData& data, const ClipList& program);       // copies of blocks the program has: new ones

// Puts the blocks into one group: blocks of several groups bring their whole groups along (the groups are joined),
// blocks without a group join the group of the others, a part of one group becomes a group of its own.
int groupBlocks(const ClipList& clips, BlockData& data, const std::vector<int>& ids, const QString& baseName); // 0: nothing changed
bool ungroupBlocks(BlockData& data, const std::vector<int>& ids);

// The blocks in this order; those left out are dropped. Joins between blocks that are no longer
// neighbours are undone, with all of their sound back.
// Gaps stay between neighbours; the one before the first block only with `lead`.
ClipList arrangeBlocks(ClipList clips, const std::vector<int>& order, bool lead = false);
// Moves blocks in time and leaves all others where they are. What they leave behind is a gap, and so is the
// space before a block moved past the end. Where a block comes to lie over another one, the two are
// crossfaded over all they have in common; one put into the middle of a longer one splits it; one that is
// covered completely is gone (`covered`). `join`: length of the crossfades at such a split.
// The blocks with all of their sound: what a crossfade between one of `ids` and another block hides is counted too.
std::vector<BlockSpan> fullSpans(const ClipList& clips, const std::vector<int>& ids);
bool moveBlocks(ClipList& clips, const std::vector<int>& ids, int64_t delta, int64_t join, std::vector<int>* covered = nullptr);
std::vector<int> orderMoved(const ClipList& clips, const std::vector<int>& ids, int before); // `before` 0: to the end

// Blocks go over to another row of clips (the other deck) and leave empty space. Returns their new ids there.
std::vector<int> transferBlocks(ClipList& from, const BlockData& fromData, ClipList& to, BlockData& toData, const std::vector<int>& ids, int64_t delta,
                                int64_t join, std::vector<int>* covered);
// Moves one end of a block by `delta`: shorter, or longer as far as the recording goes. The other blocks stay
// (a gap opens, or an overlap is crossfaded); with `ripple` what follows moves along instead.
bool trimBlock(ClipList& clips, int id, bool start, int64_t delta, bool ripple, const SourceMap& sources);
// A cut inside a block (clips[join] begins there): is something missing between its two sides?
bool isCut(const ClipList& clips, int join);
// Moves the end of what is before the cut, or with `later` the beginning of what is after it; what follows moves
// along. Brings back what was cut out. `healed`: the two sides meet again without a cut.
bool trimCut(ClipList& clips, int join, bool later, int64_t delta, const SourceMap& sources, bool* healed = nullptr);
int64_t healsAt(const ClipList& clips, int join, bool later); // the delta at which they meet (0: never)
// The crossfade at a join: its length (0: none, a hard cut in the middle; nothing moves) and curve (-1: from the settings)
void setCrossfade(ClipList& clips, int join, int64_t frames, int shape, const SourceMap& sources);
// Puts `piece` into [a, b), whose length stays: what was there goes, too little leaves empty space, what is too much stays out
struct Fitted { int64_t empty = 0, left = 0; };
Fitted fitInto(ClipList& clips, BlockData& data, int64_t a, int64_t b, ClipList piece);
bool eraseBlock(ClipList& clips, int id, bool close); // leaves a gap, or closes up
// Is [a, b) exactly a gap? Then the blocks at its two sides (0: none).
bool besideGap(const ClipList& clips, int64_t a, int64_t b, int* left, int* right);

// The two ends of a block
enum class EdgeMode { Plain = 0, Fade = 1, Crossfade = 2 };
struct Edge {
    EdgeMode mode = EdgeMode::Plain;
    int64_t frames = 0;
    int shape = -1; // FadeShape; -1: the usual one
};
Edge blockEdge(const ClipList& clips, int id, bool start);
// What follows a gap stays where it is: the gap takes up the change of length, as far as it can.
void setBlockEdge(ClipList& clips, int id, bool start, const Edge& edge, FadeShape shape, const SourceMap& sources);
double blockGain(const ClipList& clips, int id);
void setBlockGain(ClipList& clips, int id, double db); // the clips keep their differences

ClipList withoutBlocks(ClipList clips);
// The blocks of `from` on clips that hold the same program at other places: `place` says where a position went.
void stampBlocks(ClipList& clips, const ClipList& from, const std::function<int64_t(int64_t)>& place, int64_t tolerance);

// What is exported as one file: a group, or a block without one, in the order they start.
struct BlockUnit {
    QString name;
    int group = 0;
    std::vector<int> ids;
    int64_t length = 0;
};
std::vector<BlockUnit> blockUnits(const ClipList& clips, const BlockData& data);

} // namespace tc
