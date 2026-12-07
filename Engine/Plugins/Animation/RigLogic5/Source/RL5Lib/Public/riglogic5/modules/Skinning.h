// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "riglogic5/Defs.h"
#include "riglogic5/riglogic/Modules.h"
#include "riglogic5/types/Aliases.h"

#include <dna3/DNA.h>

namespace rl5 {

namespace modules {

// WorldTransform, RestGeometry and skin weights to SkinnedGeometry (linear blend skinning).
struct RL5API_TYPE Skinning {
    static constexpr UnitType unitType() {
        return dna3::units::meshSkin;
    }
    RL5API_MEMBER static ComputeModule* create(const Configuration& config, const void* context, MemoryResource* memRes);
    RL5API_MEMBER static void destroy(ComputeModule* computeModule, MemoryResource* memRes);
};

}  // namespace modules

}  // namespace rl5
