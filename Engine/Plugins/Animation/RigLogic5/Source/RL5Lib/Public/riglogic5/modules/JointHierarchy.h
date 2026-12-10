// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "riglogic5/Defs.h"
#include "riglogic5/riglogic/Modules.h"
#include "riglogic5/types/Aliases.h"

#include <dna3/DNA.h>

namespace rl5 {

namespace modules {

// Joint attributes to WorldTransform; parents from the joint table.
struct RL5API_TYPE JointHierarchy {
    static constexpr UnitType unitType() {
        return dna3::units::jointIdTable;
    }
    RL5API_MEMBER static ComputeModule* create(const Configuration& config, const void* context, MemoryResource* memRes);
    RL5API_MEMBER static void destroy(ComputeModule* computeModule, MemoryResource* memRes);
};

}  // namespace modules

}  // namespace rl5
