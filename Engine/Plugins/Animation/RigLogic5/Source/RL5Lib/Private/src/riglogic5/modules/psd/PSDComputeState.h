// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "riglogic5/TypeDefs.h"
#include "riglogic5/modules/LaneListsState.h"
#include "riglogic5/modules/psd/PSDComputeUnit.h"
#include "riglogic5/riglogic/Modules.h"
#include "riglogic5/system/simd/LaneWidths.h"

namespace rl5 {

// The unit's working memory in one instance: per LOD of the rig the lane lists of its chunk.
class PSDComputeState final : public TiledLaneListsState {
public:
    PSDComputeState(const PSDComputeUnit& unit, Lane lanes_, MemoryResource* memRes);
    ~PSDComputeState() override;

    bool compatible(const ComputeUnit* unit, Lane numLanes) const override;
};

}  // namespace rl5
