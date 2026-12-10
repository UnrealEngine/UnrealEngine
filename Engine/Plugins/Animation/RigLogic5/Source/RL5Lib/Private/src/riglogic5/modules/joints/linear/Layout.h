// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "riglogic5/modules/joints/JointStorage.h"
#include "riglogic5/types/Aliases.h"
#include "riglogic5/types/Extent.h"

#include <cstddef>
#include <cstdint>

namespace rl5 {

namespace linear {

// The block height of a group of `rows` among the instruction set's `heights`, widest first: the one whose walk
// reads the fewest rows (the rows padded to half the block height: the vectors over a last block read that many,
// whatever fewer it stores), a block below sixteen
// rows weighing six to a wider block's four (measured: a quarter-width block must at least halve the rows to win),
// ties to the widest.
std::uint32_t blockHeightOf(std::uint32_t rows, ConstArrayView<std::uint32_t> heights);

// The zeroed values JointStorage::values ends with: the most a walk at the height blockHeightOf selects reads past a
// group's last column, the rows it reads less the group's. Among the heights weighed alike the selection reads the
// fewest, so the narrowest of the lightest bounds it at half its height less one (reached a row past a block), and a
// heavier height wins only where it reads fewer still; the tile reads at most three past. None without heights.
std::uint32_t slackOf(ConstArrayView<std::uint32_t> heights);

// The rows of a group laid in the block order at `blockHeight` ahead of its interleaved block (laysInterleavedBlock),
// every row where it has none: the one derivation of whether layOutBlocks interleaves. A function of the block height
// alone, so every instruction set and storage that walks the height reads one order.
std::uint32_t aheadRowsOf(Extent dimensions, std::uint32_t blockHeight);

// A group's row-major values in TWriter's block order at TWriter::blockHeight(), the rows aheadRowsOf names whole, the
// rows behind them as one interleaved block four columns at a time: a chunk's full rows, column after column, then its
// half rows (the last chunk's columns % 4 alike), which is TWriter's block order over the chunk's columns alone, so
// every value is written once. Inside a set's target region it calls TWriter, whose type carries the set, and
// out-of-line functions of baseline translation units, never an inline function shared with baseline code: that is one
// symbol over units of different sets, the linker keeping any set's copy for every caller.
template<typename TWriter, typename T>
void layOutBlocks(T* values, const float* rowMajor, Extent dimensions) {
    const std::uint32_t aheadRows = aheadRowsOf(dimensions, TWriter::blockHeight());
    T* chunk = values + TWriter::optimize(values, rowMajor, Extent{aheadRows, dimensions.cols}, dimensions.cols);
    if (aheadRows == dimensions.rows) {
        return;
    }
    const float* const interleaved = rowMajor + static_cast<std::size_t>(aheadRows) * dimensions.cols;
    const std::uint32_t interleavedRows = dimensions.rows - aheadRows;
    for (std::uint32_t first = 0u; first < dimensions.cols; first += 4u) {
        const std::uint32_t left = dimensions.cols - first;
        const Extent inChunk{interleavedRows, (left < 4u) ? left : 4u};
        chunk += TWriter::optimize(chunk, interleaved + first, inChunk, dimensions.cols);
    }
}

}  // namespace linear

}  // namespace rl5
