// Copyright Epic Games, Inc. All Rights Reserved.

// FPModel::Precise instantiations of the twist and swing local Jacobian over the scalar set's one-lane form.
#include "riglogic5/system/simd/Macros.h"

TRIMD_PRECISE_FP_BEGIN

#include "riglogic5/modules/joints/twistswing/TwistSwingLocalJacobianKernel.h"
#include "riglogic5/system/simd/InstructionSets.h"

namespace rl5 {

namespace twistswing {

JacobianKernels jacobianKernelsPrecise(RotationType rotationType) {
    using ISA = ISAVectors<InstructionSet::Scalar, trimd::FPModel::Precise>;
    return jacobianKernelsOf<ISA>(rotationType);
}

}  // namespace twistswing

}  // namespace rl5

TRIMD_PRECISE_FP_END
