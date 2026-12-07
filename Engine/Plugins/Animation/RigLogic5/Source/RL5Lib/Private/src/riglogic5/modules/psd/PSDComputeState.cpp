// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic5/modules/psd/PSDComputeState.h"

namespace rl5 {

PSDComputeState::PSDComputeState(const PSDComputeUnit& unit, Lane lanes_, MemoryResource* memRes) :
    TiledLaneListsState{unit.numLODs, lanes_, unit.tiling, memRes} {
}

PSDComputeState::~PSDComputeState() = default;

bool PSDComputeState::compatible(const ComputeUnit* unit, Lane numLanes) const {
    const auto& psd = *static_cast<const PSDComputeUnit*>(unit);
    return (numLanes == lanes) && (psd.tiling == tiling) && (psd.numLODs == laneLists.size());
}

}  // namespace rl5
