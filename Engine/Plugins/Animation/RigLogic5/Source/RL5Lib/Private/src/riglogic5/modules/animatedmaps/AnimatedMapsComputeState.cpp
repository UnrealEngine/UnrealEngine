// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic5/modules/animatedmaps/AnimatedMapsComputeState.h"
#include "riglogic5/modules/animatedmaps/AnimatedMapsComputeUnit.h"

#include <cstddef>

namespace rl5 {

AnimatedMapsState::AnimatedMapsState(std::size_t numLODs_, Lane lanes_, const LaneTiling& tiling_, MemoryResource* memRes) :
    TiledLaneListsState{numLODs_, lanes_, tiling_, memRes} {
}

bool AnimatedMapsState::compatible(const ComputeUnit* unit, Lane numLanes) const {
    const auto& compiled = *static_cast<const AnimatedMapsUnit*>(unit);
    return (numLanes == lanes) && (compiled.laneTiling == tiling) && (compiled.numLODs == laneLists.size());
}

AnimatedMapsState::~AnimatedMapsState() = default;

}  // namespace rl5
