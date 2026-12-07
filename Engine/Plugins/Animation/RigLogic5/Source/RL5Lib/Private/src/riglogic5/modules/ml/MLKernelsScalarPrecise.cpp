// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic5/system/simd/Macros.h"

TRIMD_PRECISE_FP_BEGIN

#include "riglogic5/modules/ml/MLKernelTable.h"
#include "riglogic5/system/simd/InstructionSets.h"

namespace rl5 {

namespace ml {

MLKernels kernelsScalarPrecise(FloatingPointType type, bool prefetch, tdm::rot_seq sequence) {
    using ISA = ISAVectors<InstructionSet::Scalar, trimd::FPModel::Precise>;
    return ISAKernels<ISA>::of(type, prefetch, sequence);
}

}  // namespace ml

}  // namespace rl5

TRIMD_PRECISE_FP_END
