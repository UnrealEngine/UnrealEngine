// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic5/modules/Skinning.h"

namespace rl5 {

namespace modules {

ComputeModule* Skinning::create(const Configuration& /*unused*/, const void* /*unused*/, MemoryResource* /*unused*/) {
    return nullptr;
}

void Skinning::destroy(ComputeModule* /*unused*/, MemoryResource* /*unused*/) {
}

}  // namespace modules

}  // namespace rl5
