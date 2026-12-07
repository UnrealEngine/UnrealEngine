// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "riglogic5/TypeDefs.h"
#include "riglogic5/modules/LaneListsState.h"
#include "riglogic5/modules/rbf/RBFComputeUnit.h"
#include "riglogic5/riglogic/Modules.h"
#include "riglogic5/system/simd/LaneWidths.h"

namespace rl5 {

// The lane lists of every LOD of the rig the unit is dispatched at, filled by the LOD's Prepare chunk once per lane
// generation. `compatible`: the same number of lanes and a unit whose `numLODs` and lane tiling are the ones the state was
// sized for.
class RBFComputeState final : public TiledLaneListsState {
public:
    RBFComputeState(const RBFComputeUnit& unit, Lane lanes_, MemoryResource* memRes);
    ~RBFComputeState() override;

    bool compatible(const ComputeUnit* unit, Lane numLanes) const override;
};

}  // namespace rl5
