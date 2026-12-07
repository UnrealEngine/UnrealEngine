// Copyright Epic Games, Inc. All Rights Reserved.

// The FPModel::Precise instantiation of the ML local Jacobian over the scalar set's one-lane form.
#include "riglogic5/system/simd/Macros.h"

TRIMD_PRECISE_FP_BEGIN

#include "riglogic5/modules/ml/MLLocalJacobianKernel.h"
#include "riglogic5/system/simd/InstructionSets.h"

namespace rl5 {

namespace ml {

JacobianKernel jacobianKernelPrecise() {
    using ISA = ISAVectors<InstructionSet::Scalar, trimd::FPModel::Precise>;
    return jacobianKernelOf<ISA>();
}

}  // namespace ml

}  // namespace rl5

TRIMD_PRECISE_FP_END
