// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Chaos/PBDUnilateralTetConstraints.h"
#include "Chaos/Deformable/DeformableDebugDraw.h"

#if CHAOS_DEBUG_DRAW
#include "Chaos/ChaosDebugDrawInterface.h"
#endif

#include "Chaos/GraphColoring.h"
#include "Chaos/Triangle.h"
#include "ChaosStats.h"
#include "ChaosLog.h"
#include "HAL/IConsoleManager.h"
#if 0 && INTEL_ISPC
#include "PBDUnilateralTetConstraints.ispc.generated.h"
#endif

#if 0 && INTEL_ISPC

#if !defined(CHAOS_UNILATERAL_TET_ISPC_ENABLED_DEFAULT)
#define CHAOS_UNILATERAL_TET_ISPC_ENABLED_DEFAULT 1
#endif

#if !defined(USE_ISPC_KERNEL_CONSOLE_VARIABLES_IN_SHIPPING)
#define USE_ISPC_KERNEL_CONSOLE_VARIABLES_IN_SHIPPING 0
#endif

// Support run-time toggling on supported platforms in non-shipping configurations
#if (UE_BUILD_SHIPPING && !USE_ISPC_KERNEL_CONSOLE_VARIABLES_IN_SHIPPING)
static constexpr bool bChaos_UnilateralTet_ISPC_Enabled = INTEL_ISPC && CHAOS_UNILATERAL_TET_ISPC_ENABLED_DEFAULT;
#else

static bool bChaos_UnilateralTet_ISPC_Enabled;

#endif

static_assert(sizeof(ispc::FVector4f) == sizeof(Chaos::Softs::FPAndInvM), "sizeof(ispc::FVector4f) != sizeof(Chaos::Softs::FPAndInvM)");
static_assert(sizeof(ispc::FIntVector4) == sizeof(Chaos::TVec4<int32>), "sizeof(ispc::FIntVector4) != sizeof(Chaos::TVec4<int32>");

#endif
namespace Chaos::Softs
{
	namespace Private
	{
		/** Rest volume of a vertex-face tet, from the face rest positions and the rest distance of the vertex to the face. */
		static FSolverReal CalculateRestVolume(const FSolverVec3& X1, const FSolverVec3& X2, const FSolverVec3& X3, const FSolverReal RestLength)
		{
			// Volume = area of the triangle * rest length
			return FSolverVec3::CrossProduct(X2 - X1, X3 - X1).Length() * RestLength / (FSolverReal)6.;
		}

		/** Push the tet made of the P1 P2 P3 face and the P4 vertex back to its rest volume when squashed, the points can come from any particle ranges. Return whether it was active. */
		static bool ApplyTetVolumeConstraint(
			FSolverVec3& P1, FSolverVec3& P2, FSolverVec3& P3, FSolverVec3& P4,
			const FSolverReal InvM1, const FSolverReal InvM2, const FSolverReal InvM3, const FSolverReal InvM4,
			const FSolverReal RestVolume, const FSolverReal Stiffness)
		{
			TVec4<FSolverVec3> Grads;
			const FSolverVec3 P2P1 = P2 - P1;
			const FSolverVec3 P4P1 = P4 - P1;
			const FSolverVec3 P3P1 = P3 - P1;
			Grads[1] = FSolverVec3::CrossProduct(P3P1, P4P1) / (FSolverReal)6.;
			Grads[2] = FSolverVec3::CrossProduct(P4P1, P2P1) / (FSolverReal)6.;
			Grads[3] = FSolverVec3::CrossProduct(P2P1, P3P1) / (FSolverReal)6.;
			Grads[0] = -(Grads[1] + Grads[2] + Grads[3]);

			const FSolverReal Volume = FSolverVec3::DotProduct(FSolverVec3::CrossProduct(P2P1, P3P1), P4P1) / (FSolverReal)6.;
			if ((Volume - RestVolume) >= 0)
			{
				return false;
			}

			const FSolverReal S = Stiffness * (Volume - RestVolume) / (
				InvM1 * Grads[0].SizeSquared() +
				InvM2 * Grads[1].SizeSquared() +
				InvM3 * Grads[2].SizeSquared() +
				InvM4 * Grads[3].SizeSquared());

			P1 -= S * InvM1 * Grads[0];
			P2 -= S * InvM2 * Grads[1];
			P3 -= S * InvM3 * Grads[2];
			P4 -= S * InvM4 * Grads[3];
			return true;
		}
	}

