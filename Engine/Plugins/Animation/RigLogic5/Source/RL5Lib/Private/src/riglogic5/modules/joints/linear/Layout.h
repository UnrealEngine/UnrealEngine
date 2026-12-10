// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "riglogic5/modules/joints/JointStorage.h"
#include "riglogic5/types/Aliases.h"
#include "riglogic5/types/Extent.h"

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

// A group whose last block is a half block behind a full block (laysInterleavedBlock) holds those two blocks four
// columns at a time: a chunk's full rows, column after column, then its half rows (the last chunk's columns % 4 alike),
// relaid in place from the block order. A function of the block height alone, so every instruction set and storage that
// walks the height reads one order; the number of values does not change. Instantiated in Layout.cpp alone, for float
// and std::uint16_t: a body a set's kernel TU instantiated would be one symbol over TUs of different instruction sets,
// the linker keeping any set's copy for every caller.
template<typename T>
void interleaveHalfBlock(T* values, Extent dimensions, std::uint32_t blockHeight);

}  // namespace linear

}  // namespace rl5
