// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic5/modules/JointHierarchy.h"

namespace rl5 {

namespace modules {

ComputeModule* JointHierarchy::create(const Configuration& /*unused*/, const void* /*unused*/, MemoryResource* /*unused*/) {
    return nullptr;
}

void JointHierarchy::destroy(ComputeModule* /*unused*/, MemoryResource* /*unused*/) {
}

}  // namespace modules

}  // namespace rl5
