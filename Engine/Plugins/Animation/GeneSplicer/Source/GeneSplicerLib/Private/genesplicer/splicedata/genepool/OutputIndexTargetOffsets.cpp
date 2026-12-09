// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "genesplicer/splicedata/genepool/OutputIndexTargetOffsets.h"

#include <algorithm>
#include <cstdint>

namespace gs4 {

OutputIndexTargetOffsets::OutputIndexTargetOffsets(std::uint16_t jointCount, MemoryResource* memRes_) :
    offsets{jointCount, 9u, memRes_} {
}

const Matrix2D<std::size_t>& OutputIndexTargetOffsets::get() const {
    return offsets;
}

void OutputIndexTargetOffsets::reset() {
    std::fill(offsets.data(), offsets.data() + offsets.size(), std::size_t{});
}

void OutputIndexTargetOffsets::mapOutputIndex(std::uint16_t jointIndex,
                                              std::uint8_t outputOffset,
                                              ConstArrayView<std::uint16_t> targetOutputIndices) {
    // The table is jointCount x 9; callers hand it the pool's own joints and offsets, but the write is bounded here
    // too so the table can never be the thing that overruns.
    if ((jointIndex >= offsets.rowCount()) || (outputOffset >= offsets.columnCount())) {
        return;
    }
    // At uint16 width a joint index above 7281 would wrap onto another joint's output index.
    const std::uint32_t outputIndex = static_cast<std::uint32_t>(jointIndex) * 9u + outputOffset;
    const auto rowIt = std::find(targetOutputIndices.begin(), targetOutputIndices.end(), outputIndex);
    if (rowIt == targetOutputIndices.end()) {
        return;
    }
    offsets[jointIndex][outputOffset] = static_cast<std::size_t>(std::distance(targetOutputIndices.begin(), rowIt));
}

}  // namespace gs4
