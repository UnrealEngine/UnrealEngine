// Copyright Epic Games, Inc. All Rights Reserved.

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
