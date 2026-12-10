// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosUnifiedDeformableSolver/ChaosDeformableClothConstraints.h"

#if CHAOS_DEBUG_DRAW
#include "Chaos/ChaosDebugDrawInterface.h"
#include "Chaos/Deformable/DeformableDebugDraw.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableDebugDraw.h"
#include "Chaos/Deformable/DeformableDebugDrawMesh.h"
#endif
#include "ChaosCloth/ChaosClothingAccessoryMeshData.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationConfig.h"
#include "ChaosUnifiedDeformableSolver/DeformableEvolution.h"
#include "ChaosCloth/ChaosClothingPatternData.h"
#include "ChaosCloth/ChaosClothComplexColliders.h"
#include "Chaos/PBDSpringConstraints.h"
#include "Chaos/XPBDSpringConstraints.h"
#include "Chaos/XPBDStretchBiasElementConstraints.h"
#include "Chaos/XPBDAnisotropicSpringConstraints.h"
#include "Chaos/PBDBendingConstraints.h"
#include "Chaos/XPBDBendingConstraints.h"
#include "Chaos/XPBDAnisotropicBendingConstraints.h"
#include "Chaos/PBDAxialSpringConstraints.h"
#include "Chaos/XPBDAxialSpringConstraints.h"
#include "Chaos/PBDVolumeConstraint.h"
#include "Chaos/XPBDLongRangeConstraints.h"
#include "Chaos/PBDSphericalConstraint.h"
#include "Chaos/PBDAnimDriveConstraint.h"
#include "Chaos/PBDShapeConstraints.h"
#include "Chaos/PBDCollisionSpringConstraints.h"
#include "Chaos/PBDSelfCollisionSphereConstraints.h"
#include "Chaos/PBDKinematicTriangleMeshCollisions.h"
#include "Chaos/PBDTriangleMeshCollisions.h"
#include "Chaos/PBDTriangleMeshIntersections.h"
#include "Chaos/PBDUnilateralTetConstraints.h"
#include "Chaos/PBDSoftBodyCollisionConstraint.h"
#include "Chaos/SoftsExternalForces.h"
#include "Chaos/VelocityField.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/Deformable/GaussSeidelMainConstraint.h"
#include "Chaos/Deformable/GaussSeidelWeakConstraints.h"
#include "Chaos/Deformable/GaussSeidelSphereRepulsionConstraints.h"
#include "Chaos/Utilities.h"
#include "Chaos/XPBDEmbeddedSpringConstraints.h"
#include "Chaos/CollectionEmbeddedSpringConstraintFacade.h"
#include "ChaosDeformable/ChaosDeformablePrivate.h"
#include "PhysicsProxy/PerSolverFieldSystem.h"
#include "Utils/ClothingMeshUtils.h"
#include "HAL/IConsoleManager.h"

