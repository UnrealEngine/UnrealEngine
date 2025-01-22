// Copyright Epic Games, Inc. All Rights Reserved.
#include "Chaos/PBDRepulsionConstraints.h"
#include "Chaos/Framework/Parallel.h"
#include "Chaos/GraphColoring.h"
#include "Chaos/Triangle.h"
#include "ChaosStats.h"
#include "ChaosLog.h"
#include "HAL/IConsoleManager.h"

#if UE_BUILD_SHIPPING
static constexpr Chaos::Softs::FSolverReal RepulsionConstraintFalloffMultiplier = (Chaos::Softs::FSolverReal)1.f;
static constexpr Chaos::Softs::FSolverReal RepulsionConstraintMaxDepthMultiplier = (Chaos::Softs::FSolverReal)10.f;
#else
Chaos::Softs::FSolverReal RepulsionConstraintFalloffMultiplier = (Chaos::Softs::FSolverReal)1.f;
FAutoConsoleVariableRef CVarChaosRepulsionConstraintFalloffMultiplier(TEXT("p.Chaos.RepulsionConstraint.FalloffMultiplier"), RepulsionConstraintFalloffMultiplier, TEXT("Tangential distance away from a triangle (scaled by thickness) beyond which a point isn't considered to be repelling"));

Chaos::Softs::FSolverReal RepulsionConstraintMaxDepthMultiplier = (Chaos::Softs::FSolverReal)10.f;
FAutoConsoleVariableRef CVarChaosRepulsionConstraintMaxDepthMultiplier(TEXT("p.Chaos.RepulsionConstraint.MaxDepthMultiplier"), RepulsionConstraintMaxDepthMultiplier, TEXT("Penetration depth beyond which we ignore the repulsion (so you don't push through the wrong side)"));
#endif

namespace Chaos::Softs
{
	FPBDRepulsionConstraints::FPBDRepulsionConstraints(
		const FSolverParticlesRange& Particles,
		const FCollectionPropertyConstFacade& PropertyCollection,
		const FEmbeddedSpringConstraintFacade& SpringConstraintFacade
	)
		: Stiffness(FMath::Clamp(GetVertexFaceRepulsionStiffness(PropertyCollection, DefaultStiffness), MinStiffness, MaxStiffness))
		, FrictionCoefficient(FMath::Clamp(GetVertexFaceRepulsionFrictionCoefficient(PropertyCollection, DefaultFriction), MinFriction, MaxFriction))
		, VertexFaceRepulsionStiffnessIndex(PropertyCollection)
		, VertexFaceRepulsionFrictionCoefficientIndex(PropertyCollection)
	{
		const TConstArrayView<TArray<int32>>& InSourceIndices = SpringConstraintFacade.GetSourceIndexConst();
		const TConstArrayView<TArray<int32>>& InTargetIndices = SpringConstraintFacade.GetTargetIndexConst();
		const TConstArrayView<TArray<float>>& InTargetWeights = SpringConstraintFacade.GetTargetWeightsConst();
		const TConstArrayView<float>& InSpringLengths = SpringConstraintFacade.GetSpringLengthConst();

		// Validate data
		const int32 NumConstraints = InSourceIndices.Num();
		check(InTargetIndices.Num() == NumConstraints);
		check(InTargetWeights.Num() == NumConstraints);
		check(InSpringLengths.Num() == NumConstraints);
		Constraints.Reserve(NumConstraints);
		TargetWeights.Reserve(NumConstraints);
		RestLengths.Reserve(NumConstraints);

		auto IsKinematic = [&Particles](const TArray<int32>& Indices, const TArray<FRealSingle>& Weights, int32 ExpectedNum)
			{
				for (int32 Idx = 0; Idx < ExpectedNum; ++Idx)
				{
					if (Weights[Idx] != 0.f && Particles.InvM(Indices[Idx]) != 0.f)
					{
						return false;
					}
				}
				return true;
			};

		TArray<float> InSourceWeight = { 1.f };
		for (int32 ConstraintIdx = 0; ConstraintIdx < NumConstraints; ++ConstraintIdx)
		{
			if (IsKinematic(InSourceIndices[ConstraintIdx], InSourceWeight, 1)
				&& IsKinematic(InTargetIndices[ConstraintIdx], InTargetWeights[ConstraintIdx], 3))
			{
				// Strip this constraint
				continue;
			}

			const TVector<int32, 4> Constraint = { InSourceIndices[ConstraintIdx][0], InTargetIndices[ConstraintIdx][0], InTargetIndices[ConstraintIdx][1], InTargetIndices[ConstraintIdx][2] };
			const TVector<FSolverReal, 3> TargetWeight = { InTargetWeights[ConstraintIdx][0], InTargetWeights[ConstraintIdx][1], InTargetWeights[ConstraintIdx][2] };

			const int32 NewConstraintIndex = Constraints.Emplace(Constraint);
			TargetWeights.Emplace(TargetWeight);
			RestLengths.Emplace(InSpringLengths[ConstraintIdx]);
		}

		InitColor(Particles);

#if CHAOS_DEBUG_DRAW
		ConstraintIsActive.SetNum(Constraints.Num());
#endif
	}

