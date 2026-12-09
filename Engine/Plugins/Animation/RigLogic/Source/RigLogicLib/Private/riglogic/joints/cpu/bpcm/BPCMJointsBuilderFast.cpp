// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// FPModel::Fast instantiations of the BPCM strategies; the FPModel tags keep these symbols distinct from the
// Precise arm's.

#ifdef RL_BUILD_WITH_FAST

    #ifndef TRIMD_ENABLE_FP_REGIONS
        #define TRIMD_ENABLE_FP_REGIONS
    #endif

    #include "riglogic/system/simd/Utils.h"

    #if !defined(TRIMD_FP_REGIONS_AVAILABLE)

        #pragma message(                                                                                                         \
            "BPCMJointsBuilderFast.cpp has no TRIMD_FP_REGIONS_AVAILABLE - the Fast floating point model will fall back to Precise")

        #include "riglogic/joints/cpu/bpcm/BPCMCalculationStrategy.h"

namespace rl4 {

namespace bpcm {

UniqueInstance<JointGroupLinearCalculationStrategy>::PointerType createFastLinearStrategy(const Configuration& /*unused*/,
                                                                                          tdm::rot_seq /*unused*/,
                                                                                          const tdm::rot_sign& /*unused*/,
                                                                                          dna::RotationUnit /*unused*/,
                                                                                          MemoryResource* /*unused*/) {
    return {};
}

}  // namespace bpcm

}  // namespace rl4

    #else

TRIMD_FAST_FP_BEGIN

        #include "riglogic/joints/cpu/bpcm/BPCMJointsStrategyFactory.h"

namespace rl4 {

namespace bpcm {

UniqueInstance<JointGroupLinearCalculationStrategy>::PointerType createFastLinearStrategy(const Configuration& config,
                                                                                          tdm::rot_seq rotationSequence,
                                                                                          const tdm::rot_sign& rotationSigns,
                                                                                          dna::RotationUnit rotationUnit,
                                                                                          MemoryResource* memRes) {

    using StrategyPointer = UniqueInstance<JointGroupLinearCalculationStrategy>::PointerType;
    return RuntimeTemplateInstantiator::invoke<FloatingPointModel::Fast, JointGroupLinearStrategyFactory, StrategyPointer>(
        config,
        config.rotationType,
        rotationSequence,
        rotationSigns,
        rotationUnit,
        memRes);
}

}  // namespace bpcm

}  // namespace rl4

TRIMD_FAST_FP_END

    #endif  // !defined(TRIMD_FP_REGIONS_AVAILABLE)

#endif  // RL_BUILD_WITH_FAST
