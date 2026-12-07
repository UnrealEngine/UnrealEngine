// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <cstddef>
#include <limits>

namespace pmatests {

// The record ArenaMemoryResource places at the head of each region's block, ahead of the region's bytes, and the
// expressions the arena sizes it and bounds a block by.
template<typename T>
constexpr std::size_t alignedSize() {
    return ((sizeof(T) + alignof(std::max_align_t) - 1ul) / alignof(std::max_align_t)) * alignof(std::max_align_t);
}

struct ArenaRecord {
    void* previous;
    std::size_t size;

    static constexpr std::size_t maxSize() {
        return static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max());
    }
};

}  // namespace pmatests