	void FPBDRepulsionConstraints::InitColor(const FSolverParticlesRange& Particles)
	{
		const int32 NumConstraints = Constraints.Num();
		const TArray<TArray<int32>> ConstraintsPerColor = FGraphColoring::ComputeGraphColoringParticlesOrRange(Constraints, Particles, 0, Particles.Size());
		// Reorder constraints based on color so each array in ConstraintsPerColor contains contiguous elements.
		TArray<TVector<int32, 4>> ReorderedConstraints;
		TArray<FSolverVec3> ReorderedTargetWeights;
		TArray<FSolverReal> ReorderedRestLengths;
		ReorderedConstraints.SetNumUninitialized(NumConstraints);
		ReorderedTargetWeights.SetNumUninitialized(NumConstraints);
		ReorderedRestLengths.SetNumUninitialized(NumConstraints);
		ConstraintsPerColorStartIndex.Reset(ConstraintsPerColor.Num() + 1);
		int32 ReorderedIndex = 0;
		for (const TArray<int32>& ConstraintsBatch : ConstraintsPerColor)
		{
			ConstraintsPerColorStartIndex.Add(ReorderedIndex);
			for (const int32 OrigIndex : ConstraintsBatch)
			{
				ReorderedConstraints[ReorderedIndex] = Constraints[OrigIndex];
				ReorderedTargetWeights[ReorderedIndex] = TargetWeights[OrigIndex];
				ReorderedRestLengths[ReorderedIndex] = RestLengths[OrigIndex];

				++ReorderedIndex;
			}
		}
		ConstraintsPerColorStartIndex.Add(ReorderedIndex);

		Constraints = MoveTemp(ReorderedConstraints);
		TargetWeights = MoveTemp(ReorderedTargetWeights);
		RestLengths = MoveTemp(ReorderedRestLengths);
	}

	void FPBDRepulsionConstraints::SetProperties(const FCollectionPropertyConstFacade& PropertyCollection)
	{
		if (IsVertexFaceRepulsionStiffnessMutable(PropertyCollection))
		{
			Stiffness = FMath::Clamp(GetVertexFaceRepulsionStiffness(PropertyCollection), MinStiffness, MaxStiffness);
		}
		if (IsVertexFaceRepulsionFrictionCoefficientMutable(PropertyCollection))
		{
			FrictionCoefficient = FMath::Clamp(GetVertexFaceRepulsionFrictionCoefficient(PropertyCollection), MinFriction, MaxFriction);
		}
	}

