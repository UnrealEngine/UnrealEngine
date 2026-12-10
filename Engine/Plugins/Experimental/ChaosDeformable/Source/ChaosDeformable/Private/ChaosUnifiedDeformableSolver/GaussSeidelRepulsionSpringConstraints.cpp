// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosUnifiedDeformableSolver/GaussSeidelRepulsionSpringConstraints.h"

#if CHAOS_DEBUG_DRAW
#include "Chaos/ChaosDebugDrawInterface.h"
#endif

namespace Chaos::Softs
{
	using Chaos::TVec3;

	FGaussSeidelRepulsionSpringConstraints::FGaussSeidelRepulsionSpringConstraints(
		const FSolverParticlesRange& SourceParticles,
		const FSolverParticlesRange& TargetParticles,
		const TArray<TArray<int32>>& InIndices,
		const TArray<TArray<FSolverReal>>& InWeights,
		const TArray<FSolverReal>& InStiffness,
		const TArray<TArray<int32>>& InSecondIndices,
		const TArray<TArray<FSolverReal>>& InSecondWeights,
		const TArray<float>& InRepulsionRadius
	) : FGaussSeidelCrossAssetSpringConstraints(
		SourceParticles, TargetParticles, InIndices, InWeights, InStiffness, InSecondIndices, InSecondWeights,
		/*bIsAnisotropic = */false,
		/*bIsZeroRestLength = */false,
		/*bRunComputeInitialWCData = */false)
	{
		Barriers.Reserve(InStiffness.Num());
		for (int32 Idx = 0; Idx < InStiffness.Num(); ++Idx)
		{
			Barriers.Emplace(FTwoStageBarrier(InStiffness[Idx], (FSolverReal)InRepulsionRadius[Idx]));
		}
		ComputeInitialWCData(SourceParticles, TargetParticles);
	}

	void FGaussSeidelRepulsionSpringConstraints::SetConstraintsRestLengthInternal(const FSolverParticlesRange& InParticles, const FSolverParticlesRange& InSecondParticles)
	{
		for (int32 ConstraintIdx = 0; ConstraintIdx < ConstraintsData.Size(); ++ConstraintIdx)
		{
			ConstraintsData.SetRestLength(ConstraintIdx, Barriers[ConstraintIdx].R);
		}
	}

	void FGaussSeidelRepulsionSpringConstraints::AddResidual(const FSolverParticlesRange& SourceParticles, const FSolverParticlesRange& TargetParticles,
		const int32 ConstraintIndex, const FSolverReal Weight, const FSolverReal Dt,
		TVec3<FSolverReal>& ParticleResidual) const
	{
		const FGaussSeidelSpringConstraintSingleDataRef SingleData = ConstraintsData.GetSingleConstraintDataRef(ConstraintIndex);
		const TVec3<FSolverReal> SpringEdge = ComputeSpringEdge(SourceParticles, TargetParticles, SingleData.SingleIndices,
			SingleData.SingleSecondIndices, SingleData.SingleWeights, SingleData.SingleSecondWeights, /*bUseParticleX =*/false);

		const FTwoStageBarrier& Barrier = Barriers[ConstraintIndex];
		const FSolverReal DistanceSq = SpringEdge.SizeSquared();
		if (DistanceSq > Barrier.R * Barrier.R)
		{
			return;
		}

		const FSolverReal Distance = FMath::Sqrt(DistanceSq);

		// 3D gradient = dE/dd * (SpringEdge / d)
		const FSolverReal GradientScalar = Barrier.Gradient(Distance);
		const TVec3<FSolverReal> Projection = GradientScalar * SpringEdge.GetSafeNormal();

		for (int32 Dim = 0; Dim < 3; ++Dim)
		{
			ParticleResidual[Dim] += Dt * Dt * Projection[Dim] * Weight;
		}
	}

	void FGaussSeidelRepulsionSpringConstraints::UpdateNodalWeight(const FSolverParticlesRange& SourceParticles, const FSolverParticlesRange& TargetParticles, bool bUseParticleX)
	{
		// Update ConstraintsData stiffness with distance-dependent barrier hessian
		for (int32 ConstraintIdx = 0; ConstraintIdx < ConstraintsData.Size(); ++ConstraintIdx)
		{
			const FGaussSeidelSpringConstraintSingleDataRef SingleData = ConstraintsData.GetSingleConstraintDataRef(ConstraintIdx);
			const TVec3<FSolverReal> SpringEdge = ComputeSpringEdge(SourceParticles, TargetParticles, SingleData.SingleIndices,
				SingleData.SingleSecondIndices, SingleData.SingleWeights, SingleData.SingleSecondWeights, bUseParticleX);
			const FSolverReal Distance = SpringEdge.Size();
			ConstraintsData.SetStiffness(ConstraintIdx, Barriers[ConstraintIdx].Hessian(Distance));
		}

		FGaussSeidelCrossAssetSpringConstraints::UpdateNodalWeight(SourceParticles, TargetParticles, bUseParticleX);
	}

#if CHAOS_DEBUG_DRAW
	void FGaussSeidelRepulsionSpringConstraints::DebugDrawCollision(
		const FSolverParticlesRange& SourceParticles, const FSolverParticlesRange& TargetParticles,
		const Chaos::FDebugDrawHandle& Handle, const FDeformableDebugDrawParams& Params, const FDeformableDebugDrawFilter& TargetFilter) const
	{
		DebugDrawRange(SourceParticles, TargetParticles, 0, ConstraintsData.Size(),
			FLinearColor(FColor::Orange), FLinearColor(FColor::Yellow), FLinearColor(FColor::Yellow),
			Handle, Params, TargetFilter);
	}
#endif

}  // End namespace Chaos::Softs
