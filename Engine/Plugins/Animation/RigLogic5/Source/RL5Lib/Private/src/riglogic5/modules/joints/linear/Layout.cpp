// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic5/modules/joints/linear/Layout.h"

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

}  // namespace linear

}  // namespace rl5
