// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "HAL/Platform.h"
#include "UObject/NameTypes.h"

namespace UE::Chaos::Deformable::SolverLODProperties
{
	//~ Solver property keys that can vary per LOD; resolved as one block per LOD at asset build
	static const FName NumIterationsName("NumIterations");
	static const FName MaxNumIterationsName("MaxNumIterations");
	static const FName NumSubstepsName("NumSubsteps");
	static const FName DynamicSubstepDeltaTimeName("DynamicSubstepDeltaTime");
	static const FName EnableNumSelfCollisionSubstepsName("EnableNumSelfCollisionSubsteps");
	static const FName NumSelfCollisionSubstepsName("NumSelfCollisionSubsteps");

	/** Return all per-LOD-capable solver property keys. */
	CHAOSDEFORMABLEENGINE_API TConstArrayView<FName> GetPerLODPropertyNames();
}
