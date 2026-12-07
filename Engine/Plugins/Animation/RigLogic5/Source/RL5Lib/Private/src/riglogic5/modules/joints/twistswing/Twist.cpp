// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic5/modules/Twist.h"

#include "riglogic5/TypeDefs.h"
#include "riglogic5/modules/joints/twistswing/TwistSwingComputeModule.h"

namespace rl5 {

namespace modules {

ComputeModule* Twist::create(const Configuration& config, const void* /*unused*/, MemoryResource* memRes) {
    return PolyAllocator<TwistComputeModule>{memRes}.newObject(config);
}

void Twist::destroy(ComputeModule* computeModule, MemoryResource* memRes) {
    if (computeModule != nullptr) {
        PolyAllocator<TwistComputeModule>{memRes}.deleteObject(static_cast<TwistComputeModule*>(computeModule));
    }
}

}  // namespace modules

}  // namespace rl5