namespace Chaos
{
	static void WarnUnsupportedGSConstraint(const TCHAR* const ConstraintName, const TCHAR* const ReplacementName)
	{
		WarnDeformableAuthoringIssue(FString::Printf(TEXT("%s is not supported by the Gauss-Seidel deformable solver and will be ignored; author %s instead."), ConstraintName, ReplacementName));
	}

template<bool bInitParticles, typename ConstraintType>
void FDeformableClothConstraints::AddXPBDParallelInitRule(ConstraintType* const Constraint)
{
	if constexpr (bInitParticles)
	{
		AddPostInitialGuessParallelInitRule(
			[Constraint, Evolution = this->Evolution](const Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt, const Softs::ESolverMode SolverMode)
		{
			Constraint->ApplyProperties(Dt, Evolution->GetIterations());
			if ((SolverMode & Softs::ESolverMode::PBD) != Softs::ESolverMode::None)
			{
				Constraint->Init(Particles);
			}
		});
	}
	else
	{
		AddPostInitialGuessParallelInitRule(
			[Constraint, Evolution = this->Evolution](const Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt, const Softs::ESolverMode SolverMode)
		{
			Constraint->ApplyProperties(Dt, Evolution->GetIterations());
			if ((SolverMode & Softs::ESolverMode::PBD) != Softs::ESolverMode::None)
			{
				Constraint->Init();
			}
		});
	}
}

template<typename ConstraintType>
void FDeformableClothConstraints::AddPBDParallelInitRule(ConstraintType* const Constraint)
{
	AddPostInitialGuessParallelInitRule(
		[Constraint, Evolution = this->Evolution](const Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt, const Softs::ESolverMode SolverMode)
	{
		if ((SolverMode & Softs::ESolverMode::PBD) != Softs::ESolverMode::None)
		{
			Constraint->ApplyProperties(Dt, Evolution->GetIterations());
		}
	});
}

FDeformableClothConstraints::FDeformableClothConstraints()
	: FDeformableSoftBodyConstraints()
	, AnimationPositions(nullptr)
	, AnimationNormals(nullptr)
	, AnimationVelocities(nullptr)
	, ParticleOffset(0)
	, NumParticles(0)
	, PerSolverField(nullptr)
{
}

void FDeformableClothConstraints::Initialize(
	Softs::FDeformableEvolution* InEvolution,
	FPerSolverFieldSystem* InPerSolverField,
	const TArray<Softs::FSolverVec3>& InInterpolatedAnimationPositions,
	const TArray<Softs::FSolverVec3>& InInterpolatedAnimationNormals,
	const TArray<Softs::FSolverVec3>& InAnimationVelocities,
	const TArray<Softs::FSolverVec3>& InNormals,
	const TArray<Softs::FSolverRigidTransform3>& InLastSubframeCollisionTransformsCCD,
	TArray<bool>& InCollisionParticleCollided,
	TArray<Softs::FSolverVec3>& InCollisionContacts,
	TArray<Softs::FSolverVec3>& InCollisionNormals,
	TArray<Softs::FSolverReal>& InCollisionPhis,
	int32 InParticleRangeId)
{
	Evolution = InEvolution;
	PerSolverField = InPerSolverField;
	AnimationPositions = &InInterpolatedAnimationPositions;
	AnimationNormals = &InInterpolatedAnimationNormals;
	AnimationVelocities = &InAnimationVelocities;
	Normals = &InNormals;
	LastSubframeCollisionTransformsCCD = &InLastSubframeCollisionTransformsCCD;
	CollisionParticleCollided = &InCollisionParticleCollided;
	CollisionContacts = &InCollisionContacts;
	CollisionNormals = &InCollisionNormals;
	CollisionPhis = &InCollisionPhis;
	ParticleOffset = 0;
	ParticleRangeId = InParticleRangeId;
	NumParticles = Evolution->GetSoftBodyParticleNum(ParticleRangeId);
}

void FDeformableClothConstraints::OnCollisionRangeRemoved(int32 CollisionRangeId)
{
	if (CollisionConstraint)
	{
		CollisionConstraint->OnCollisionRangeRemoved(CollisionRangeId);
	}
	if (SkinnedTriangleCollisionsConstraint)
	{
		SkinnedTriangleCollisionsConstraint->OnCollisionRangeRemoved(CollisionRangeId);
	}
}

void FDeformableClothConstraints::RegisterGSSphereRepulsionTransientRule()
{
	const int32 TransientIndex = GSMainConstraint->AddTransientConstraintResidualAndHessianRange(1);
	GSMainConstraint->TransientConstraintResidualAndHessian()[TransientIndex] = [this](const Softs::FSolverParticlesRange& Particles, const int32 ConstraintIndex, const int32 ConstraintIndexLocal, const Softs::FSolverReal Dt, TVec3<Softs::FSolverReal>& ParticleResidual, Chaos::PMatrix<Softs::FSolverReal, 3, 3>& ParticleHessian)
		{
			this->GSSphereRepulsionConstraints->AddSphereRepulsionResidualAndHessian(Particles, ConstraintIndex, ConstraintIndexLocal, Dt, ParticleResidual, ParticleHessian);
		};
}

void FDeformableClothConstraints::AddGSSphereRepulsionTransientTopology(bool bInitColor)
{
	TArray<TArray<int32>> ExtraConstraints, ExtraIncidentElements, ExtraIncidentElementsLocal;
	GSSphereRepulsionConstraints->ReturnSphereRepulsionConstraints(ExtraConstraints, ExtraIncidentElements, ExtraIncidentElementsLocal);
	// An empty batch is still added so contact batches appended later stay aligned with their rule indices
	GSMainConstraint->AddTransientConstraints(ExtraConstraints, ExtraIncidentElements, ExtraIncidentElementsLocal);
	if (bInitColor && ExtraConstraints.Num())
	{
		GSMainConstraint->InitTransientColor(Evolution->GetSoftBodyParticlesRange(ParticleRangeId));
	}
}

void FDeformableClothConstraints::ReseedTransientConstraints()
{
	if (!GSSphereRepulsionConstraints || !GSMainConstraint)
	{
		return;
	}
	RegisterGSSphereRepulsionTransientRule();
	AddGSSphereRepulsionTransientTopology(/*bInitColor =*/ false); // the caller recolors after appending its own batches
}

void FDeformableClothConstraints::CreateGSRules(const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties)
{
	check(Evolution);
	static IConsoleVariable* const CVarDeformableGSMaxDxRatio = IConsoleManager::Get().FindConsoleVariable(TEXT("p.Chaos.Deformable.GSMaxDxRatio"));
	GSMainConstraint = MakeShared<Softs::FGaussSeidelMainConstraints>(Evolution->GetSoftBodyParticlesRange(ParticleRangeId),
		DeformableCollectionProperties, CVarDeformableGSMaxDxRatio? CVarDeformableGSMaxDxRatio->GetFloat() : 1.f);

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
	RegisterForceRules();

	if (GSCorotatedCodimensionalConstraint)
	{
		TArray<TArray<int32>> IncidentElements, IncidentElementsLocal;
		GSMainConstraint->AddStaticConstraints(GSCorotatedCodimensionalConstraint->GetConstraintsArray(), IncidentElements, IncidentElementsLocal);
		const int32 StaticIndex = GSMainConstraint->AddStaticConstraintResidualAndHessianRange(1);

		GSMainConstraint->StaticConstraintResidualAndHessian()[StaticIndex] = [this](const Softs::FSolverParticlesRange& Particles, const int32 ElementIndex, const int32 ElementIndexLocal, const Softs::FSolverReal Dt, TVec3<Softs::FSolverReal>& ParticleResidual, Chaos::PMatrix<Softs::FSolverReal, 3, 3>& ParticleHessian)
			{
				this->GSCorotatedCodimensionalConstraint->AddHyperelasticResidualAndHessian(Particles, ElementIndex, ElementIndexLocal, Dt, ParticleResidual, ParticleHessian);
			};
	}

	if (XBendingElementConstraints)
	{
		constexpr bool bInitParticles = true;
		AddXPBDParallelInitRule<bInitParticles>(XBendingElementConstraints.Get());

		TArray<TArray<int32>> IncidentElements, IncidentElementsLocal;
		GSMainConstraint->AddStaticConstraints(XBendingElementConstraints->GetConstraintsArray(), IncidentElements, IncidentElementsLocal);
		const int32 StaticIndex = GSMainConstraint->AddStaticConstraintResidualAndHessianRange(1);

		GSMainConstraint->StaticConstraintResidualAndHessian()[StaticIndex] = [this](const Softs::FSolverParticlesRange& Particles, const int32 ElementIndex, const int32 ElementIndexLocal, const Softs::FSolverReal Dt, TVec3<Softs::FSolverReal>& ParticleResidual, Chaos::PMatrix<Softs::FSolverReal, 3, 3>& ParticleHessian)
			{
				this->XBendingElementConstraints->AddBendingResidualAndHessian(Particles, ElementIndex, ElementIndexLocal, Dt, ParticleResidual, ParticleHessian);
			};
	}

	if (XAnisoBendingElementConstraints)
	{
		constexpr bool bInitParticles = true;
		AddXPBDParallelInitRule<bInitParticles>(XAnisoBendingElementConstraints.Get());

		TArray<TArray<int32>> IncidentElements, IncidentElementsLocal;
		GSMainConstraint->AddStaticConstraints(XAnisoBendingElementConstraints->GetConstraintsArray(), IncidentElements, IncidentElementsLocal);
		const int32 StaticIndex = GSMainConstraint->AddStaticConstraintResidualAndHessianRange(1);

		GSMainConstraint->StaticConstraintResidualAndHessian()[StaticIndex] = [this](const Softs::FSolverParticlesRange& Particles, const int32 ElementIndex, const int32 ElementIndexLocal, const Softs::FSolverReal Dt, TVec3<Softs::FSolverReal>& ParticleResidual, Chaos::PMatrix<Softs::FSolverReal, 3, 3>& ParticleHessian)
			{
				this->XAnisoBendingElementConstraints->AddAnisotropicBendingResidualAndHessian(Particles, ElementIndex, ElementIndexLocal, Dt, ParticleResidual, ParticleHessian);
			};
	}

	if (XStretchBiasConstraints)
	{
		// One-time rest data required by the residual path (DmInverse and measures).
		XStretchBiasConstraints->InitializeDmInvAndMeasures(Evolution->GetSoftBodyParticlesRange(ParticleRangeId));
		constexpr bool bInitParticles = false;
		AddXPBDParallelInitRule<bInitParticles>(XStretchBiasConstraints.Get());

		TArray<TArray<int32>> IncidentElements, IncidentElementsLocal;
		GSMainConstraint->AddStaticConstraints(XStretchBiasConstraints->GetConstraintsArray(), IncidentElements, IncidentElementsLocal);
		const int32 StaticIndex = GSMainConstraint->AddStaticConstraintResidualAndHessianRange(1);

		GSMainConstraint->StaticConstraintResidualAndHessian()[StaticIndex] = [this](const Softs::FSolverParticlesRange& Particles, const int32 ElementIndex, const int32 ElementIndexLocal, const Softs::FSolverReal Dt, TVec3<Softs::FSolverReal>& ParticleResidual, Chaos::PMatrix<Softs::FSolverReal, 3, 3>& ParticleHessian)
			{
				this->XStretchBiasConstraints->AddStretchBiasElementResidualAndHessian(Particles, ElementIndex, ElementIndexLocal, Dt, ParticleResidual, ParticleHessian);
			};
	}

	if (GSSpringConstraints)
	{
		const TArray<TArray<int32>>* StaticIncidentElements = nullptr;
		const TArray<TArray<int32>>* StaticIncidentElementsLocal = nullptr;
		const TArray<TArray<int32>>& StaticConstraints = GSSpringConstraints->GetStaticConstraintArrays(StaticIncidentElements, StaticIncidentElementsLocal);
		GSMainConstraint->AddStaticConstraints(StaticConstraints, *StaticIncidentElements, *StaticIncidentElementsLocal);

		const int32 StaticIndex = GSMainConstraint->AddStaticConstraintResidualAndHessianRange(1);
		GSMainConstraint->StaticConstraintResidualAndHessian()[StaticIndex] = [this](const Softs::FSolverParticlesRange& Particles, const int32 ConstraintIndex, const int32 ConstraintIndexLocal, const Softs::FSolverReal Dt, TVec3<Softs::FSolverReal>& ParticleResidual, Chaos::PMatrix<Softs::FSolverReal, 3, 3>& ParticleHessian)
			{
				this->GSSpringConstraints->AddWCResidual(Particles, ConstraintIndex, ConstraintIndexLocal, Dt, ParticleResidual, ParticleHessian);
			};

		const int32 PerNodeIndex = GSMainConstraint->AddPerNodeHessianRange(1);
		GSMainConstraint->PerNodeHessian()[PerNodeIndex] = [this](const int32 ParticleIndex, const Softs::FSolverReal Dt, Chaos::PMatrix<Softs::FSolverReal, 3, 3>& ParticleHessian)
			{
				this->GSSpringConstraints->AddWCHessian(ParticleIndex, Dt, ParticleHessian);
			};

		// FGaussSeidelSpringConstraints does not fit the AddXPBDParallelInitRule contract of ApplyProperties plus Init.
		AddPostInitialGuessParallelInitRule(
			[this](const Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt, const Softs::ESolverMode SolverMode)
			{
				if ((SolverMode & Softs::ESolverMode::PBD) != Softs::ESolverMode::None)
				{
					GSSpringConstraints->Init(Particles, Dt);
				}
			});
	}

	if (AnimDriveConstraints)
	{
		// Refresh the stiffness lookup each substep before residual evaluation.
		AddPBDParallelInitRule(AnimDriveConstraints.Get());

		// One single-ended constraint per particle, pulling toward the animated pose inside the Newton solve.
		TArray<TArray<int32>> AnimDriveElements;
		AnimDriveElements.SetNum(NumParticles);
		for (int32 Index = 0; Index < NumParticles; ++Index)
		{
			AnimDriveElements[Index].Add(Index);
		}
		TArray<TArray<int32>> IncidentElements, IncidentElementsLocal;
		GSMainConstraint->AddStaticConstraints(AnimDriveElements, IncidentElements, IncidentElementsLocal);
		const int32 StaticIndex = GSMainConstraint->AddStaticConstraintResidualAndHessianRange(1);

		GSMainConstraint->StaticConstraintResidualAndHessian()[StaticIndex] = [this](const Softs::FSolverParticlesRange& Particles, const int32 ConstraintIndex, const int32 ConstraintIndexLocal, const Softs::FSolverReal Dt, TVec3<Softs::FSolverReal>& ParticleResidual, Chaos::PMatrix<Softs::FSolverReal, 3, 3>& ParticleHessian)
			{
				this->AnimDriveConstraints->AddAnimDriveResidualAndHessian(Particles, ConstraintIndex, Dt, ParticleResidual, ParticleHessian);
			};
	}

	if (GSSphereRepulsionConstraints)
	{
		// Transient bucket: the rule registered up front owns slot 0, and per-substep batches (even empty ones) keep it aligned with later contact batches
		RegisterGSSphereRepulsionTransientRule();

		// Pair recompute only touches the repulsion object, so it is safe alongside the concurrent GSMain::Init parallel init.
		AddPostInitialGuessParallelInitRule(
			[this](const Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt, const Softs::ESolverMode SolverMode)
			{
				if ((SolverMode & Softs::ESolverMode::PBD) == Softs::ESolverMode::None || bSkipSelfCollisionInit)
				{
					return;
				}
				// Maps the authored [0,1] projection fraction s onto a per-pair stiffness k_c*Dt^2 = MeanMass*s/(1-s) via the implicit Euler equivalence.
				// The constraint derives k_c as the set value times the pair's mean mass, so each endpoint removes fraction s of the penetration per step.
				// The fraction is clamped below 1 because the equivalence produces infinite stiffness at a fraction of 1.
				constexpr Softs::FSolverReal MaxPBDFraction = (Softs::FSolverReal)0.99;
				const Softs::FSolverReal Fraction = FMath::Min(GSSphereRepulsionStiffnessFraction, MaxPBDFraction);
				GSSphereRepulsionConstraints->SetStiffness(Fraction / (((Softs::FSolverReal)1. - Fraction) * Dt * Dt));
				GSSphereRepulsionConstraints->UpdateSphereRepulsionConstraints(Particles, GSSphereRepulsionSurfaceVertices, GSSphereRepulsionComponentIndex);
			});

		// GSMain::Init (a parallel init) wipes transient topology, so registration runs in the sequential pre-substep phase.
		AddPreSubstepConstraintRule(
			[this](Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt, const Softs::ESolverMode SolverMode)
			{
				if ((SolverMode & Softs::ESolverMode::PBD) == Softs::ESolverMode::None)
				{
					return;
				}
				AddGSSphereRepulsionTransientTopology(/*bInitColor =*/ true);
			});
	}

	// One-sided limits stay per-iteration projections applied after the GS sweep, like body collision.
	RegisterMaxDistanceRule();
	RegisterBackstopRule();

	RegisterCollisionRules();
	RegisterSelfCollisionRules();

	// The PBD path's pre-substep tether clamp is undone under GS because the solve minimizes against the inertia target cached before it runs.
	// Clamping per iteration after the GS sweep keeps the tether limit on the converged result, like the other projections.
	if (LongRangeConstraints)
	{
		AddPerIterationPBDConstraintRule(
			[this](Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt)
			{
				constexpr int32 NumLRAIterations = 1;
				LongRangeConstraints->ApplyProperties(Dt, NumLRAIterations);
				LongRangeConstraints->Apply(Particles, Dt);
			});
	}

	// PBD-authored models whose [0,1] stiffness has no physical equivalent for the GS energy solve.
	if (BendingElementConstraints)
	{
		WarnUnsupportedGSConstraint(TEXT("PBD Bending Element"), TEXT("XPBD Bending"));
	}
	if (BendingConstraints)
	{
		WarnUnsupportedGSConstraint(TEXT("PBD Bending Spring"), TEXT("XPBD Bending Spring"));
	}
	if (AreaConstraints)
	{
		WarnUnsupportedGSConstraint(TEXT("PBD Area Spring"), TEXT("XPBD Area Spring"));
	}

	// Note: Don't need to init static color here (going to change anyways after cross asset constraints)
	// Init static color in FUnifiedDeformableSolver::InitializeCrossAssetConstraints
}

void FDeformableClothConstraints::AddRules(
	const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties,
	const FTriangleMesh& TriangleMesh,
	const FClothingPatternData* PatternData,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
	const TMap<FString, const TSet<int32>*>& VertexSets,
	const TMap<FString, const TSet<int32>*>& FaceSets,
	const TMap<FString, TConstArrayView<int32>>& FaceIntMaps,
	const TArray<TConstArrayView<TTuple<int32, int32, FRealSingle>>>& Tethers,
	Softs::FSolverReal MeshScale, bool bEnabled,
	const TArray<const FClothComplexColliders*>& ComplexColliders,
	const TSharedPtr<const FManagedArrayCollection>& ManagedArrayCollection,
	const TMap<FName, FClothingAccessoryMeshData>* AccessoryMeshes)
{
	// Self collisions
	CreateSelfCollisionConstraints(ConfigProperties, DeformableCollectionProperties, WeightMaps, VertexSets, FaceSets, FaceIntMaps, TriangleMesh);

	// Edge constraints
	CreateStretchConstraints(ConfigProperties, DeformableCollectionProperties, WeightMaps, TriangleMesh, PatternData, ManagedArrayCollection, MeshScale);

	if (Evolution)
	{
		Softs::FSolverParticlesRange Particles = Evolution->GetSoftBodyParticlesRange(ParticleRangeId);
		const FClothConstraintParticles ConstraintParticles(Particles, NumParticles);

		// Bending constraints
		CreateBendingConstraints(ConstraintParticles, ConfigProperties, WeightMaps, TriangleMesh, PatternData);

		// Extreme deformation constraints
		CreateExtremeDeformationConstraints(ConstraintParticles, ConfigProperties, WeightMaps, VertexSets, TriangleMesh);

		// Area constraints
		CreateAreaConstraints(ConstraintParticles, ConfigProperties, WeightMaps, TriangleMesh, PatternData);

		// Long range constraints
		CreateLongRangeConstraints(ConstraintParticles, ConfigProperties, WeightMaps, Tethers, MeshScale);

		// Max distances
		CreateMaxDistanceConstraints(ConstraintParticles, *AnimationPositions, ConfigProperties, WeightMaps, MeshScale);

		// Backstop Constraints
		CreateBackstopConstraints(ConstraintParticles, *AnimationPositions, *AnimationNormals, ConfigProperties, WeightMaps, MeshScale, AccessoryMeshes);

		// Animation Drive Constraints
		check(AnimationVelocities);
		CreateAnimDriveConstraints(ConstraintParticles, *AnimationPositions, *AnimationVelocities, ConfigProperties, WeightMaps);

		// External Forces
		CreateExternalForces(ConfigProperties, WeightMaps);

		// Velocity Field
		CreateVelocityAndPressureField(ConstraintParticles, ConfigProperties, WeightMaps, TriangleMesh);

		// Body collisions
		CreateCollisionConstraint(ConfigProperties, MeshScale, WeightMaps, ComplexColliders);

		// ClothCloth Springs
		CreateClothClothConstraints(ConstraintParticles, ConfigProperties, WeightMaps, ManagedArrayCollection);
	}

	// Commit rules to solver
	if (Evolution)
	{
		if (GetUseGSRules(DeformableCollectionProperties))
		{
			// Fold the spring-shaped models built above into the consolidated GS spring constraint before wiring rules.
			CreateGSSpringConstraints();
			CreateGSRules(DeformableCollectionProperties);
		}
		else
		{
			CreatePBDRules();
		}
	}
}

void FDeformableClothConstraints::CreateSelfCollisionConstraints(const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
	const TMap<FString, const TSet<int32>*>& VertexSets,
	const TMap<FString, const TSet<int32>*>& FaceSets,
	const TMap<FString, TConstArrayView<int32>>& FaceIntMaps, const FTriangleMesh& TriangleMesh)
{
	if (Softs::FPBDCollisionSpringConstraints::IsEnabled(ConfigProperties))
	{
		SelfCollisionInit = MakeShared<Softs::FPBDTriangleMeshCollisions>(
			ParticleOffset,
			NumParticles,
			FaceSets,
			TriangleMesh,
			ConfigProperties);

		SelfCollisionConstraints = MakeShared<Softs::FPBDCollisionSpringConstraints>(
			ParticleOffset,
			NumParticles,
			TriangleMesh,
			AnimationPositions,
			WeightMaps,
			FaceIntMaps,
			ConfigProperties);

		SelfIntersectionConstraints = MakeShared<Softs::FPBDTriangleMeshIntersections>(
			ParticleOffset,
			NumParticles,
			TriangleMesh);
	}
	else if (Softs::FPBDSelfCollisionSphereConstraints::IsEnabled(ConfigProperties))
	{
		if (Evolution && GetUseGSRules(DeformableCollectionProperties))
		{
			// Native GS sphere repulsion.
			// The stiffness is set per substep from the authored fraction because the mapping depends on Dt.
			const Softs::FSolverReal Radius = FMath::Max((Softs::FSolverReal)Softs::FPBDSelfCollisionSphereConstraints::GetSelfCollisionSphereRadius(ConfigProperties, 0.5f), (Softs::FSolverReal)0.);
			GSSphereRepulsionStiffnessFraction = FMath::Clamp((Softs::FSolverReal)Softs::FPBDSelfCollisionSphereConstraints::GetSelfCollisionSphereStiffness(ConfigProperties, 0.5f), (Softs::FSolverReal)0., (Softs::FSolverReal)1.);
			GSSphereRepulsionConstraints = MakeShared<Softs::FGaussSeidelParticleSphereRepulsionConstraints>(
				Radius, (Softs::FSolverReal)0., Evolution->GetSoftBodyParticlesRange(ParticleRangeId));

			const FString SetName = Softs::FPBDSelfCollisionSphereConstraints::GetSelfCollisionSphereSetNameString(ConfigProperties, Softs::FPBDSelfCollisionSphereConstraints::SelfCollisionSphereSetNameName.ToString());
			if (const TSet<int32>* const VertexSet = VertexSets.FindRef(SetName, nullptr))
			{
				GSSphereRepulsionSurfaceVertices = VertexSet->Array();
			}
			else
			{
				GSSphereRepulsionSurfaceVertices.SetNum(NumParticles);
				for (int32 Index = 0; Index < NumParticles; ++Index)
				{
					GSSphereRepulsionSurfaceVertices[Index] = Index;
				}
			}
			// Identity component indices so the update's same-component filter never rejects pairs within this single cloth.
			GSSphereRepulsionComponentIndex.SetNum(NumParticles);
			for (int32 Index = 0; Index < NumParticles; ++Index)
			{
				GSSphereRepulsionComponentIndex[Index] = Index;
			}
		}
		else
		{
			SelfCollisionSphereConstraints = MakeShared<Softs::FPBDSelfCollisionSphereConstraints>(
				ParticleOffset,
				NumParticles,
				VertexSets,
				ConfigProperties);
		}
	}
}

// Resolve the per-vertex isotropic XPBD edge spring stretch stiffness, mirroring FXPBDStretchBiasElementConstraints::GetAuthoredStretchStiffness for the corotated codimensional stretch override.
static void GetAuthoredEdgeSpringStiffness(
	const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
	const int32 NumParticles,
	TArray<Softs::FSolverReal>& OutPerVertexStiffness)
{
	static const FName XPBDEdgeSpringStiffnessName(TEXT("XPBDEdgeSpringStiffness"));
	const FVector2f WeightedValue = ConfigProperties.GetWeightedFloatValue(XPBDEdgeSpringStiffnessName, 0.f);
	const TConstArrayView<FRealSingle> Multipliers = WeightMaps.FindRef(ConfigProperties.GetStringValue(XPBDEdgeSpringStiffnessName, XPBDEdgeSpringStiffnessName.ToString()));
	OutPerVertexStiffness.SetNumUninitialized(NumParticles);
	if (Multipliers.Num() == NumParticles)
	{
		for (int32 ParticleIndex = 0; ParticleIndex < NumParticles; ++ParticleIndex)
		{
			OutPerVertexStiffness[ParticleIndex] = FMath::Lerp(WeightedValue[0], WeightedValue[1], FMath::Clamp((Softs::FSolverReal)Multipliers[ParticleIndex], (Softs::FSolverReal)0., (Softs::FSolverReal)1.));
		}
	}
	else
	{
		// A missing or mismatched weight map means the low value, matching FPBDWeightMap
		for (int32 ParticleIndex = 0; ParticleIndex < NumParticles; ++ParticleIndex)
		{
			OutPerVertexStiffness[ParticleIndex] = WeightedValue[0];
		}
	}
}

void FDeformableClothConstraints::CreateStretchConstraints(
	const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
	const FTriangleMesh& TriangleMesh,
	const FClothingPatternData* PatternData,
	const TSharedPtr<const FManagedArrayCollection>& ManagedArrayCollection,
	Softs::FSolverReal MeshScale)
{
	if (Evolution)
	{
		if (GetUseGSRules(DeformableCollectionProperties))
		{
			const bool bHasPatternData = PatternData && PatternData->PatternPositions.Num();
			// Solver-level override forcing the corotated codimensional model onto the authored XPBD stretch stiffness (PBD stretch stays unsupported)
			const bool bForceCorotatedCodimensional = GetUseGSCorotatedCodimensionalStretch(DeformableCollectionProperties);
			if (Softs::FXPBDStretchBiasElementConstraints::IsEnabled(ConfigProperties))
			{
				if (bHasPatternData && !bForceCorotatedCodimensional)
				{
					// The stretch bias element is GS-ready via AddStretchBiasElementResidualAndHessian and reads its own properties; CreateGSRules wires it into the GS main constraint.
					XStretchBiasConstraints = MakeShared<Softs::FXPBDStretchBiasElementConstraints>(
						Evolution->GetSoftBodyParticlesRange(ParticleRangeId),
						TriangleMesh,
						PatternData->WeldedFaceVertexPatternPositions,
						WeightMaps,
						ConfigProperties,
						/*bTrimKinematicConstraints =*/ true);
				}
				else
				{
					// Without pattern data the stretch bias element cannot be built (and the override forces the conversion), so its authored warp stiffness drives a corotated codimensional constraint instead.
					const Softs::FSolverParticlesRange& Particles = Evolution->GetSoftBodyParticlesRange(ParticleRangeId);
					TArray<Softs::FSolverReal> PerVertexStiffness;
					ensure(Softs::FXPBDStretchBiasElementConstraints::GetAuthoredStretchStiffness(ConfigProperties, WeightMaps, Particles.GetRangeSize(), PerVertexStiffness));
					GSCorotatedCodimensionalConstraint = MakeShared<Softs::FGaussSeidelCorotatedTriangleConstraints>(
						Particles, TriangleMesh.GetSurfaceElements(),
						Softs::FGaussSeidelCorotatedTriangleConstraints::MakeElementStiffnessFromVertexStiffness(TriangleMesh.GetSurfaceElements(), PerVertexStiffness));
				}
			}
			else if (Softs::FXPBDEdgeSpringConstraints::IsEnabled(ConfigProperties))
			{
				if (bForceCorotatedCodimensional)
				{
					// Override: reinterpret the isotropic edge spring stiffness as the corotated codimensional membrane stiffness
					const Softs::FSolverParticlesRange& Particles = Evolution->GetSoftBodyParticlesRange(ParticleRangeId);
					TArray<Softs::FSolverReal> PerVertexStiffness;
					GetAuthoredEdgeSpringStiffness(ConfigProperties, WeightMaps, Particles.GetRangeSize(), PerVertexStiffness);
					GSCorotatedCodimensionalConstraint = MakeShared<Softs::FGaussSeidelCorotatedTriangleConstraints>(
						Particles, TriangleMesh.GetSurfaceElements(),
						Softs::FGaussSeidelCorotatedTriangleConstraints::MakeElementStiffnessFromVertexStiffness(TriangleMesh.GetSurfaceElements(), PerVertexStiffness));
				}
				else
				{
					// Edge springs keep their mass spring model under GS; the rows are harvested into the consolidated GS spring constraint by CreateGSSpringConstraints.
					XEdgeConstraints = MakeShared<Softs::FXPBDEdgeSpringConstraints>(
						Evolution->GetSoftBodyParticlesRange(ParticleRangeId),
						TriangleMesh.GetSurfaceElements(),
						WeightMaps,
						ConfigProperties);
				}
			}
			else if (Softs::FPBDEdgeSpringConstraints::IsEnabled(ConfigProperties))
			{
				WarnUnsupportedGSConstraint(TEXT("PBD Edge Spring"), TEXT("XPBD Edge Spring"));
			}

			// Mirrors the PBD path where the anisotropic springs are additive to the main stretch model; the rows are harvested by CreateGSSpringConstraints.
			// The corotated codimensional override replaces the whole authored stretch model, so the additive springs are skipped with it.
			if (!bForceCorotatedCodimensional && bHasPatternData && Softs::FXPBDAnisotropicSpringConstraints::IsEnabled(ConfigProperties))
			{
				TArray<FVector3f> PreResizedPositions;
				if (ManagedArrayCollection)
				{
					if (const TManagedArray<FVector3f>* PreResizedAttr =
						ManagedArrayCollection->FindAttributeTyped<FVector3f>(
							TEXT("PreResizedSimPosition3D"),
							TEXT("SimVertices3D")))
					{
						PreResizedPositions = PreResizedAttr->GetConstArray();
					}
				}
				XAnisoSpringConstraints = MakeShared<Softs::FXPBDAnisotropicSpringConstraints>(
					Evolution->GetSoftBodyParticlesRange(ParticleRangeId),
					TriangleMesh,
					PatternData->WeldedFaceVertexPatternPositions,
					WeightMaps,
					ConfigProperties,
					PreResizedPositions,
					MeshScale);
			}
			return;
		}

		if (PatternData && PatternData->PatternPositions.Num() && Softs::FXPBDStretchBiasElementConstraints::IsEnabled(ConfigProperties))
		{
			XStretchBiasConstraints = MakeShared<Softs::FXPBDStretchBiasElementConstraints>(
				Evolution->GetSoftBodyParticlesRange(ParticleRangeId),
				TriangleMesh,
				PatternData->WeldedFaceVertexPatternPositions,
				WeightMaps,
				ConfigProperties,
				/*bTrimKinematicConstraints =*/ true);
		}
		else if (Softs::FXPBDEdgeSpringConstraints::IsEnabled(ConfigProperties))
		{
			XEdgeConstraints = MakeShared<Softs::FXPBDEdgeSpringConstraints>(
				Evolution->GetSoftBodyParticlesRange(ParticleRangeId),
				TriangleMesh.GetSurfaceElements(),
				WeightMaps,
				ConfigProperties);
		}
		else if (Softs::FPBDEdgeSpringConstraints::IsEnabled(ConfigProperties))
		{
			if (PatternData && PatternData->PatternPositions.Num())
			{
				EdgeConstraints = MakeShared<Softs::FPBDEdgeSpringConstraints>(
					Evolution->GetSoftBodyParticlesRange(ParticleRangeId),
					TriangleMesh,
					PatternData->WeldedFaceVertexPatternPositions,
					WeightMaps,
					ConfigProperties,
					/*bTrimKinematicConstraints =*/ true);

			}
			else
			{
				EdgeConstraints = MakeShared<Softs::FPBDEdgeSpringConstraints>(
					Evolution->GetSoftBodyParticlesRange(ParticleRangeId),
					TriangleMesh.GetSurfaceElements(),
					WeightMaps,
					ConfigProperties,
					/*bTrimKinematicConstraints =*/ true);
			}
		}
		if (PatternData && PatternData->PatternPositions.Num() && Softs::FXPBDAnisotropicSpringConstraints::IsEnabled(ConfigProperties))
		{
			TArray<FVector3f> PreResizedPositions;
			if (ManagedArrayCollection)
			{
				if (const TManagedArray<FVector3f>* PreResizedAttr =
					ManagedArrayCollection->FindAttributeTyped<FVector3f>(
						TEXT("PreResizedSimPosition3D"),
						TEXT("SimVertices3D")))
				{
					PreResizedPositions = PreResizedAttr->GetConstArray();
				}
			}
			XAnisoSpringConstraints = MakeShared<Softs::FXPBDAnisotropicSpringConstraints>(
				Evolution->GetSoftBodyParticlesRange(ParticleRangeId),
				TriangleMesh,
				PatternData->WeldedFaceVertexPatternPositions,
				WeightMaps,
				ConfigProperties,
				PreResizedPositions,
				MeshScale);
		}
	}
}

void FDeformableClothConstraints::CreateCollisionConstraint(
	const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	Softs::FSolverReal MeshScale,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
	const TArray<const FClothComplexColliders*>& ComplexColliders)
{
	if (Evolution)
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

		SkinnedTriangleCollisionsConstraint = MakeShared<Softs::FPBDSkinnedTriangleMeshCollisionConstraints>(
			NumParticles,
			WeightMaps,
			ConfigProperties
		);

		for (const FClothComplexColliders* Colliders : ComplexColliders)
		{
			if (Colliders)
			{
				const int32 NumMeshes = Colliders->GetNumSkinnedTriangleMeshes();
				for (int32 MeshIndex = 0; MeshIndex < NumMeshes; ++MeshIndex)
				{
					SkinnedTriangleCollisionsConstraint->AddSkinnedTriangleMesh(
						Softs::FParticleRangeIndex(Colliders->GetCollisionRangeId(), Colliders->GetSkinnedTriangleMeshIndex(MeshIndex)),
						FSkinnedTriangleMeshPtr(Colliders->GetSkinnedTriangleMesh(MeshIndex)),
						Colliders->GetSkinnedTriangleMeshVelocities(MeshIndex));
				}
			}
		}
	}
}

