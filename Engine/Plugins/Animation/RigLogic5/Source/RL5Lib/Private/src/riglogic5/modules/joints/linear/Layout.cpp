// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "riglogic5/modules/joints/linear/Layout.h"

#include "riglogic5/modules/joints/linear/InterleavedBlock.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace rl5 {

namespace linear {

namespace {

std::uint64_t costPerRowOf(std::uint32_t candidate) {
    return (candidate >= 16u) ? 4u : 6u;
}

}  // namespace

std::uint32_t blockHeightOf(std::uint32_t rows, ConstArrayView<std::uint32_t> heights) {
    std::uint32_t blockHeight = heights[heights.size() - 1ul];
    std::uint64_t leastCost = ~std::uint64_t{};
    for (const std::uint32_t candidate : heights) {
        const std::uint64_t cost = costPerRowOf(candidate) * paddedRowsOf(rows, candidate / 2u);
        if (cost < leastCost) {
            leastCost = cost;
            blockHeight = candidate;
        }
    }
    return blockHeight;
}

std::uint32_t slackOf(ConstArrayView<std::uint32_t> heights) {
    std::uint32_t narrowest = 0u;
    std::uint64_t lightest = ~std::uint64_t{};
    for (const std::uint32_t candidate : heights) {
        if (costPerRowOf(candidate) <= lightest) {
            lightest = costPerRowOf(candidate);
            narrowest = candidate;
        }
    }
    return (narrowest == 0u) ? 0u : (narrowest / 2u) - 1u;
}

template<typename T>
void interleaveHalfBlock(T* values, Extent dimensions, std::uint32_t blockHeight) {
    const Region region = regionOf(dimensions.rows, dimensions.cols, blockHeight, blockHeight / 2u);
    if (!laysInterleavedBlock(region)) {
        return;
    }
    const std::size_t columns = dimensions.cols;
    const std::size_t halfRows = dimensions.rows % blockHeight;
    T* chunk = values + (region.rows.sizePaddedToLastFullBlock - blockHeight) * columns;
    T* half = chunk + blockHeight * columns;
    for (std::size_t first = 0ul; first < columns; first += 4ul) {
        const std::size_t inChunk = std::min(columns - first, std::size_t{4ul});
        T* const fullEnd = chunk + inChunk * blockHeight;
        std::rotate(fullEnd, half, half + inChunk * halfRows);
        chunk = fullEnd + inChunk * halfRows;
        half += inChunk * halfRows;
    }
}

template void interleaveHalfBlock<float>(float* values, Extent dimensions, std::uint32_t blockHeight);
template void interleaveHalfBlock<std::uint16_t>(std::uint16_t* values, Extent dimensions, std::uint32_t blockHeight);

}  // namespace linear

}  // namespace rl5
