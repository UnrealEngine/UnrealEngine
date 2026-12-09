// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// TRIMD_ENABLE_FP_REGIONS only unlocks TRiMD's scoped FP pragma machinery (strict and
// relaxed); it does not itself relax FP semantics
#ifndef TRIMD_ENABLE_FP_REGIONS
    #define TRIMD_ENABLE_FP_REGIONS
#endif

#include "riglogic/system/simd/Macros.h"

TRIMD_PRECISE_FP_BEGIN

#include "riglogic/ml/cpu/Operation.h"
#include "riglogic/system/simd/Utils.h"

namespace rl4 {

namespace ml {

namespace cpu {

UniqueInstance<OperationSet>::PointerType createPreciseOperationSet(const Configuration& config,
                                                                    OperationSetData&& data,
                                                                    MemoryResource* memRes) {
    using BasePointer = UniqueInstance<OperationSet>::PointerType;
    return RuntimeTemplateInstantiator::invoke<FloatingPointModel::Precise, OperationSetFactory, BasePointer>(config,
                                                                                                              std::move(data),
                                                                                                              memRes);
}

}  // namespace cpu

}  // namespace ml

}  // namespace rl4

TRIMD_PRECISE_FP_END
