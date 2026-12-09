// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifdef RL_BUILD_WITH_FAST

    #ifndef TRIMD_ENABLE_FP_REGIONS
        #define TRIMD_ENABLE_FP_REGIONS
    #endif

    #include "riglogic/system/simd/Utils.h"

    #if !defined(TRIMD_FP_REGIONS_AVAILABLE)

        #pragma message(                                                                                                         \
            "CPUMachineLearnedBehaviorOperationSetFast.cpp has no TRIMD_FP_REGIONS_AVAILABLE - the Fast floating point model will fall back to Precise")

        #include "riglogic/ml/cpu/Operation.h"

namespace rl4 {

namespace ml {

namespace cpu {

UniqueInstance<OperationSet>::PointerType createFastOperationSet(const Configuration& config,
                                                                 OperationSetData&& data,
                                                                 MemoryResource* memRes) {
    return createPreciseOperationSet(config, std::move(data), memRes);
}

}  // namespace cpu

}  // namespace ml

}  // namespace rl4

    #else

TRIMD_FAST_FP_BEGIN

        #include "riglogic/ml/cpu/Operation.h"

namespace rl4 {

namespace ml {

namespace cpu {

UniqueInstance<OperationSet>::PointerType createFastOperationSet(const Configuration& config,
                                                                 OperationSetData&& data,
                                                                 MemoryResource* memRes) {
    using BasePointer = UniqueInstance<OperationSet>::PointerType;
    return RuntimeTemplateInstantiator::invoke<FloatingPointModel::Fast, OperationSetFactory, BasePointer>(config,
                                                                                                           std::move(data),
                                                                                                           memRes);
}

}  // namespace cpu

}  // namespace ml

}  // namespace rl4

TRIMD_FAST_FP_END

    #endif  // !defined(TRIMD_FP_REGIONS_AVAILABLE)

#endif  // RL_BUILD_WITH_FAST
