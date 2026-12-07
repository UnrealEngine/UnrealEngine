// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic5/modules/PSD.h"

#include "riglogic5/TypeDefs.h"
#include "riglogic5/modules/psd/PSDComputeModule.h"

namespace rl5 {

namespace modules {

ComputeModule* PSD::create(const Configuration& config, const void* /*unused*/, MemoryResource* memRes) {
    return PolyAllocator<PSDComputeModule>{memRes}.newObject(config);
}

void PSD::destroy(ComputeModule* computeModule, MemoryResource* memRes) {
    PolyAllocator<PSDComputeModule>{memRes}.deleteObject(static_cast<PSDComputeModule*>(computeModule));
}

}  // namespace modules

}  // namespace rl5