	FPBDUnilateralTetConstraints::FPBDUnilateralTetConstraints(
		const FSolverParticlesRange& Particles,
		TArray<TVector<int32, 4>>&& InConstraints,
		TArray<FSolverReal>&& InVolumes,
		FSolverReal InStiffness,
		int32 InMaxNumIters)
		: Constraints(MoveTemp(InConstraints))
		, Volumes(MoveTemp(InVolumes))
		, Stiffness(InStiffness)
		, MaxNumIters(InMaxNumIters)
	{
		TrimKinematicConstraints(Particles, Particles);
		InitColor(Particles);

#if CHAOS_DEBUG_DRAW
		ConstraintIsActive.SetNum(Constraints.Num());
#endif
	}

	FPBDUnilateralTetConstraints::FPBDUnilateralTetConstraints(
		const FSolverParticlesRange& SourceParticles,
		const FSolverParticlesRange& TargetParticles,
		TArray<TVector<int32, 4>>&& InConstraints,
		TArray<FSolverReal>&& InVolumes,
		FSolverReal InStiffness,
		int32 InMaxNumIters)
		: Constraints(MoveTemp(InConstraints))
		, Volumes(MoveTemp(InVolumes))
		, Stiffness(InStiffness)
		, MaxNumIters(InMaxNumIters)
	{
		// No coloring, the two range Apply is serial
		TrimKinematicConstraints(SourceParticles, TargetParticles);

#if CHAOS_DEBUG_DRAW
		ConstraintIsActive.SetNum(Constraints.Num());
#endif
	}

	void FPBDUnilateralTetConstraints::TrimKinematicConstraints(const FSolverParticlesRange& SourceParticles, const FSolverParticlesRange& TargetParticles)
	{
		TArray<TVector<int32, 4>> TrimmedConstraints;
		TArray<FSolverReal> TrimmedVolumes;
		TrimmedConstraints.Reserve(Constraints.Num());
		TrimmedVolumes.Reserve(Constraints.Num());

		for (int32 ConstraintIndex = 0; ConstraintIndex < Constraints.Num(); ++ConstraintIndex)
		{
			if (SourceParticles.InvM(Constraints[ConstraintIndex][0]) != (FSolverReal)0.f ||
				TargetParticles.InvM(Constraints[ConstraintIndex][1]) != (FSolverReal)0.f ||
				TargetParticles.InvM(Constraints[ConstraintIndex][2]) != (FSolverReal)0.f ||
				TargetParticles.InvM(Constraints[ConstraintIndex][3]) != (FSolverReal)0.f)
			{
				TrimmedConstraints.Add(Constraints[ConstraintIndex]);
				TrimmedVolumes.Add(Volumes[ConstraintIndex]);
			}
		}

		TrimmedConstraints.Shrink();
		TrimmedVolumes.Shrink();

		Constraints = MoveTemp(TrimmedConstraints);
		Volumes = MoveTemp(TrimmedVolumes);
	}

