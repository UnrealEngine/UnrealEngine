// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include <tdm/Types.h>

namespace rl5 {

// How an Euler rig's Transform space spells a rotation: the descriptor's sequence, signs and unit.
struct EulerConvention {
    tdm::rot_seq sequence;
    tdm::rot_sign signs;
    bool degrees;
};

}  // namespace rl5