void FDeformableClothConstraints::CreateGSSpringConstraints()
{
	check(Evolution);

	// Each constraint emits its own topology and stiffness as generic rows, so no spring-type knowledge lives here.
	TArray<Softs::Spring::FWeightedSpringRow> Rows;
	if (XEdgeConstraints)
	{
		XEdgeConstraints->AppendWeightedSpringRows(Rows);
	}
	if (XAnisoSpringConstraints)
	{
		XAnisoSpringConstraints->AppendWeightedSpringRows(Rows);
	}
	if (XBendingConstraints)
	{
		XBendingConstraints->AppendWeightedSpringRows(Rows);
	}
	if (XAreaConstraints)
	{
		XAreaConstraints->AppendWeightedSpringRows(Rows);
	}
	// The vertex-face repulsion constraint stays a mixed PBD rule under GS.
	for (const TSharedPtr<Softs::FXPBDVertexConstraints>& ClothVertexSpringConstraint : ClothVertexSpringConstraints)
	{
		if (ClothVertexSpringConstraint)
		{
			ClothVertexSpringConstraint->AppendWeightedSpringRows(Rows);
		}
	}
	for (const TSharedPtr<Softs::FXPBDVertexFaceConstraints>& ClothVertexFaceSpringConstraint : ClothVertexFaceSpringConstraints)
	{
		if (ClothVertexFaceSpringConstraint)
		{
			ClothVertexFaceSpringConstraint->AppendWeightedSpringRows(Rows);
		}
	}
	for (const TSharedPtr<Softs::FXPBDFaceConstraints>& ClothFaceSpringConstraint : ClothFaceSpringConstraints)
	{
		if (ClothFaceSpringConstraint)
		{
			ClothFaceSpringConstraint->AppendWeightedSpringRows(Rows);
		}
	}

	if (Rows.Num())
	{
		GSSpringConstraints = MakeShared<Softs::FGaussSeidelSpringConstraints>(Rows);
		GSSpringConstraints->ComputeInitialWCData(Evolution->GetSoftBodyParticlesRange(ParticleRangeId));
	}
}

