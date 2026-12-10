// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "riglogic5/modules/rbf/RBFKernels.h"

#include "riglogic5/riglogic/Configuration.h"
#include "riglogic5/system/simd/InstructionSets.h"
#include "riglogic5/system/simd/Utils.h"

namespace rl5 {

namespace {

using Entry = RBFKernels (*)(tdm::rot_seq);

constexpr InstructionSets<Entry> kKernels{&rbf::kernelsScalarPrecise,
                                          &rbf::kernelsSSEPrecise,
                                          &rbf::kernelsAVXPrecise,
                                          &rbf::kernelsAVX512Precise,
                                          &rbf::kernelsNEONPrecise};

}  // namespace

RBFKernels rbfKernels(const ActiveFeatures& features, tdm::rot_seq sequence) {
    return kKernels[features.instructionSet](sequence);
}

}  // namespace rl5
