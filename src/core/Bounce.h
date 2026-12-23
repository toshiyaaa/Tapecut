// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Bouncing blocks: they are written to an audio file of their own, with their effects, levels, fades, crossfades
// and automation, and one block with this file takes their place. The effects of the deck can be put in too;
// those of the master of two decks never are.

#include "Exporter.h"
#include "Project.h"

namespace tc {

struct BouncePiece {
    DeckState deck;       // the blocks alone, from the first frame of the file on
    int64_t from = 0;     // where they are on the timeline
    int64_t length = 0;
    int64_t before = 0;   // the file has this much more at its beginning (and some at its end), for crossfades
    int first = 0, last = 0; // their clips [first, last)
    QString name;
    int color = 0;
};
enum class BounceProblem { None, Nothing, BlocksBetween };
// The blocks, with all the others of their groups. BlocksBetween: others lie between them on the deck.
std::vector<int> withGroups(const ClipList& clips, const BlockData& data, const std::vector<int>& ids);
BounceProblem cutBounce(const DeckState& deck, const std::vector<int>& ids, const SourceMap& sources, bool withDeck, BouncePiece* out);
// Writes the file (32 bit float, rate of the project)
ExportResult writeBounce(const BouncePiece& piece, const SourceMap& sources, const RepairsPtr& repairs, FadeShape shape, int rate, int threads,
                       const QString& path, const std::function<void(double)>& progress, std::atomic<bool>* cancel);
int placeBounce(ClipList& clips, BlockData& data, const AutoLanesPtr& lanes, const BouncePiece& piece, int source); // returns the new block
bool hasDeckEffects(const DeckState& deck); // its settings are not all at rest, or it has automation
bool resetDeck(DeckState& deck);            // takes them away (1CH or 2CH stays)

} // namespace tc