void FDeformableClothConstraints::RegisterForceRules()
{
	if (ExternalForces)
	{
		AddExternalForceRule_Apply(ExternalForces.Get());
	}
	if (VelocityAndPressureField)
	{
		AddExternalForceRule_Apply(VelocityAndPressureField.Get());
	}

	if (PerSolverField)
	{
		AddExternalForceRule(
			[this](Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(PerSolverField);
			const TArray<FVector>& LinearVelocities = PerSolverField->GetOutputResults(EFieldCommandOutputType::LinearVelocity);
			const TArray<FVector>& LinearForces = PerSolverField->GetOutputResults(EFieldCommandOutputType::LinearForce);
			const FVector* const LinearVelocitiesView = LinearVelocities.IsEmpty() ? nullptr :
				Particles.GetConstArrayView(LinearVelocities).GetData();
			const FVector* const LinearForcesView = LinearForces.IsEmpty() ? nullptr :
				Particles.GetConstArrayView(LinearForces).GetData();
			if (!LinearVelocitiesView && !LinearForcesView)
			{
				return;
			}

			Softs::FSolverVec3* const Acceleration = Particles.GetAcceleration().GetData();
			const Softs::FSolverReal* const InvM = Particles.GetInvM().GetData();
			for (int32 Index = 0; Index < Particles.GetRangeSize(); ++Index)
			{
				if (InvM[Index] != (Softs::FSolverReal)0.)
				{
					if (LinearForcesView)
					{
						Acceleration[Index] += Softs::FSolverVec3(LinearForcesView[Index]) * InvM[Index];
					}
					if (LinearVelocitiesView)
					{
						Acceleration[Index] += Softs::FSolverVec3(LinearVelocitiesView[Index]) / Dt;
					}
				}
			}
		});
	}
}

