// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Automation follows the sound: every clip remembers the lanes it lay under and where (Clip::follow), so after
// any edit - moved, cut, pasted, also on the other deck - the lanes are put together again from its pieces.

#include "Blocks.h"

namespace tc {

void stampLanes(ClipList& clips, const AutoLanesPtr& lanes); // as they are now
// Brings the lanes of a deck in line with its clips, and stamps them. `params`: of the deck, for places that
// come from where a setting was not automated.
void followClips(ClipList& clips, AutoLanesPtr& lanes, const ChainParams& params, const BlockData& blocks);

} // namespace tc