	void FPBDRepulsionConstraints::Apply(FSolverParticlesRange& Particles, const FSolverReal Dt) const
	{
		// TODO ISPC
		const TVec4<int32>* const ConstraintsData = Constraints.GetData();
		const FSolverReal* const RestLengthsData = RestLengths.GetData();

		FPAndInvM* const PAndInvM = Particles.GetPAndInvM().GetData();
		const FSolverVec3* const X = Particles.XArray().GetData();

		for (int32 ConstraintIndex = 0; ConstraintIndex < Constraints.Num(); ++ConstraintIndex)
		{
#if CHAOS_DEBUG_DRAW
			ConstraintIsActive[ConstraintIndex] = false;
#endif
			const TVec4<int32>& Constraint = ConstraintsData[ConstraintIndex];
			const int32 Index1 = Constraint[0];
			const int32 Index2 = Constraint[1];
			const int32 Index3 = Constraint[2];
			const int32 Index4 = Constraint[3];
			FSolverVec3& P1 = PAndInvM[Index1].P;
			FSolverVec3& P2 = PAndInvM[Index2].P;
			FSolverVec3& P3 = PAndInvM[Index3].P;
			FSolverVec3& P4 = PAndInvM[Index4].P;

			FSolverVec3 Bary;
			const FSolverVec3 P = FindClosestPointAndBaryOnTriangle(P2, P3, P4, P1, Bary);

			const FSolverReal TrianglePointInvM =
				PAndInvM[Index2].InvM * Bary[0] +
				PAndInvM[Index3].InvM * Bary[1] +
				PAndInvM[Index4].InvM * Bary[2];

			const FSolverReal CombinedMass = PAndInvM[Index1].InvM + TrianglePointInvM;
			if (CombinedMass <= (FSolverReal)1e-7)
			{
				continue;
			}

			const FSolverReal Height = RestLengthsData[ConstraintIndex];
			const FSolverReal MaxDepth = -Height * RepulsionConstraintMaxDepthMultiplier;
			const FSolverReal OneOverTangentialFalloffDist = (FSolverReal)1.f / FMath::Max(RepulsionConstraintFalloffMultiplier * Height, UE_KINDA_SMALL_NUMBER);
			const TTriangle<FSolverReal> Triangle(P2, P3, P4);
			const FSolverVec3 Normal = Triangle.GetNormal();
			const FSolverVec3 Difference = P1 - P;
			const FSolverReal NormalDifference = Difference.Dot(Normal);

			if (NormalDifference >= Height || NormalDifference < MaxDepth)
			{
				continue;
			}

			const FSolverReal TangentialDifference = (Difference - NormalDifference * Normal).Size();
			const FSolverReal TangentialFalloff = (FSolverReal)1.f - TangentialDifference * OneOverTangentialFalloffDist;
			if (TangentialFalloff <= 0.f)
			{
				continue;
			}

			const FSolverReal NormalDelta = Height - NormalDifference;
			const FSolverVec3 RepulsionDelta = Stiffness * TangentialFalloff * NormalDelta * Normal / CombinedMass;

			FSolverVec3 FrictionDelta((FSolverReal)0.);
			if (FrictionCoefficient > 0)
			{
				const FSolverVec3& X1 = X[Index1];
				const FSolverVec3 XP = Bary[0] * X[Index2] + Bary[1] * X[Index3] + Bary[2] * X[Index4];
				const FSolverVec3 RelativeDisplacement = (P1 - X1) - (P - XP) + (PAndInvM[Index1].InvM - TrianglePointInvM) * RepulsionDelta;
				const FSolverVec3 RelativeDisplacementTangent = RelativeDisplacement - RelativeDisplacement.Dot(Normal) * Normal;
				const FSolverReal RelativeDisplacementTangentLength = RelativeDisplacementTangent.Length();
				const FSolverReal PositionCorrection = FMath::Min(NormalDelta * FrictionCoefficient, RelativeDisplacementTangentLength);
				const FSolverReal CorrectionRatio = RelativeDisplacementTangentLength < UE_SMALL_NUMBER ? 0.f : PositionCorrection / RelativeDisplacementTangentLength;
				FrictionDelta = -CorrectionRatio * RelativeDisplacementTangent / CombinedMass;
			}
			const FSolverVec3 Delta = RepulsionDelta + FrictionDelta;

			P1 += PAndInvM[Index1].InvM * Delta;
			P2 -= PAndInvM[Index2].InvM * Bary[0] * Delta;
			P3 -= PAndInvM[Index3].InvM * Bary[1] * Delta;
			P4 -= PAndInvM[Index4].InvM * Bary[2] * Delta;

#if CHAOS_DEBUG_DRAW
			ConstraintIsActive[ConstraintIndex] = true;
#endif
		}
	}
} // End namespace Chaos::Softs