void FDeformableClothConstraints::RegisterMaxDistanceRule()
{
	if (MaximumDistanceConstraints)
	{
		constexpr bool bPostCollisions = false;
		AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(MaximumDistanceConstraints.Get());
	}
}

void FDeformableClothConstraints::RegisterBackstopRule()
{
	if (BackstopConstraints)
	{
		constexpr bool bPostCollisions = false;
		AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(BackstopConstraints.Get());
	}
}

void FDeformableClothConstraints::RegisterCollisionRules()
{
	if (CollisionConstraint)
	{
		AddPerIterationCollisionPBDConstraintRule(
			[this](Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt, const TArray<Softs::FSolverCollisionParticlesRange>& CollisionParticles)
			{
				ApplyCollisionConstraint(Particles, Dt, CollisionParticles);
			});
	}
}

void FDeformableClothConstraints::RegisterSelfCollisionRules()
{
	if (SkinnedTriangleCollisionsConstraint)
	{
		AddPostInitialGuessParallelInitRule(
			[this](const Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt, const Softs::ESolverMode SolverMode)
			{
				if (bSkipSelfCollisionInit && SkinnedTriangleCollisionsConstraint->GetUseSelfCollisionSubstepsForSkinnedTriangleMeshes())
				{
					return;
				}
				SkinnedTriangleCollisionsConstraint->Init(Particles, Dt);
			});
		constexpr bool bPostCollisions = true;
		AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(SkinnedTriangleCollisionsConstraint.Get());
	}

	if (SelfCollisionInit && SelfCollisionConstraints)
	{
		AddPostInitialGuessParallelInitRule(
		[this](const Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt, const Softs::ESolverMode SolverMode)
		{
			if (bSkipSelfCollisionInit)
			{
				return;
			}
			SelfCollisionInit->Init(Particles, SelfCollisionConstraints->GetThicknessWeighted());
			SelfCollisionConstraints->Init(Particles, Dt, SelfCollisionInit->GetCollidableSubMesh(), SelfCollisionInit->GetDynamicSpatialHash(), SelfCollisionInit->GetKinematicColliderSpatialHash(), SelfCollisionInit->GetVertexGIAColors(), SelfCollisionInit->GetTriangleGIAColors());
		});

		constexpr bool bPostCollisions = true;
		AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(SelfCollisionConstraints.Get());
	}

	for (const TSharedPtr<Softs::FPBDVertexFaceRepulsionConstraints>& RepulsionConstraint : RepulsionConstraints)
	{
		if (RepulsionConstraint)
		{
			constexpr bool bPostCollisions = true;
			AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(RepulsionConstraint.Get());
		}
	}

	if (SelfCollisionSphereConstraints)
	{
		AddPostInitialGuessParallelInitRule(
			[this](const Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt, const Softs::ESolverMode SolverMode)
		{
			if (bSkipSelfCollisionInit)
			{
				return;
			}
			SelfCollisionSphereConstraints->Init(Particles);
		});

		constexpr bool bPostCollisions = true;
		AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(SelfCollisionSphereConstraints.Get());
	}

	if (SelfCollisionInit && SelfIntersectionConstraints)
	{
		AddPreSubstepConstraintRule(
			[this](Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt, const Softs::ESolverMode SolverMode)
		{
			if (bSkipSelfCollisionInit)
			{
				return;
			}
			SelfIntersectionConstraints->Apply(Particles, SelfCollisionInit->GetContourMinimizationIntersections(), Dt);
		});

		AddPostSubstepConstraintRule(
			[this](Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt, const Softs::ESolverMode SolverMode)
		{
			if (bSkipSelfCollisionInit)
			{
				return;
			}
			const int32 NumContourIterations = SelfCollisionInit->GetNumContourMinimizationPostSteps();
			for (int32 Iter = 0; Iter < NumContourIterations; ++Iter)
			{
				SelfCollisionInit->PostStepInit(Particles);
				SelfIntersectionConstraints->Apply(Particles, SelfCollisionInit->GetPostStepContourMinimizationIntersections(), Dt);
			}
		});
	}
}