	void FPBDUnilateralTetConstraints::InitColor(const FSolverParticlesRange& Particles)
	{
		const int32 NumConstraints = Constraints.Num();
		const TArray<TArray<int32>> ConstraintsPerColor = FGraphColoring::ComputeGraphColoringParticlesOrRange(Constraints, Particles, 0, Particles.Size());
		// Reorder constraints based on color so each array in ConstraintsPerColor contains contiguous elements.
		TArray<TVector<int32, 4>> ReorderedConstraints;
		TArray<FSolverReal> ReorderedRestLengths;
		TArray<FSolverReal> ReorderedVolumes;
		ReorderedConstraints.SetNumUninitialized(NumConstraints);
		ReorderedRestLengths.SetNumUninitialized(NumConstraints);
		ReorderedVolumes.SetNumUninitialized(NumConstraints);

		ConstraintsPerColorStartIndex.Reset(ConstraintsPerColor.Num() + 1);
		int32 ReorderedIndex = 0;
		for (const TArray<int32>& ConstraintsBatch : ConstraintsPerColor)
		{
			ConstraintsPerColorStartIndex.Add(ReorderedIndex);
			for (const int32 OrigIndex : ConstraintsBatch)
			{
				ReorderedConstraints[ReorderedIndex] = Constraints[OrigIndex];
				ReorderedVolumes[ReorderedIndex] = Volumes[OrigIndex];

				++ReorderedIndex;
			}
		}
		ConstraintsPerColorStartIndex.Add(ReorderedIndex);

		Constraints = MoveTemp(ReorderedConstraints);
		Volumes = MoveTemp(ReorderedVolumes);
	}
	
	void FPBDUnilateralTetConstraints::Apply(FSolverParticlesRange& Particles, const FSolverReal Dt) const
	{
		ApplyVolumeConstraint(Particles, Particles);
	}

	void FPBDUnilateralTetConstraints::Apply(FSolverParticlesRange& SourceParticles, FSolverParticlesRange& TargetParticles, const FSolverReal Dt) const
	{
		ApplyVolumeConstraint(SourceParticles, TargetParticles);
	}

	void FPBDUnilateralTetConstraints::ApplyVolumeConstraint(FSolverParticlesRange& SourceParticles, FSolverParticlesRange& TargetParticles) const
	{
		// TODO ISPC
		const TVec4<int32>* const ConstraintsData = Constraints.GetData();

		// The vertex (index 0) lives in the source range and the face (indices 1 to 3) in the target range, the same range for tets within one body
		FPAndInvM* const SourcePAndInvM = SourceParticles.GetPAndInvM().GetData();
		FPAndInvM* const TargetPAndInvM = TargetParticles.GetPAndInvM().GetData();

		for (int32 Iter = 0; Iter < MaxNumIters; ++Iter)
		{
			bool bAnyActive = false;
			for (int32 ConstraintIndex = 0; ConstraintIndex < Constraints.Num(); ++ConstraintIndex)
			{
				const TVec4<int32>& Constraint = ConstraintsData[ConstraintIndex];
				const int32 Index1 = Constraint[1];
				const int32 Index2 = Constraint[2];
				const int32 Index3 = Constraint[3];
				const int32 Index4 = Constraint[0];

				const bool bIsActive = Private::ApplyTetVolumeConstraint(
					TargetPAndInvM[Index1].P, TargetPAndInvM[Index2].P, TargetPAndInvM[Index3].P, SourcePAndInvM[Index4].P,
					TargetPAndInvM[Index1].InvM, TargetPAndInvM[Index2].InvM, TargetPAndInvM[Index3].InvM, SourcePAndInvM[Index4].InvM,
					Volumes[ConstraintIndex], Stiffness);
				bAnyActive |= bIsActive;
#if CHAOS_DEBUG_DRAW
				ConstraintIsActive[ConstraintIndex] = bIsActive;
#endif
			}
			if (!bAnyActive)
			{
				break;
			}
		}
	}


	const FString FPBDVertexFaceRepulsionConstraints::ConstraintNameBase = TEXT("VertexFaceRepulsionConstraint");

	FName FPBDVertexFaceRepulsionConstraints::GetStiffnessPropertyKey(const FString& ConstraintName)
	{
		return FName(TEXT("VertexFaceRepulsionStiffness") + FEmbeddedSpringBaseFacade::GetConstraintSetNameSuffix(ConstraintName, ConstraintNameBase));
	}

	FName FPBDVertexFaceRepulsionConstraints::GetMaxRepulsionItersPropertyKey(const FString& ConstraintName)
	{
		return FName(TEXT("VertexFaceMaxRepulsionIters") + FEmbeddedSpringBaseFacade::GetConstraintSetNameSuffix(ConstraintName, ConstraintNameBase));
	}

