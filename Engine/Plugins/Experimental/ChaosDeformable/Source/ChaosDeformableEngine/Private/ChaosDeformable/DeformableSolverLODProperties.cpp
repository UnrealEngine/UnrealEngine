// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformable/DeformableSolverLODProperties.h"

#include "Containers/Array.h"

namespace UE::Chaos::Deformable::SolverLODProperties
{
	TConstArrayView<FName> GetPerLODPropertyNames()
	{
		static const TArray<FName> Names =
		{
			NumIterationsName,
			MaxNumIterationsName,
			NumSubstepsName,
			DynamicSubstepDeltaTimeName,
			EnableNumSelfCollisionSubstepsName,
			NumSelfCollisionSubstepsName,
		};
		return Names;
	}
}