void FDeformableClothConstraints::RegisterLongRangeRule()
{
	if (LongRangeConstraints)
	{
		AddPreSubstepConstraintRule(
			[this](Softs::FSolverParticlesRange& Particles, const Softs::FSolverReal Dt, const Softs::ESolverMode SolverMode)
		{
			if ((SolverMode & Softs::ESolverMode::PBD) != Softs::ESolverMode::None)
			{
				// Only doing one iteration.
				constexpr int32 NumLRAIterations = 1;
				LongRangeConstraints->ApplyProperties(Dt, NumLRAIterations);
				LongRangeConstraints->Apply(Particles, Dt);  // Run the LRA constraint only once per timestep
			}
		});
	}
}

void FDeformableClothConstraints::CreatePBDRules()
{
	RegisterForceRules();

	if (XStretchBiasConstraints)
	{
		constexpr bool bInitParticles = false;
		AddXPBDParallelInitRule<bInitParticles>(XStretchBiasConstraints.Get());
		constexpr bool bPostCollisions = false;
		AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(XStretchBiasConstraints.Get());
	}
	if (XEdgeConstraints)
	{
		constexpr bool bInitParticles = false;
		AddXPBDParallelInitRule<bInitParticles>(XEdgeConstraints.Get());
		constexpr bool bPostCollisions = false;
		AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(XEdgeConstraints.Get());
	}
	if (EdgeConstraints)
	{
		AddPBDParallelInitRule(EdgeConstraints.Get());
		constexpr bool bPostCollisions = false;
		AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(EdgeConstraints.Get());
	}
	if (XAnisoSpringConstraints)
	{
		constexpr bool bInitParticles = false;
		AddXPBDParallelInitRule<bInitParticles>(XAnisoSpringConstraints.Get());
		constexpr bool bPostCollisions = false;
		AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(&XAnisoSpringConstraints->GetEdgeConstraints());
	}

	if (XBendingConstraints)
	{
		constexpr bool bInitParticles = false;
		AddXPBDParallelInitRule<bInitParticles>(XBendingConstraints.Get());
		constexpr bool bPostCollisions = false;
		AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(XBendingConstraints.Get());
	}
	if (BendingConstraints)
	{
		AddPBDParallelInitRule(BendingConstraints.Get());
		constexpr bool bPostCollisions = false;
		AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(BendingConstraints.Get());
	}
	if (BendingElementConstraints)
	{
		// These are PBD, not XPBD constraints, but the difference is that XPBD constraints have an Init method and PBD (usually) do not.
		// BendingElementConstraints do have an Init function, so this will add a call to that.
		// TODO: clean up the names of these methods to be more explicit.
		constexpr bool bInitParticles = true;
		AddXPBDParallelInitRule<bInitParticles>(BendingElementConstraints.Get());
		constexpr bool bPostCollisions = false;
		AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(BendingElementConstraints.Get());
	}
	if (XBendingElementConstraints)
	{
		constexpr bool bInitParticles = true;
		AddXPBDParallelInitRule<bInitParticles>(XBendingElementConstraints.Get());
		constexpr bool bPostCollisions = false;
		AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(XBendingElementConstraints.Get());
	}
	if (XAnisoBendingElementConstraints)
	{
		constexpr bool bInitParticles = true;
		AddXPBDParallelInitRule<bInitParticles>(XAnisoBendingElementConstraints.Get());
		constexpr bool bPostCollisions = false;
		AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(XAnisoBendingElementConstraints.Get());
	}
	if (XAreaConstraints)
	{
		constexpr bool bInitParticles = false;
		AddXPBDParallelInitRule<bInitParticles>(XAreaConstraints.Get());
		constexpr bool bPostCollisions = false;
		AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(XAreaConstraints.Get());
	}
	if (AreaConstraints)
	{
		AddPBDParallelInitRule(AreaConstraints.Get());
		constexpr bool bPostCollisions = false;
		AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(AreaConstraints.Get());
	}
	if (XAnisoSpringConstraints)
	{
		constexpr bool bPostCollisions = false;
		AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(&XAnisoSpringConstraints->GetAxialConstraints());
	}
	RegisterMaxDistanceRule();
	RegisterBackstopRule();
	if (AnimDriveConstraints)
	{
		AddPBDParallelInitRule(AnimDriveConstraints.Get());
		constexpr bool bPostCollisions = false;
		AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(AnimDriveConstraints.Get());
	}
	for (const TSharedPtr<Softs::FXPBDVertexConstraints>& ClothVertexSpringConstraint : ClothVertexSpringConstraints)
	{
		if (ClothVertexSpringConstraint)
		{
			constexpr bool bInitParticles = false;
			AddXPBDParallelInitRule<bInitParticles>(ClothVertexSpringConstraint.Get());
			constexpr bool bPostCollisions = false;
			AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(ClothVertexSpringConstraint.Get());
		}
	}
	for (const TSharedPtr<Softs::FXPBDVertexFaceConstraints>& ClothVertexFaceSpringConstraint : ClothVertexFaceSpringConstraints)
	{
		if (ClothVertexFaceSpringConstraint)
		{
			constexpr bool bInitParticles = false;
			AddXPBDParallelInitRule<bInitParticles>(ClothVertexFaceSpringConstraint.Get());
			constexpr bool bPostCollisions = false;
			AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(ClothVertexFaceSpringConstraint.Get());
		}
	}
	for (const TSharedPtr<Softs::FXPBDFaceConstraints>& ClothFaceSpringConstraint : ClothFaceSpringConstraints)
	{
		if (ClothFaceSpringConstraint)
		{
			constexpr bool bInitParticles = false;
			AddXPBDParallelInitRule<bInitParticles>(ClothFaceSpringConstraint.Get());
			constexpr bool bPostCollisions = false;
			AddPerIterationPBDConstraintRule_Apply<bPostCollisions>(ClothFaceSpringConstraint.Get());
		}
	}

	RegisterCollisionRules();
	RegisterSelfCollisionRules();
	RegisterLongRangeRule();
}