	bool FPBDVertexFaceRepulsionConstraints::IsEnabled(const FCollectionPropertyConstFacade& PropertyCollection, const FString& ConstraintName)
	{
		return PropertyCollection.IsEnabled(GetStiffnessPropertyKey(ConstraintName), false);
	}

	FPBDVertexFaceRepulsionConstraints::FPBDVertexFaceRepulsionConstraints(
		const FSolverParticlesRange& Particles,
		const FCollectionPropertyConstFacade& PropertyCollection,
		const FEmbeddedSpringConstraintFacade& SpringConstraintFacade)
		: FPBDUnilateralTetConstraints(
			Particles
			, ExtractConstraintIndices(SpringConstraintFacade)
			, ExtractVolumes(Particles, SpringConstraintFacade)
			, FMath::Clamp(PropertyCollection.GetValue<float>(GetStiffnessPropertyKey(SpringConstraintFacade.GetConstraintName()), (float)DefaultStiffness), MinStiffness, MaxStiffness)
			, FMath::Max(PropertyCollection.GetValue<int32>(GetMaxRepulsionItersPropertyKey(SpringConstraintFacade.GetConstraintName()), 1), 1)
		)
		, StiffnessIndex(PropertyCollection.GetKeyNameIndex(GetStiffnessPropertyKey(SpringConstraintFacade.GetConstraintName())))
		, MaxRepulsionItersIndex(PropertyCollection.GetKeyNameIndex(GetMaxRepulsionItersPropertyKey(SpringConstraintFacade.GetConstraintName())))
	{
	}

	FPBDVertexFaceRepulsionConstraints::FPBDVertexFaceRepulsionConstraints(
		const FSolverParticlesRange& SourceParticles,
		const FSolverParticlesRange& TargetParticles,
		const FCollectionPropertyConstFacade& PropertyCollection,
		const FEmbeddedSpringConstraintFacade& SpringConstraintFacade)
		: FPBDUnilateralTetConstraints(
			SourceParticles
			, TargetParticles
			, ExtractConstraintIndices(SpringConstraintFacade)
			, ExtractVolumes(TargetParticles, SpringConstraintFacade)
			, FMath::Clamp(PropertyCollection.GetValue<float>(GetStiffnessPropertyKey(SpringConstraintFacade.GetConstraintName()), (float)DefaultStiffness), MinStiffness, MaxStiffness)
			, FMath::Max(PropertyCollection.GetValue<int32>(GetMaxRepulsionItersPropertyKey(SpringConstraintFacade.GetConstraintName()), 1), 1)
		)
		, StiffnessIndex(PropertyCollection.GetKeyNameIndex(GetStiffnessPropertyKey(SpringConstraintFacade.GetConstraintName())))
		, MaxRepulsionItersIndex(PropertyCollection.GetKeyNameIndex(GetMaxRepulsionItersPropertyKey(SpringConstraintFacade.GetConstraintName())))
	{
	}

	void FPBDVertexFaceRepulsionConstraints::SetProperties(const FCollectionPropertyConstFacade& PropertyCollection)
	{
		auto IsPropertyMutable = [&PropertyCollection](const int32 KeyIndex)
			{
				return KeyIndex != INDEX_NONE && PropertyCollection.IsAnimatable(KeyIndex) && PropertyCollection.IsDirty(KeyIndex);
			};
		if (IsPropertyMutable(StiffnessIndex))
		{
			Stiffness = FMath::Clamp(PropertyCollection.GetValue<float>(StiffnessIndex), MinStiffness, MaxStiffness);
		}
		if (IsPropertyMutable(MaxRepulsionItersIndex))
		{
			MaxNumIters = FMath::Max(PropertyCollection.GetValue<int32>(MaxRepulsionItersIndex), 1);
		}
	}

