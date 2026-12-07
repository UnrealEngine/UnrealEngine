// Copyright Epic Games, Inc. All Rights Reserved.

#include "riglogic5/utils/conditionaltable/ConditionalTableKernels.h"

#include "riglogic5/system/simd/InstructionSets.h"
#include "riglogic5/system/simd/Utils.h"

namespace rl5 {

namespace conditionaltable {

ConditionalTableKernels kernelsScalarPrecise() {
    return ConditionalTableKernels{nullptr, LaneTiling{}};
}

ConditionalTableKernels kernelsSSEPrecise() {
    return ConditionalTableKernels{nullptr, LaneTiling{}};
}

}  // namespace conditionaltable

namespace {

using Entry = ConditionalTableKernels (*)();

constexpr InstructionSets<Entry> kPreciseKernels{&conditionaltable::kernelsScalarPrecise,
                                                 &conditionaltable::kernelsSSEPrecise,
                                                 &conditionaltable::kernelsAVXPrecise,
                                                 &conditionaltable::kernelsAVX512Precise,
                                                 &conditionaltable::kernelsNEONPrecise};

}  // namespace

ConditionalTableKernels conditionalTableKernelsOf(const ActiveFeatures& features) {
    return kPreciseKernels[features.instructionSet]();
}

}  // namespace rl5
