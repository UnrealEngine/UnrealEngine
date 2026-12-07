// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic5/modules/ML.h"

#include "riglogic5/TypeDefs.h"
#include "riglogic5/modules/ml/MLComputeModule.h"

namespace rl5 {

namespace modules {

ComputeModule* ML::create(const Configuration& config, const void* /*unused*/, MemoryResource* memRes) {
    return PolyAllocator<MLComputeModule>{memRes}.newObject(config);
}

void ML::destroy(ComputeModule* computeModule, MemoryResource* memRes) {
    if (computeModule != nullptr) {
        PolyAllocator<MLComputeModule>{memRes}.deleteObject(static_cast<MLComputeModule*>(computeModule));
    }
}

}  // namespace modules

}  // namespace rl5