	TArray<TVector<int32, 4>> FPBDVertexFaceRepulsionConstraints::ExtractConstraintIndices(const FEmbeddedSpringConstraintFacade& SpringConstraintFacade)
	{
		const TConstArrayView<TArray<int32>>& InSourceIndices = SpringConstraintFacade.GetSourceIndexConst();
		const TConstArrayView<TArray<int32>>& InTargetIndices = SpringConstraintFacade.GetTargetIndexConst();

		const int32 NumConstraints = InSourceIndices.Num();
		check(InTargetIndices.Num() == NumConstraints);

		TArray<TVector<int32,4>> ResultConstraints;
		ResultConstraints.Reserve(NumConstraints);

		for (int32 ConstraintIdx = 0; ConstraintIdx < NumConstraints; ++ConstraintIdx)
		{
			ResultConstraints.Emplace(InSourceIndices[ConstraintIdx][0], InTargetIndices[ConstraintIdx][0], InTargetIndices[ConstraintIdx][1], InTargetIndices[ConstraintIdx][2]);
		}
		return ResultConstraints;
	}

	TArray<FSolverReal> FPBDVertexFaceRepulsionConstraints::ExtractVolumes(const FSolverParticlesRange& Particles, const FEmbeddedSpringConstraintFacade& SpringConstraintFacade)
	{
		const TConstArrayView<TArray<int32>>& InTargetIndices = SpringConstraintFacade.GetTargetIndexConst();
		const TConstArrayView<float>& InSpringLengths = SpringConstraintFacade.GetSpringLengthConst();

		const int32 NumConstraints = InTargetIndices.Num();
		check(InSpringLengths.Num() == NumConstraints);

		TArray<FSolverReal> ResultVolumes;
		ResultVolumes.Reserve(NumConstraints);

		for (int32 ConstraintIdx = 0; ConstraintIdx < NumConstraints; ++ConstraintIdx)
		{
			const TArray<int32>& Constraint = InTargetIndices[ConstraintIdx];
			ResultVolumes.Emplace(Private::CalculateRestVolume(Particles.X(Constraint[0]), Particles.X(Constraint[1]), Particles.X(Constraint[2]), InSpringLengths[ConstraintIdx]));
		}
		return ResultVolumes;
	}
#if CHAOS_DEBUG_DRAW
void FPBDUnilateralTetConstraints::DebugDraw(const FSolverParticlesRange& Particles, const Chaos::FDebugDrawHandle& Handle, const FDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	static const FLinearColor ActiveColor = FLinearColor(FColor::Turquoise);
	static const FLinearColor InactiveColor = FLinearColor(FColor::Silver);

	for (int32 ConstraintIndex = 0; ConstraintIndex < Constraints.Num(); ++ConstraintIndex)
	{
		const TVec4<int32>& Constraint = Constraints[ConstraintIndex];
		if (!DeformableDebugDrawFilter::ShouldDrawElement(Params.Filter, Constraint[0], Constraint[1], Constraint[2], Constraint[3]))
		{
			continue;
		}
		const FVector P1 = DeformableDebugDraw::GetWorldPosition(Params, FVector(Particles.X(Constraint[0])));
		const FVector P2 = DeformableDebugDraw::GetWorldPosition(Params, FVector(Particles.X(Constraint[1])));
		const FVector P3 = DeformableDebugDraw::GetWorldPosition(Params, FVector(Particles.X(Constraint[2])));
		const FVector P4 = DeformableDebugDraw::GetWorldPosition(Params, FVector(Particles.X(Constraint[3])));

		// Closest point on triangle P2P3P4 to P1
		const FVector ClosestPoint = FMath::ClosestPointOnTriangleToPoint(P1, P2, P3, P4);

		const bool bIsActive = ConstraintIsActive.IsValidIndex(ConstraintIndex) && ConstraintIsActive[ConstraintIndex];
		Draw.SetColor(bIsActive ? ActiveColor : InactiveColor);
		Draw.DrawLine(P1, ClosestPoint);
		Draw.DrawPoint(P1);
		Draw.DrawPoint(ClosestPoint);
	}
}
#endif // CHAOS_DEBUG_DRAW

} // End namespace Chaos::Softs
