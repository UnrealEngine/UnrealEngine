// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic5/modules/constraints/ConstraintsComputeState.h"

namespace rl5 {

ConstraintsComputeState::ConstraintsComputeState(const ConstraintsComputeUnit& unit, Lane lanes_, MemoryResource* memRes) :
    LaneListsState{unit.numLODs, lanes_, kListEveryLane, memRes} {
}

ConstraintsComputeState::~ConstraintsComputeState() = default;

bool ConstraintsComputeState::compatible(const ComputeUnit* unit, Lane numLanes) const {
    const auto& target = *static_cast<const ConstraintsComputeUnit*>(unit);
    return (lanes == numLanes) && (laneLists.size() == target.numLODs);
}

}  // namespace rl5