void FDeformableClothConstraints::UpdateFromSolver(const FSolverVec3& SolverGravity, bool bPerClothGravityOverrideEnabled,
	const FSolverVec3& FictitiousAngularVelocity, const FSolverVec3& ReferenceSpaceLocation,
	const FSolverVec3& InSolverWindVelocity, const FSolverReal LegacyWindAdaptation)
{
	FDeformableSoftBodyConstraints::UpdateFromSolver(SolverGravity, bPerClothGravityOverrideEnabled,
		FictitiousAngularVelocity, ReferenceSpaceLocation, InSolverWindVelocity, LegacyWindAdaptation);

	// Cache the solver wind for this frame's velocity/pressure field update.
	SolverWindVelocity = InSolverWindVelocity;
}

void FDeformableClothConstraints::Update(
	const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps,
	const TMap<FString, const TSet<int32>*>& VertexSets,
	const TMap<FString, const TSet<int32>*>& FaceSets,
	const TMap<FString, TConstArrayView<int32>>& FaceIntMaps,
	Softs::FSolverReal MeshScale,
	const TMap<FName, FClothingAccessoryMeshData>& AccessoryMeshes,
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
	UpdateConstraintSet(ConfigProperties, WeightMaps, VertexSets, FaceSets, FaceIntMaps, MeshScale, MaxDistancesScale, LocalSpaceRotation, ReferenceSpaceRotation, bUsePointBasedWindModel, *AnimationPositions, *AnimationNormals, &AccessoryMeshes);
	if (CollisionConstraint)
	{
		static IConsoleVariable* const WriteCCDContacts = IConsoleManager::Get().FindConsoleVariable(TEXT("p.Chaos.PBDEvolution.WriteCCDContacts"));
		const bool bWriteCCDContacts = WriteCCDContacts ? WriteCCDContacts->GetBool() : false;
		CollisionConstraint->SetProperties(ConfigProperties, WeightMaps);
		CollisionConstraint->SetWriteDebugContacts(bWriteCCDContacts);
	}
}

