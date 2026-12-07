// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic5/modules/constraints/ConstraintsKernels.h"

#include "riglogic5/riglogic/Configuration.h"
#include "riglogic5/system/simd/InstructionSets.h"
#include "riglogic5/system/simd/Utils.h"

namespace rl5 {

namespace {

using Entry = const ConstraintsKernels& (*)();

constexpr InstructionSets<Entry> kPreciseKernels{&constraints::kernelsScalarPrecise,
                                                 &constraints::kernelsSSEPrecise,
                                                 &constraints::kernelsAVXPrecise,
                                                 &constraints::kernelsAVX512Precise,
                                                 &constraints::kernelsNEONPrecise};
constexpr InstructionSets<Entry> kFastKernels{&constraints::kernelsScalarFast,
                                              &constraints::kernelsSSEFast,
                                              &constraints::kernelsAVXFast,
                                              &constraints::kernelsAVX512Fast,
                                              &constraints::kernelsNEONFast};

}  // namespace

const ConstraintsKernels& constraintsKernels(const ActiveFeatures& features) {
    return armOf(features, kPreciseKernels, kFastKernels)[features.instructionSet]();
}

}  // namespace rl5
