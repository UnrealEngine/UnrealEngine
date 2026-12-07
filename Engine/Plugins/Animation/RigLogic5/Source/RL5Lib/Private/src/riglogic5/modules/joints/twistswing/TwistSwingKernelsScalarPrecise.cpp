// Copyright Epic Games, Inc. All Rights Reserved.

// FPModel::Precise instantiations of the twist and swing kernels over the scalar set's vectors.
#include "riglogic5/system/simd/Macros.h"

TRIMD_PRECISE_FP_BEGIN

#include "riglogic5/modules/joints/twistswing/TwistSwingKernels.h"
#include "riglogic5/modules/joints/twistswing/TwistSwingLaneKernel.h"
#include "riglogic5/system/simd/InstructionSets.h"
#include "riglogic5/system/simd/Utils.h"

namespace rl5 {

namespace twistswing {

TwistSwingKernels kernelsScalarPrecise(RotationType rotationType, tdm::rot_seq sequence) {
    using ISA = ISAVectors<InstructionSet::Scalar, trimd::FPModel::Precise>;
    return ISAKernels<ISA>::of(rotationType, sequence);
}

}  // namespace twistswing

}  // namespace rl5

TRIMD_PRECISE_FP_END