#if CHAOS_DEBUG_DRAW
void FDeformableClothConstraints::DebugDraw(EDeformableDebugDraw DebugDrawType, const Softs::FSolverParticlesRange& Particles, const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	const auto GetBackstopMeshView = [this, &Particles](const TArray<Softs::FSolverVec3>& MeshArray)
	{
		return bBackstopMeshUseGlobalIndexation ? Particles.GetConstArrayView(MeshArray) : TConstArrayView<Softs::FSolverVec3>(MeshArray);
	};
	switch (DebugDrawType)
	{
	case EDeformableDebugDraw::EdgeConstraints:
		if (EdgeConstraints)
		{
			EdgeConstraints->DebugDraw(Particles, Handle, Params);
		}
		if (XEdgeConstraints)
		{
			XEdgeConstraints->DebugDraw(Particles, Handle, Params);
		}
		if (XStretchBiasConstraints)
		{
			XStretchBiasConstraints->DebugDraw(Particles, Handle, Params);
		}
		if (XAnisoSpringConstraints)
		{
			XAnisoSpringConstraints->DebugDraw(Particles, Handle, Params);
		}
		break;

	case EDeformableDebugDraw::BendingConstraints:
		if (BendingConstraints)
		{
			BendingConstraints->DebugDraw(Particles, Handle, Params);
		}
		if (XBendingConstraints)
		{
			XBendingConstraints->DebugDraw(Particles, Handle, Params);
		}
		if (BendingElementConstraints)
		{
			BendingElementConstraints->DebugDraw(Particles, Handle, Params);
		}
		if (XBendingElementConstraints)
		{
			XBendingElementConstraints->DebugDraw(Particles, Handle, Params);
		}
		if (XAnisoBendingElementConstraints)
		{
			XAnisoBendingElementConstraints->DebugDraw(Particles, Handle, Params);
		}
		break;

	case EDeformableDebugDraw::LongRangeConstraints:
		if (LongRangeConstraints)
		{
			LongRangeConstraints->DebugDraw(Particles, Handle, Params);
		}
		break;

	case EDeformableDebugDraw::Backstops:
		if (BackstopConstraints && BackstopMeshPositions && BackstopMeshNormals)
		{
			BackstopConstraints->DebugDrawBackstops(
				GetBackstopMeshView(*BackstopMeshPositions), GetBackstopMeshView(*BackstopMeshNormals), Particles.XArray(),
				Handle, Params, Particles.GetInvM());
		}
		break;

	case EDeformableDebugDraw::BackstopDistances:
		if (BackstopConstraints && BackstopMeshPositions && BackstopMeshNormals)
		{
			BackstopConstraints->DebugDrawDistances(
				GetBackstopMeshView(*BackstopMeshPositions), GetBackstopMeshView(*BackstopMeshNormals),
				Handle, Params, Particles.GetInvM());
		}
		break;

	case EDeformableDebugDraw::MaxDistances:
		if (MaximumDistanceConstraints && AnimationPositions && AnimationNormals)
		{
			MaximumDistanceConstraints->DebugDrawMaxDistances(
				Particles.GetConstArrayView(*AnimationPositions), Particles.GetConstArrayView(*AnimationNormals), Particles.GetInvM(),
				Handle, Params);
		}
		break;

	case EDeformableDebugDraw::AnimDrive:
		if (AnimDriveConstraints && AnimationPositions)
		{
			AnimDriveConstraints->DebugDraw(Particles, Particles.GetConstArrayView(*AnimationPositions), Handle, Params);
		}
		break;

	case EDeformableDebugDraw::Wind:
		if (VelocityAndPressureField)
		{
			VelocityAndPressureField->DebugDraw(Particles.XArray(), Particles.GetV(), Particles.GetInvM(), (Softs::FSolverReal)Params.AerodynamicsLengthScale, Handle, Params);
		}
		break;

	case EDeformableDebugDraw::FictitiousAngularForces:
		if (ExternalForces)
		{
			ExternalForces->DebugDrawFictitiousAngularForces(Particles, Handle, Params);
		}
		break;

	case EDeformableDebugDraw::ClothClothConstraints:
		for (const TSharedPtr<Softs::FXPBDVertexConstraints>& ClothVertexSpringConstraint : ClothVertexSpringConstraints)
		{
			if (ClothVertexSpringConstraint)
			{
				ClothVertexSpringConstraint->DebugDraw(Particles, Handle, Params);
			}
		}
		for (const TSharedPtr<Softs::FXPBDVertexFaceConstraints>& ClothVertexFaceSpringConstraint : ClothVertexFaceSpringConstraints)
		{
			if (ClothVertexFaceSpringConstraint)
			{
				ClothVertexFaceSpringConstraint->DebugDraw(Particles, Handle, Params);
			}
		}
		for (const TSharedPtr<Softs::FXPBDFaceConstraints>& ClothFaceSpringConstraint : ClothFaceSpringConstraints)
		{
			if (ClothFaceSpringConstraint)
			{
				ClothFaceSpringConstraint->DebugDraw(Particles, Handle, Params);
			}
		}
		for (const TSharedPtr<Softs::FPBDVertexFaceRepulsionConstraints>& RepulsionConstraint : RepulsionConstraints)
		{
			if (RepulsionConstraint)
			{
				RepulsionConstraint->DebugDraw(Particles, Handle, Params);
			}
		}
		break;

	case EDeformableDebugDraw::ClothCollisionThickness:
		if (CollisionConstraint)
		{
			CollisionConstraint->DebugDrawClothCollisionThickness(Particles, Handle, Params);
		}
		break;

	case EDeformableDebugDraw::InnerCollisionThickness:
		if (CollisionConstraint)
		{
			CollisionConstraint->DebugDrawInnerCollisionThickness(Particles, Handle, Params);
		}
		break;

	case EDeformableDebugDraw::KinematicColliderShaded:
		if (SelfCollisionInit)
		{
			FDeformableDebugDrawMesh Mesh;
			SelfCollisionInit->AppendKinematicColliderShaded(Particles, Mesh, Params);
			if (Mesh.GetMaxTriangleIndex() > 0)
			{
				Mesh.DrawTo(Handle);
			}
		}
		break;

	case EDeformableDebugDraw::KinematicColliderWired:
		if (SelfCollisionInit)
		{
			Draw.SetColor(FLinearColor(FColor::Silver));
			SelfCollisionInit->DebugDrawKinematicColliderWired(Particles, Handle, Params);
		}
		break;

	case EDeformableDebugDraw::SelfCollision:
		if (SelfCollisionConstraints)
		{
			SelfCollisionConstraints->DebugDraw(Particles, Handle, Params);
		}
		if (SelfCollisionSphereConstraints)
		{
			SelfCollisionSphereConstraints->DebugDraw(Particles, Handle, Params);
		}
		break;

	case EDeformableDebugDraw::SelfIntersection:
		if (SelfCollisionInit)
		{
			SelfCollisionInit->DebugDrawSelfIntersection(Particles, Handle, Params);
		}
		break;

	case EDeformableDebugDraw::SelfCollisionThickness:
		if (SelfCollisionConstraints)
		{
			SelfCollisionConstraints->DebugDrawThickness(Particles, Handle, Params);
		}
		break;

	case EDeformableDebugDraw::ExtremeDeformation:
		if (ExtremeDeformationConstraints)
		{
			ExtremeDeformationConstraints->DebugDraw(Particles, Handle, Params);
		}
		break;

	default:
		break;
	}
}
#endif // CHAOS_DEBUG_DRAW

}  // End namespace Chaos