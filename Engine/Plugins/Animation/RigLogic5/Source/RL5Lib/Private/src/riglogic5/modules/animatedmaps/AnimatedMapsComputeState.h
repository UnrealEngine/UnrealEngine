// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "riglogic5/TypeDefs.h"
#include "riglogic5/modules/LaneListsState.h"
#include "riglogic5/riglogic/Modules.h"
#include "riglogic5/system/simd/LaneWidths.h"

#include <cstddef>

namespace rl5 {

// Per LOD of the rig, since the unit's steps of two LOD plans are ones an integrator may run at once, the lane lists
// of one evaluate.
class AnimatedMapsState final : public TiledLaneListsState {
public:
    AnimatedMapsState(std::size_t numLODs_, Lane lanes_, const LaneTiling& tiling_, MemoryResource* memRes);
    ~AnimatedMapsState() override;

    bool compatible(const ComputeUnit* unit, Lane numLanes) const override;
};

}  // namespace rl5
