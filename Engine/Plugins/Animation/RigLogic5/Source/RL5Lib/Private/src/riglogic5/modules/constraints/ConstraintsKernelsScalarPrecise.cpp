// Copyright Epic Games, Inc. All Rights Reserved.

// FPModel::Precise instantiations of the constraints kernels over the scalar set's vectors.
#include "riglogic5/system/simd/Macros.h"

TRIMD_PRECISE_FP_BEGIN

#include "riglogic5/modules/constraints/ConstraintsKernels.h"
#include "riglogic5/modules/constraints/ConstraintsLaneKernel.h"
#include "riglogic5/system/simd/InstructionSets.h"
#include "riglogic5/system/simd/Utils.h"

namespace rl5 {

namespace constraints {

const ConstraintsKernels& kernelsScalarPrecise() {
    using ISA = ISAVectors<InstructionSet::Scalar, trimd::FPModel::Precise>;
    static const ConstraintsKernels table = ISAKernels<ISA>::of();
    return table;
}

void neutral(const ConstraintsComputeUnit& unit,
             std::uint32_t group,
             std::uint32_t entry,
             ConstraintsTransform* targetOffsets,
             ConstraintsTransform* result,
             float* scratch) {
    using ISA = ISAVectors<InstructionSet::Scalar, trimd::FPModel::Precise>;
    neutral<ISA::TF128>(unit, group, entry, targetOffsets, result, scratch);
}

}  // namespace constraints

}  // namespace rl5

TRIMD_PRECISE_FP_END
