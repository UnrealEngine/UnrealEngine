// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Chaos/XPBDWeakConstraints.h"

namespace Chaos::Softs
{
	// Builds weighted repulsion constraints between two arbitrary groups of vertices
	class FXPBDWeightedRepulsionSpringConstraints : public FXPBDWeightedSpringConstraints
	{
	public:
		// Used for repulsion constraints without self targets (against a fixed constraint target instead of deformable vertices)
		FXPBDWeightedRepulsionSpringConstraints(
			const FSolverParticlesRange& InParticlesRange,
			const TArray<TArray<int32>>& InIndices,
			const TArray<TArray<FSolverReal>>& InWeights,
			const TArray<FSolverReal>& InStiffness,
			const TArray<FSolverReal>& InRepulsionRadius
		);

		// With self targets
		FXPBDWeightedRepulsionSpringConstraints(
			const FSolverParticlesRange& InParticlesRange,
			const TArray<TArray<int32>>& InIndices,
			const TArray<TArray<FSolverReal>>& InWeights,
			const TArray<FSolverReal>& InStiffness,
			const TArray<TArray<int32>>& InSecondIndices,
			const TArray<TArray<FSolverReal>>& InSecondWeights,
			const TArray<FSolverReal>& InRepulsionRadius
		);

		// Between two sets of particles
		FXPBDWeightedRepulsionSpringConstraints(
			const FSolverParticlesRange& InParticlesRange,
			const FSolverParticlesRange& InSecondParticlesRange,
			const TArray<TArray<int32>>& InIndices,
			const TArray<TArray<FSolverReal>>& InWeights,
			const TArray<FSolverReal>& InStiffness,
			const TArray<TArray<int32>>& InSecondIndices,
			const TArray<TArray<FSolverReal>>& InSecondWeights,
			const TArray<FSolverReal>& InRepulsionRadius
		);

	private:
		virtual bool ComputeSpringEdge(const FSolverParticlesRange& InParticles, const FSolverParticlesRange& InSecondParticles,
			TVec3<FSolverReal>& OutSpringEdge, int32 ConstraintIndex, bool bUseParticleX, bool bUseConstraintTargetPosition) const override;

		TArray<FSolverReal> RepulsionRadius;
	};

}  // End namespace Chaos::Softs

