// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosUnifiedDeformableSolver/ChaosDeformableFleshConstraints.h"

#if CHAOS_DEBUG_DRAW
#include "Chaos/ChaosDebugDrawInterface.h"
#include "Chaos/Deformable/DeformableDebugDraw.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableDebugDraw.h"
#endif
#include "ChaosUnifiedDeformableSolver/ChaosDeformableInverseMuscleActivation.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationConfig.h"
#include "ChaosUnifiedDeformableSolver/DeformableEvolution.h"
#include "ChaosDeformable/ChaosDeformablePrivate.h"
#include "ChaosCloth/ChaosClothComplexColliders.h"
#include "Chaos/PBDSoftBodyCollisionConstraint.h"
#include "Chaos/SoftsExternalForces.h"
#include "Chaos/BlendedXPBDCorotatedConstraints.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/Deformable/GaussSeidelMainConstraint.h"
#include "GeometryCollection/Facades/CollectionMuscleActivationFacade.h"
#include "GeometryCollection/Facades/CollectionPositionTargetFacade.h"
#include "HAL/IConsoleManager.h"

namespace Chaos {

template<bool bInitParticles, typename ConstraintType>
void FDeformableFleshConstraints::AddXPBDParallelInitRule(ConstraintType* const Constraint)
{
	if constexpr (bInitParticles)
	{
		AddPostInitialGuessParallelInitRule(
			[Constraint, Evolution = this->Evolution](const Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt, const Softs::ESolverMode SolverMode)
		{
			//Constraint->ApplyProperties(Dt, Evolution->GetIterations());
			if ((SolverMode & Softs::ESolverMode::PBD) != Softs::ESolverMode::None)
			{
				Constraint->Init(Particles, Dt);
			}
		});
	}
	else
	{
		AddPostInitialGuessParallelInitRule(
			[Constraint, Evolution = this->Evolution](const Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt, const Softs::ESolverMode SolverMode)
		{
			//Constraint->ApplyProperties(Dt, Evolution->GetIterations());
			if ((SolverMode & Softs::ESolverMode::PBD) != Softs::ESolverMode::None)
			{
				Constraint->Init();
			}
		});
	}
}

FDeformableFleshConstraints::FDeformableFleshConstraints()
	: FDeformableSoftBodyConstraints()
{
}

void FDeformableFleshConstraints::Initialize(
	Softs::FDeformableEvolution* InEvolution,
	const TArray<Softs::FSolverVec3>& InNormals,
	const TArray<Softs::FSolverRigidTransform3>& InLastSubframeCollisionTransformsCCD,
	TArray<bool>& InCollisionParticleCollided,
	TArray<Softs::FSolverVec3>& InCollisionContacts,
	TArray<Softs::FSolverVec3>& InCollisionNormals,
	TArray<Softs::FSolverReal>& InCollisionPhis,
	int32 InParticleRangeId)
{
	Evolution = InEvolution;
	Normals = &InNormals;
	LastSubframeCollisionTransformsCCD = &InLastSubframeCollisionTransformsCCD;
	CollisionParticleCollided = &InCollisionParticleCollided;
	CollisionContacts = &InCollisionContacts;
	CollisionNormals = &InCollisionNormals;
	CollisionPhis = &InCollisionPhis;
	ParticleRangeId = InParticleRangeId;
}

void FDeformableFleshConstraints::OnCollisionRangeRemoved(int32 CollisionRangeId)
{
	if (CollisionConstraint)
	{
		CollisionConstraint->OnCollisionRangeRemoved(CollisionRangeId);
	}
}

void FDeformableFleshConstraints::AddRules(
	const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
	Softs::FSolverReal MeshScale,
	const TArray<const FClothComplexColliders*>& ComplexColliders,
	const TSharedPtr<const FManagedArrayCollection>& ManagedArrayCollection)
{
	CreateCorotatedConstraints(ConfigProperties, DeformableCollectionProperties, ManagedArrayCollection);

	bDoLengthBasedMuscleActivation = GetDoLengthBasedMuscleActivation(ConfigProperties);
	bOverrideMuscleActivationWithAnimatedCurves = GetOverrideMuscleActivationWithAnimatedCurves(ConfigProperties);
	bDoInverseMuscleActivation = GetDoInverseMuscleActivation(ConfigProperties);

	// Must follow CreateCorotatedConstraints since ApplyInflationVolumeScale bakes into the corotated/GS DmInverse.
	if (bDoLengthBasedMuscleActivation || bOverrideMuscleActivationWithAnimatedCurves || bDoInverseMuscleActivation)
	{
		CreateMuscleActivationConstraints(ManagedArrayCollection);
	}

	// Inverse activation builds on the muscle constraints created above; needs the rest collection for streamlines/joints.
	if (bDoInverseMuscleActivation)
	{
		CreateInverseMuscleActivationConstraints(ConfigProperties, ManagedArrayCollection);
	}

	CreateVolumeConstraints(DeformableCollectionProperties, ManagedArrayCollection);

	CreateWeakConstraints(ConfigProperties, DeformableCollectionProperties, ManagedArrayCollection);

	// External Forces
	CreateExternalForces(ConfigProperties, WeightMaps);

	CreateCollisionConstraint(ConfigProperties, MeshScale, WeightMaps, ComplexColliders);

	// Commit rules to solver
	if (Evolution)
	{
		if (GetUseGSRules(DeformableCollectionProperties))
		{
			CreateGSRules(DeformableCollectionProperties);
		}
		else
		{
			CreatePBDRules();
		}
	}
}

void FDeformableFleshConstraints::CreateCorotatedConstraints(const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties,
	const TSharedPtr<const FManagedArrayCollection>& ManagedArrayCollection)
{
	const auto ChaosTet = [](FIntVector4 V, int32 dp) { return Chaos::TVec4<int32>(dp + V.X, dp + V.Y, dp + V.Z, dp + V.W); };

	const TManagedArray<FSolverReal>* StiffnessArray = ManagedArrayCollection->FindAttribute<FSolverReal>("Stiffness", FGeometryCollection::VerticesGroup);
	const TManagedArray<FIntVector4>* Tetrahedron = ManagedArrayCollection->FindAttribute<FIntVector4>("Tetrahedron", "Tetrahedral");
	if (Tetrahedron)
	{
		if (const uint32 NumElements = Tetrahedron->Num())
		{
			// Add Tetrahedral Elements Node
			TArray<Chaos::TVec4<int32>> Elements;
			Elements.SetNum(NumElements);
			for (uint32 ElementIdx = 0; ElementIdx < NumElements; ++ElementIdx)
			{
				Elements[ElementIdx] = ChaosTet((*Tetrahedron)[ElementIdx], /*Range.Start*/ 0); //offset is added in FSolverParticlesRange.GetP()
			}
			
			TArray<FSolverReal> TetStiffness;
			TetStiffness.Init(0.f, Elements.Num());
			if (StiffnessArray)
			{
				for (int32 ElementIdx = 0; ElementIdx < Elements.Num(); ElementIdx++)
				{
					TetStiffness[ElementIdx] = ((*StiffnessArray)[(*Tetrahedron)[ElementIdx].X] + (*StiffnessArray)[(*Tetrahedron)[ElementIdx].Y]
						+ (*StiffnessArray)[(*Tetrahedron)[ElementIdx].Z] + (*StiffnessArray)[(*Tetrahedron)[ElementIdx].W]) / 4.f;
				}
			}
			TArray<FSolverReal> TetNu, AlphaJMesh;
			TetNu.Init(.3f, Elements.Num());

			if (const TManagedArray<FSolverReal>* IncompressibilityArray = ManagedArrayCollection->FindAttribute<FSolverReal>("Incompressibility", FGeometryCollection::VerticesGroup))
			{
				for (int32 ElementIdx = 0; ElementIdx < Elements.Num(); ElementIdx++)
				{
					TetNu[ElementIdx] = ((*IncompressibilityArray)[(*Tetrahedron)[ElementIdx].X] + (*IncompressibilityArray)[(*Tetrahedron)[ElementIdx].Y]
						+ (*IncompressibilityArray)[(*Tetrahedron)[ElementIdx].Z] + (*IncompressibilityArray)[(*Tetrahedron)[ElementIdx].W]) / 4.f;
				}
			}

			AlphaJMesh.Init(1.f, Elements.Num());
			if (const TManagedArray<FSolverReal>* InflationArray = ManagedArrayCollection->FindAttribute<FSolverReal>("Inflation", FGeometryCollection::VerticesGroup))
			{
				for (int32 ElementIdx = 0; ElementIdx < Elements.Num(); ElementIdx++)
				{
					AlphaJMesh[ElementIdx] = ((*InflationArray)[(*Tetrahedron)[ElementIdx].X] + (*InflationArray)[(*Tetrahedron)[ElementIdx].Y]
						+ (*InflationArray)[(*Tetrahedron)[ElementIdx].Z] + (*InflationArray)[(*Tetrahedron)[ElementIdx].W]) / 4.f;
				}
			}

			// The tetrahedral model is chosen per piece, the solver mode decides which family can run
			const bool bUseGSRules = GetUseGSRules(DeformableCollectionProperties);
			const bool bDoBlended = GetDoBlended(ConfigProperties);
			if (bUseGSRules && bDoBlended)
			{
				WarnDeformableAuthoringIssue(TEXT("Blended Corotated is only supported by the XPBD solver; Corotated is used instead."));
			}
			else if (!bUseGSRules && GetUseGSNeohookean(ConfigProperties))
			{
				WarnDeformableAuthoringIssue(TEXT("Neohookean is only supported by the Gauss-Seidel solver; Corotated is used instead."));
			}

			if (bUseGSRules)
			{
				const TManagedArray<TArray<int32>>* IncidentElementsPointer = ManagedArrayCollection->FindAttribute<TArray<int32>>("IncidentElements", "Vertices");
				const TManagedArray<TArray<int32>>* IncidentElementsLocalPointer = ManagedArrayCollection->FindAttribute<TArray<int32>>("IncidentElementsLocalIndex", "Vertices");
				if (IncidentElementsPointer && IncidentElementsLocalPointer)
				{
					TArray<TArray<int32>> IncidentElements;
					TArray<TArray<int32>> IncidentElementsLocal;
					for (int32 Vdx = 0; Vdx < IncidentElementsPointer->Num(); Vdx++)
					{
						IncidentElements.Add((*IncidentElementsPointer)[Vdx]);
						IncidentElementsLocal.Add((*IncidentElementsLocalPointer)[Vdx]);
					}
					const Softs::FSolverParticlesRange ParticlesRange = Evolution->GetSoftBodyParticlesRange(ParticleRangeId);
					if (GetUseGSNeohookean(ConfigProperties))
					{
						// FGaussSeidelNeohookeanTetrahedralConstraints derives from FGaussSeidelCorotatedTetrahedralConstraints; upcast into the shared base pointer.
						GSCorotatedConstraints = MakeShared<Softs::FGaussSeidelNeohookeanTetrahedralConstraints>(
							ParticlesRange, Elements, TetStiffness, TetNu, MoveTemp(AlphaJMesh),
							MoveTemp(IncidentElements), MoveTemp(IncidentElementsLocal), 0, ParticlesRange.Size(),
							GetDoQuasistatics(DeformableCollectionProperties),
							GetUseSOR(DeformableCollectionProperties), GetOmegaSOR(DeformableCollectionProperties));
					}
					else
					{
						GSCorotatedConstraints = MakeShared<Softs::FGaussSeidelCorotatedTetrahedralConstraints>(
							ParticlesRange, Elements, TetStiffness, TetNu, MoveTemp(AlphaJMesh),
							MoveTemp(IncidentElements), MoveTemp(IncidentElementsLocal), 0, ParticlesRange.Size(),
							GetDoQuasistatics(DeformableCollectionProperties),
							GetUseSOR(DeformableCollectionProperties), GetOmegaSOR(DeformableCollectionProperties));
					}
				}
			}
			else if (bDoBlended)
			{
				CorotatedConstraints = MakeShared<Softs::FBlendedXPBDCorotatedTetrahedralConstraints>(
					Evolution->GetSoftBodyParticlesRange(ParticleRangeId), Elements, TetStiffness, TetNu, MoveTemp(AlphaJMesh), Softs::FDeformableXPBDCorotatedParams(), GetBlendedZeta(ConfigProperties));
			}
			else
			{
				CorotatedConstraints = MakeShared<Softs::FXPBDCorotatedTetrahedralConstraints>(
					Evolution->GetSoftBodyParticlesRange(ParticleRangeId), Elements, TetStiffness, TetNu, MoveTemp(AlphaJMesh), Softs::FDeformableXPBDCorotatedParams());
			}
		}
	}
}

void FDeformableFleshConstraints::CreateMuscleActivationConstraints(const TSharedPtr<const FManagedArrayCollection>& ManagedArrayCollection)
{
	GeometryCollection::Facades::FMuscleActivationFacade Facade(*ManagedArrayCollection);
	if (Facade.NumMuscles() == 0)
	{
		return;
	}

	MuscleActivationConstraints = MakeShared<Softs::FMuscleActivationTetrahedralConstraints>();
	MuscleActivationConstraints->AddMuscles(Evolution->GetSoftBodyParticlesRange(ParticleRangeId), Facade);

	// Cache the authored muscle names and curve names for the statistics overlay; the rest collection is not retained past setup.
	MuscleNames.Reset(MuscleActivationConstraints->NumMuscles());
	MuscleCurveNames.Reset(MuscleActivationConstraints->NumMuscles());
	for (int32 MuscleIndex = 0; MuscleIndex < MuscleActivationConstraints->NumMuscles(); ++MuscleIndex)
	{
		MuscleNames.Add(Facade.FindMuscleName(MuscleIndex));
		MuscleCurveNames.Add(Facade.FindMuscleCurveName(MuscleIndex));
	}

	// One-time inflation volume scale bake. Applied to whichever corotated constraint exists.
	if (MuscleActivationConstraints->NumMuscles() > 0)
	{
		if (CorotatedConstraints)
		{
			MuscleActivationConstraints->ApplyInflationVolumeScale(*CorotatedConstraints);
		}
		else if (GSCorotatedConstraints)
		{
			MuscleActivationConstraints->ApplyInflationVolumeScale(*GSCorotatedConstraints);
		}
	}
}

void FDeformableFleshConstraints::GetMuscleActivationStatistics(TArray<FString>& OutNames, TArray<float>& OutActivations) const
{
	OutNames.Reset();
	OutActivations.Reset();
	if (!MuscleActivationConstraints)
	{
		return;
	}

	const int32 NumMuscles = MuscleActivationConstraints->NumMuscles();
	OutNames.Reserve(NumMuscles);
	OutActivations.Reserve(NumMuscles);
	// During cache playback only the per-particle ParticleActivation is restored (the per-muscle array is not stepped), so read the
	// muscle's value back from any vertex in its range; this also matches the live value, which is scattered from it each substep.
	const bool bUseParticleActivation = ParticleActivation.Num() > 0;
	for (int32 MuscleIndex = 0; MuscleIndex < NumMuscles; ++MuscleIndex)
	{
		const bool bHasName = MuscleNames.IsValidIndex(MuscleIndex) && !MuscleNames[MuscleIndex].IsEmpty();
		FString Label = bHasName ? MuscleNames[MuscleIndex] : FString::Printf(TEXT("Muscle %d"), MuscleIndex);
		if (MuscleCurveNames.IsValidIndex(MuscleIndex) && !MuscleCurveNames[MuscleIndex].IsEmpty())
		{
			Label += FString::Printf(TEXT(" (%s)"), *MuscleCurveNames[MuscleIndex]);
		}
		OutNames.Add(MoveTemp(Label));

		const int32 VertexOffset = MuscleActivationConstraints->GetMuscleVertexOffset(MuscleIndex);
		float Activation = (float)MuscleActivationConstraints->GetMuscleActivation(MuscleIndex);
		if (bUseParticleActivation && ParticleActivation.IsValidIndex(VertexOffset) && ParticleActivation[VertexOffset] >= 0.f)
		{
			Activation = ParticleActivation[VertexOffset];
		}
		OutActivations.Add(Activation);
	}
}

void FDeformableFleshConstraints::CreateVolumeConstraints(const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties,
	const TSharedPtr<const FManagedArrayCollection>& ManagedArrayCollection)
{
	// GS-only feature: matches upstream FGaussSeidelUnilateralVolumeConstraints availability.
	if (!GetUseGSRules(DeformableCollectionProperties))
	{
		return;
	}

	const TManagedArray<FIntVector4>* Tetrahedron = ManagedArrayCollection->FindAttribute<FIntVector4>("Tetrahedron", "Tetrahedral");
	if (!Tetrahedron)
	{
		return;
	}

	const int32 NumElements = Tetrahedron->Num();
	if (NumElements == 0)
	{
		return;
	}

	TArray<Chaos::TVec4<int32>> Elements;
	Elements.SetNum(NumElements);
	for (int32 ElementIdx = 0; ElementIdx < NumElements; ++ElementIdx)
	{
		const FIntVector4& V = (*Tetrahedron)[ElementIdx];
		Elements[ElementIdx] = Chaos::TVec4<int32>(V.X, V.Y, V.Z, V.W); //offset is added in FSolverParticlesRange.GetP()
	}

	TArray<FSolverReal> StiffnessArray;
	StiffnessArray.Init(1.f, NumElements);
	if (const TManagedArray<FSolverReal>* IncompressibilityArray = ManagedArrayCollection->FindAttribute<FSolverReal>("Incompressibility", FGeometryCollection::VerticesGroup))
	{
		for (int32 ElementIdx = 0; ElementIdx < NumElements; ++ElementIdx)
		{
			const FIntVector4& V = (*Tetrahedron)[ElementIdx];
			StiffnessArray[ElementIdx] = ((*IncompressibilityArray)[V.X] + (*IncompressibilityArray)[V.Y]
				+ (*IncompressibilityArray)[V.Z] + (*IncompressibilityArray)[V.W]) / 4.f;
		}
	}

	GSVolumeConstraints = MakeShared<Softs::FGaussSeidelUnilateralVolumeConstraints>(
		Evolution->GetSoftBodyParticlesRange(ParticleRangeId), MoveTemp(Elements), MoveTemp(StiffnessArray));
}

void FDeformableFleshConstraints::CreateWeakConstraints(const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties,
	const TSharedPtr<const FManagedArrayCollection>& ManagedArrayCollection)
{
	const GeometryCollection::Facades::FPositionTargetFacade PositionTargets(*ManagedArrayCollection);

	TArray<TArray<int32>> PositionTargetIndices;
	TArray<TArray<FSolverReal>> PositionTargetWeights;
	TArray<TArray<int32>> PositionTargetSecondIndices;
	TArray<TArray<FSolverReal>> PositionTargetSecondWeights;
	TArray<FSolverReal> PositionTargetStiffness;
	TArray<bool> PositionTargetIsAnisotropic;
	TArray<bool> PositionTargetIsZeroRestLength;
	const int32 NumPositionTargets = PositionTargets.NumPositionTargets();
	PositionTargetIndices.SetNum(NumPositionTargets);
	PositionTargetWeights.SetNum(NumPositionTargets);
	PositionTargetSecondIndices.SetNum(NumPositionTargets);
	PositionTargetSecondWeights.SetNum(NumPositionTargets);
	PositionTargetStiffness.SetNum(NumPositionTargets);
	PositionTargetIsAnisotropic.SetNum(NumPositionTargets);
	PositionTargetIsZeroRestLength.SetNum(NumPositionTargets);

	// Read in position target info
	for (int i = NumPositionTargets - 1; i >= 0; i--)
	{
		const GeometryCollection::Facades::FPositionTargetsData DataPackage = PositionTargets.GetPositionTarget(i);
		PositionTargetIndices[i] = DataPackage.SourceIndex;
		PositionTargetWeights[i] = DataPackage.SourceWeights;
		PositionTargetSecondIndices[i] = DataPackage.TargetIndex;
		PositionTargetSecondWeights[i] = DataPackage.TargetWeights;
		PositionTargetStiffness[i] = DataPackage.Stiffness;
		PositionTargetIsAnisotropic[i] = DataPackage.bIsAnisotropic;
		PositionTargetIsZeroRestLength[i] = DataPackage.bIsZeroRestLength;
	}

	if (GetUseGSRules(DeformableCollectionProperties))
	{
		GSWeakConstraints = MakeShared<Softs::FGaussSeidelSpringConstraints>(PositionTargetIndices, PositionTargetWeights,
				PositionTargetStiffness, PositionTargetSecondIndices, PositionTargetSecondWeights,
				PositionTargetIsAnisotropic, PositionTargetIsZeroRestLength);
		GSWeakConstraints->ComputeInitialWCData(Evolution->GetSoftBodyParticlesRange(ParticleRangeId));
	}
	else
	{
		WeakConstraints = MakeShared<Softs::FXPBDWeightedSpringConstraints>(Evolution->GetSoftBodyParticlesRange(ParticleRangeId),
				PositionTargetIndices, PositionTargetWeights, PositionTargetStiffness, PositionTargetSecondIndices,
			PositionTargetSecondWeights);
	}
}

void FDeformableFleshConstraints::CreateCollisionConstraint(
	const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	Softs::FSolverReal MeshScale,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
	const TArray<const FClothComplexColliders*>& ComplexColliders)
{
	// Always create collision constraint
	check(LastSubframeCollisionTransformsCCD);

	TMap<Softs::FParticleRangeIndex, Softs::FPBDComplexColliderBoneData> ComplexBoneData;
	for (const FClothComplexColliders* Colliders : ComplexColliders)
	{
		if (Colliders)
		{
			Colliders->ExtractComplexColliderBoneData(ComplexBoneData);
		}
	}

	CollisionConstraint = MakeShared<Softs::FPBDSoftBodyCollisionConstraint>(
		*LastSubframeCollisionTransformsCCD,
		ConfigProperties,
		MeshScale,
		CollisionParticleCollided,
		CollisionContacts,
		CollisionNormals,
		CollisionPhis,
		ComplexBoneData
	);
}

void FDeformableFleshConstraints::AddMuscleActivationInitRule(Softs::FXPBDCorotatedTetrahedralConstraints* Target)
{
	if (!MuscleActivationConstraints || !Target)
	{
		return;
	}
	AddPostInitialGuessParallelInitRule(
		[this, Target](const Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt, const Softs::ESolverMode SolverMode)
		{
			if ((SolverMode & Softs::ESolverMode::PBD) != Softs::ESolverMode::None)
			{
				// Base mode writes the per-substep activations: length-based recomputes here, inverse dynamics is solved
				// once per frame (in SolveInverseMuscleActivation) and left in place, and None leaves activations at zero.
				if (this->bDoLengthBasedMuscleActivation)
				{
					this->MuscleActivationConstraints->UpdateLengthBasedMuscleActivation(Particles);
				}
				// The animation-curve override layers on top of whichever base mode ran, overwriting the curve-keyed muscles.
				if (this->bOverrideMuscleActivationWithAnimatedCurves)
				{
					// Apply the curve-driven override using the same alpha the kinematic-position blend uses.
					const Softs::FSolverReal InterpolationAlpha = Evolution
						? Evolution->GetCurrentInterpolationAlpha()
						: (Softs::FSolverReal)1;
					const int32 NumOverrides = FMath::Min(MuscleOverrideIndices.Num(), CurrentMuscleOverrideValues.Num());
					const bool bHasPreviousFrame = (PreviousMuscleOverrideValues.Num() == NumOverrides);
					for (int32 OverrideIdx = 0; OverrideIdx < NumOverrides; ++OverrideIdx)
					{
						const float CurrentValue = CurrentMuscleOverrideValues[OverrideIdx];
						const float PreviousValue = bHasPreviousFrame ? PreviousMuscleOverrideValues[OverrideIdx] : CurrentValue;
						const float BlendedActivation = InterpolationAlpha * CurrentValue
							+ ((Softs::FSolverReal)1 - InterpolationAlpha) * PreviousValue;
						this->MuscleActivationConstraints->SetMuscleActivation(MuscleOverrideIndices[OverrideIdx], BlendedActivation);
					}
				}
				this->MuscleActivationConstraints->ApplyMuscleActivation(*Target);

				// Scatter the per-muscle activation onto per-particle so the cache and the muscle-activation debug draw have a current per-vertex value, with -1 for non-muscle particles.
				this->ParticleActivation.Init(-1.f, Particles.GetRangeSize());
				for (int32 MuscleIndex = 0; MuscleIndex < this->MuscleActivationConstraints->NumMuscles(); ++MuscleIndex)
				{
					const int32 VertexOffset = this->MuscleActivationConstraints->GetMuscleVertexOffset(MuscleIndex);
					const int32 VertexCount = this->MuscleActivationConstraints->GetMuscleVertexCount(MuscleIndex);
					const float Activation = (float)this->MuscleActivationConstraints->GetMuscleActivation(MuscleIndex);
					for (int32 VertexIdx = VertexOffset; VertexIdx < VertexOffset + VertexCount && this->ParticleActivation.IsValidIndex(VertexIdx); ++VertexIdx)
					{
						this->ParticleActivation[VertexIdx] = Activation;
					}
				}
			}
		});
}

void FDeformableFleshConstraints::PushMuscleOverride(TArray<int32> InMuscleIndices, TArray<float> InMuscleValues)
{
	// Swap previous <- current and write the new current ahead of the per-frame substep loop.
	PreviousMuscleOverrideValues = MoveTemp(CurrentMuscleOverrideValues);
	MuscleOverrideIndices = MoveTemp(InMuscleIndices);
	CurrentMuscleOverrideValues = MoveTemp(InMuscleValues);
}

void FDeformableFleshConstraints::CreateInverseMuscleActivationConstraints(
	const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const TSharedPtr<const FManagedArrayCollection>& ManagedArrayCollection)
{
	if (!MuscleActivationConstraints || MuscleActivationConstraints->NumMuscles() == 0 || !ManagedArrayCollection)
	{
		return;
	}
	InverseMuscleActivation = MakeShared<FInverseMuscleActivationConstraints>();
	const bool bClampToOne = GetClampInverseActivationToOne(ConfigProperties);
	if (!InverseMuscleActivation->Initialize(ParticleRangeId, MuscleActivationConstraints, ManagedArrayCollection, bClampToOne))
	{
		// Setup incomplete (missing streamlines or joints): drop the solver so the per-substep path stays inert.
		InverseMuscleActivation.Reset();
		bDoInverseMuscleActivation = false;
	}
}

void FDeformableFleshConstraints::SolveInverseMuscleActivation(
	Softs::FUnifiedDeformableSolver* InSolver,
	const TArray<FTransform>& BoneTransforms,
	const TConstArrayView<int32>& BoneMap,
	const FTransform3f& ComponentToLocalSpace)
{
	if (bDoInverseMuscleActivation && InverseMuscleActivation && InverseMuscleActivation->IsValid())
	{
		InverseMuscleActivation->Solve(InSolver, BoneTransforms, BoneMap, ComponentToLocalSpace);
	}
}

void FDeformableFleshConstraints::AddCollisionConstraintRule()
{
	if (!CollisionConstraint)
	{
		return;
	}
	AddPerIterationCollisionPBDConstraintRule(
		[this](Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt, const TArray<Softs::FSolverCollisionParticlesRange>& CollisionParticles)
		{
			ApplyCollisionConstraint(Particles, Dt, CollisionParticles);
		});
}

void FDeformableFleshConstraints::CreatePBDRules()
{
	if (ExternalForces)
	{
		AddExternalForceRule_Apply(ExternalForces.Get());
	}

	if (CorotatedConstraints)
	{
		constexpr bool bInitParticles = false;
		AddXPBDParallelInitRule<bInitParticles>(CorotatedConstraints.Get());
		constexpr bool bPostCollisions = false;
		AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(CorotatedConstraints.Get());
	}
	if (WeakConstraints)
	{
		constexpr bool bInitParticles = true;
		AddXPBDParallelInitRule<bInitParticles>(WeakConstraints.Get());
		constexpr bool bPostCollisions = false;
		AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(WeakConstraints.Get());
	}

	AddMuscleActivationInitRule(CorotatedConstraints.Get());
	AddCollisionConstraintRule();
}

void FDeformableFleshConstraints::Update(
	const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
	const TMap<FString, const TSet<int32>*>& VertexSets,
	const TMap<FString, const TSet<int32>*>& FaceSets,
	const TMap<FString, TConstArrayView<int32>>& FaceIntMaps,
	Softs::FSolverReal MeshScale,
	Softs::FSolverReal MaxDistancesScale,
	const FRotation3& LocalSpaceRotation,
	const FRotation3& ReferenceSpaceRotation)
{
	bool bUsePointBasedWindModel = false;
	if (ExternalForces)
	{
		ExternalForces->SetProperties(ConfigProperties, WeightMaps);
		bUsePointBasedWindModel = ExternalForces->UsePointBasedWindModel();
	}
}

void FDeformableFleshConstraints::CreateGSRules(const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties)
{
	check(Evolution);
	static IConsoleVariable* const CVarDeformableGSMaxDxRatio = IConsoleManager::Get().FindConsoleVariable(TEXT("p.Chaos.Deformable.GSMaxDxRatio"));
	GSMainConstraint = MakeShared<Softs::FGaussSeidelMainConstraints>(Evolution->GetSoftBodyParticlesRange(ParticleRangeId),
		DeformableCollectionProperties, CVarDeformableGSMaxDxRatio->GetFloat());

	// Only need to init and apply GSMainConstraint, all constraints are embedded implicitly in the residual and hessian computation inside Apply
	AddPostInitialGuessParallelInitRule(
		[this](const Softs::FSolverParticlesRange& ParticlesRange, const Softs::FSolverReal Dt, const Softs::ESolverMode SolverMode)
		{
			if ((SolverMode & Softs::ESolverMode::PBD) != Softs::ESolverMode::None)
			{
				GSMainConstraint->Init(Dt, ParticlesRange);
			}
		});
	AddPerIterationPBDConstraintRule(
		[this](Softs::FSolverParticlesRange& ParticlesRange, const Softs::FSolverReal Dt)
		{
			GSMainConstraint->Apply(ParticlesRange, Dt);
		});
	// Add residual and hessian computation from each constraint
	if (ExternalForces)
	{
		AddExternalForceRule_Apply(ExternalForces.Get());
	}

	if (GSCorotatedConstraints)
	{
		TArray<TArray<int32>> IncidentElements, IncidentElementsLocal;
		GSMainConstraint->AddStaticConstraints(GSCorotatedConstraints->GetMeshArray(), GSCorotatedConstraints->GetIncidentElements(), GSCorotatedConstraints->GetIncidentElementsLocal());

		const int32 StaticIndex = GSMainConstraint->AddStaticConstraintResidualAndHessianRange(1);

		GSMainConstraint->StaticConstraintResidualAndHessian()[StaticIndex] = [this](const Softs::FSolverParticlesRange& Particles, const int32 ElementIndex, const int32 ElementIndexLocal, const FSolverReal Dt, TVec3<FSolverReal>& ParticleResidual, Chaos::PMatrix<FSolverReal, 3, 3>& ParticleHessian)
			{
				this->GSCorotatedConstraints->AddHyperelasticResidualAndHessian(Particles, ElementIndex, ElementIndexLocal, Dt, ParticleResidual, ParticleHessian);
			};
		GSMainConstraint->StaticConstraintBatchResidualAndHessian()[StaticIndex] = [this](const Softs::FSolverParticlesRange& Particles, TConstArrayView<int32> ElementIndices, TConstArrayView<int32> ElementIndicesLocal, const int32 ElementOffset, const FSolverReal Dt, TVec3<FSolverReal>& ParticleResidual, Chaos::PMatrix<FSolverReal, 3, 3>& ParticleHessian)
			{
				this->GSCorotatedConstraints->AddHyperelasticResidualAndHessianBatch(Particles, ElementIndices, ElementIndicesLocal, ElementOffset, Dt, ParticleResidual, ParticleHessian);
			};
	}
	if (GSWeakConstraints)
	{
		const TArray<TArray<int32>>* StaticIncidentElements = nullptr;
		const TArray<TArray<int32>>* StaticIncidentElementsLocal = nullptr;
		const TArray<TArray<int32>>& StaticConstraints = GSWeakConstraints->GetStaticConstraintArrays(StaticIncidentElements, StaticIncidentElementsLocal);
		GSMainConstraint->AddStaticConstraints(StaticConstraints, *StaticIncidentElements, *StaticIncidentElementsLocal);

		const int32 StaticIndex = GSMainConstraint->AddStaticConstraintResidualAndHessianRange(1);
		GSMainConstraint->StaticConstraintResidualAndHessian()[StaticIndex] = [this](const Softs::FSolverParticlesRange& Particles, const int32 ConstraintIndex, const int32 ConstraintIndexLocal, const FSolverReal Dt, TVec3<FSolverReal>& ParticleResidual, Chaos::PMatrix<FSolverReal, 3, 3>& ParticleHessian)
			{
				this->GSWeakConstraints->AddWCResidual(Particles, ConstraintIndex, ConstraintIndexLocal, Dt, ParticleResidual, ParticleHessian);
			};

		const int32 PerNodeIndex = GSMainConstraint->AddPerNodeHessianRange(1);
		GSMainConstraint->PerNodeHessian()[PerNodeIndex] = [this](const int32 p, const FSolverReal Dt, Chaos::PMatrix<FSolverReal, 3, 3>& ParticleHessian)
			{
				this->GSWeakConstraints->AddWCHessian(p, Dt, ParticleHessian);
			};

		constexpr bool bInitParticles = true;
		AddXPBDParallelInitRule<bInitParticles>(GSWeakConstraints.Get());
	}

	if (GSVolumeConstraints)
	{
		const TArray<TArray<int32>>* StaticIncidentElements = nullptr;
		const TArray<TArray<int32>>* StaticIncidentElementsLocal = nullptr;
		const TArray<TArray<int32>> StaticConstraints = GSVolumeConstraints->GetStaticConstraintArrays(StaticIncidentElements, StaticIncidentElementsLocal);
		GSMainConstraint->AddStaticConstraints(StaticConstraints, *StaticIncidentElements, *StaticIncidentElementsLocal);

		const int32 StaticIndex = GSMainConstraint->AddStaticConstraintResidualAndHessianRange(1);
		GSMainConstraint->StaticConstraintResidualAndHessian()[StaticIndex] =
			[this](const Softs::FSolverParticlesRange& Particles, const int32 ConstraintIndex, const int32 ConstraintIndexLocal, const FSolverReal Dt, TVec3<FSolverReal>& ParticleResidual, Chaos::PMatrix<FSolverReal, 3, 3>& ParticleHessian)
			{
				this->GSVolumeConstraints->AddResidualAndHessian(Particles, ConstraintIndex, ConstraintIndexLocal, Dt, ParticleResidual, ParticleHessian);
			};
	}

	AddMuscleActivationInitRule(GSCorotatedConstraints.Get());
	AddCollisionConstraintRule();
	//TODO: support other constraints: XEdgeConstraints, etc...

	// Note: Don't need to init static color here (going to change anyways after cross asset constraints)
	// Init static color in FUnifiedDeformableSolver::InitializeCrossAssetConstraints
}
#if CHAOS_DEBUG_DRAW
void FDeformableFleshConstraints::DebugDraw(EDeformableDebugDraw DebugDrawType, const Softs::FSolverParticlesRange& Particles, const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	switch (DebugDrawType)
	{
	case EDeformableDebugDraw::FictitiousAngularForces:
		if (ExternalForces)
		{
			ExternalForces->DebugDrawFictitiousAngularForces(Particles, Handle, Params);
		}
		break;

	case EDeformableDebugDraw::StaticSprings:
		if (GSWeakConstraints)
		{
			GSWeakConstraints->DebugDrawStatic(Particles, Handle, Params);
		}
		if (WeakConstraints)
		{
			WeakConstraints->DebugDraw(Particles, Handle, Params);
		}
		break;

	case EDeformableDebugDraw::CollisionSprings:
		if (GSWeakConstraints)
		{
			GSWeakConstraints->DebugDrawCollision(Particles, Handle, Params);
		}
		break;

	// TODO: Add cases for flesh constraint types as they are created:
	// - CorotatedConstraints / GSCorotatedConstraints (tetrahedral edge visualization)
	default:
		break;
	}
}
#endif // CHAOS_DEBUG_DRAW

}  // End namespace Chaos