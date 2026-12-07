// Copyright Epic Games, Inc. All Rights Reserved.

// FPModel::Precise instantiations of the RBF kernels over the scalar set's vectors.
#include "riglogic5/system/simd/Macros.h"

TRIMD_PRECISE_FP_BEGIN

#include "riglogic5/modules/rbf/RBFKernels.h"
#include "riglogic5/modules/rbf/RBFLaneTileKernel.h"
#include "riglogic5/system/simd/InstructionSets.h"
#include "riglogic5/system/simd/Utils.h"

namespace rl5 {

namespace rbf {

RBFKernels kernelsScalarPrecise(tdm::rot_seq sequence) {
    using ISA = ISAVectors<InstructionSet::Scalar, trimd::FPModel::Precise>;
    return ISAKernels<ISA>::of(sequence);
}

}  // namespace rbf

}  // namespace rl5

TRIMD_PRECISE_FP_END
