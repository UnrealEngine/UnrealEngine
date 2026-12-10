// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

// Umbrella header. DNA3Algo is the shared operations library over DNA3:
// coordinate/unit conversion, whole-rig transforms, object removal, delta pruning, joint
// transforms, the object walks, names and semantic validation.

#include <dna3algo/Characterization.h>
#include <dna3algo/CoordinateSystem.h>
#include <dna3algo/Defs.h>
#include <dna3algo/JointTransforms.h>
#include <dna3algo/LODs.h>
#include <dna3algo/Measures.h>
#include <dna3algo/Names.h>
#include <dna3algo/Objects.h>
#include <dna3algo/Pipeline.h>
#include <dna3algo/Selection.h>
#include <dna3algo/TransformRig.h>
#include <dna3algo/Types.h>
#include <dna3algo/Validation.h>

namespace dna3algo {

// Library version string, "major.minor.patch".
DNA3ALGO_API const char* versionString();

}  // namespace dna3algo
