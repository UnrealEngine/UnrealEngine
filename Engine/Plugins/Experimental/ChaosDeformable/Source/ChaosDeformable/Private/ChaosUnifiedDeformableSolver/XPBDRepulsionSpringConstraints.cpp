// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosUnifiedDeformableSolver/XPBDRepulsionSpringConstraints.h"
#include "Chaos/GraphColoring.h"
#include "Chaos/Framework/Parallel.h"
#include "HAL/IConsoleManager.h"
#include "Chaos/DebugDrawQueue.h"

namespace Chaos::Softs
{
	FXPBDWeightedRepulsionSpringConstraints::FXPBDWeightedRepulsionSpringConstraints(
		const FSolverParticlesRange& InParticlesRange,
		const TArray<TArray<int32>>& InIndices,
		const TArray<TArray<FSolverReal>>& InWeights,
		const TArray<FSolverReal>& InStiffness,
		const TArray<FSolverReal>& InRepulsionRadius
	)
		: FXPBDWeightedSpringConstraints(InParticlesRange, InIndices, InWeights, InStiffness)
		, RepulsionRadius(InRepulsionRadius)
	{}

	FXPBDWeightedRepulsionSpringConstraints::FXPBDWeightedRepulsionSpringConstraints(
		const FSolverParticlesRange& InParticlesRange,
		const TArray<TArray<int32>>& InIndices,
		const TArray<TArray<FSolverReal>>& InWeights,
		const TArray<FSolverReal>& InStiffness,
		const TArray<TArray<int32>>& InSecondIndices,
		const TArray<TArray<FSolverReal>>& InSecondWeights,
		const TArray<FSolverReal>& InRepulsionRadius
	)
		: FXPBDWeightedSpringConstraints(InParticlesRange, InIndices, InWeights, InStiffness,
			InSecondIndices, InSecondWeights)
		, RepulsionRadius(InRepulsionRadius)
	{}

	FXPBDWeightedRepulsionSpringConstraints::FXPBDWeightedRepulsionSpringConstraints(
		const FSolverParticlesRange& InParticlesRange,
		const FSolverParticlesRange& InSecondParticlesRange,
		const TArray<TArray<int32>>& InIndices,
		const TArray<TArray<FSolverReal>>& InWeights,
		const TArray<FSolverReal>& InStiffness,
		const TArray<TArray<int32>>& InSecondIndices,
		const TArray<TArray<FSolverReal>>& InSecondWeights,
		const TArray<FSolverReal>& InRepulsionRadius
	)
		: FXPBDWeightedSpringConstraints(InParticlesRange, InSecondParticlesRange, InIndices, InWeights, InStiffness,
			InSecondIndices, InSecondWeights)
		, RepulsionRadius(InRepulsionRadius)
	{}


	bool FXPBDWeightedRepulsionSpringConstraints::ComputeSpringEdge(const FSolverParticlesRange& InParticles, const FSolverParticlesRange& InSecondParticles,
		TVec3<FSolverReal>& OutSpringEdge, int32 ConstraintIndex, bool bUseParticleX, bool bUseConstraintTargetPosition) const
	{
		if (!FXPBDWeightedSpringConstraints::ComputeSpringEdge(InParticles, InSecondParticles, OutSpringEdge, ConstraintIndex, bUseParticleX, bUseConstraintTargetPosition))
		{
			return false;
		}
		if (OutSpringEdge.Size() > RepulsionRadius[ConstraintIndex])
		{
			OutSpringEdge = TVec3<FSolverReal>((FSolverReal)0.);
			return false;
		}
		else
		{
			OutSpringEdge -= RepulsionRadius[ConstraintIndex] * OutSpringEdge.GetSafeNormal();
		}
		return true;
	}
}  // End namespace Chaos::Softs

