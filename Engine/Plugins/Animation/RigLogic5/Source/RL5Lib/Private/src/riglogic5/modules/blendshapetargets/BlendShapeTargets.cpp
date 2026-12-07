// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic5/modules/BlendShapeTargets.h"

namespace rl5 {

namespace modules {

ComputeModule* BlendShapeTargets::create(const Configuration& /*unused*/, const void* /*unused*/, MemoryResource* /*unused*/) {
    return nullptr;
}

void BlendShapeTargets::destroy(ComputeModule* /*unused*/, MemoryResource* /*unused*/) {
}

}  // namespace modules

}  // namespace rl5
