// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic5/modules/BlendShapeChannels.h"

#include "riglogic5/TypeDefs.h"
#include "riglogic5/modules/blendshapes/BlendShapeChannelsComputeModule.h"

namespace rl5 {

namespace modules {

ComputeModule* BlendShapeChannels::create(const Configuration& /*unused*/, const void* /*unused*/, MemoryResource* memRes) {
    return PolyAllocator<BlendShapeChannelsModule>{memRes}.newObject();
}

void BlendShapeChannels::destroy(ComputeModule* computeModule, MemoryResource* memRes) {
    PolyAllocator<BlendShapeChannelsModule>{memRes}.deleteObject(static_cast<BlendShapeChannelsModule*>(computeModule));
}

}  // namespace modules

}  // namespace rl5
