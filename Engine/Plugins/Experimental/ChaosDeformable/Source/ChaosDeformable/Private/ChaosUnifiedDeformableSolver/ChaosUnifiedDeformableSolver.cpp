// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"

#if CHAOS_DEBUG_DRAW
#include "Chaos/ChaosDebugDrawInterface.h"
#include "Chaos/Deformable/DeformableDebugDraw.h"
#endif
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationConfig.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationBase.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableClothConstraints.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableFleshConstraints.h"
#include "ChaosCloth/ChaosClothComplexColliders.h"
#include "ChaosCloth/ChaosClothingSimulationSolver.h"
#include "ChaosCloth/ChaosClothingSolverUtils.h"
#include "Chaos/Deformable/ChaosDeformableSolverTypes.h"

#include "ChaosLog.h"
#include "Chaos/BoundingVolumeHierarchy.h"
#include "Chaos/DebugDrawQueue.h"
#include "Chaos/Tetrahedron.h"
#include "Chaos/TriangleMesh.h"
#include "Chaos/PBDAltitudeSpringConstraints.h"
#include "Chaos/PBDBendingConstraints.h"
#include "Chaos/PBDSpringConstraints.h"
#include "Chaos/PBDVolumeConstraint.h"
#include "Chaos/PBDSpringConstraints.h"
#include "Chaos/PBDTriangleMeshCollisions.h"
#include "Chaos/PBDParticles.h"
#include "Chaos/PBDSoftsSolverParticles.h"
#include "Chaos/PBDTetConstraints.h"
#include "Chaos/PerParticleGravity.h"
#include "Chaos/XPBDCorotatedConstraints.h"
#include "Chaos/XPBDVolumeConstraints.h"
#include "Chaos/XPBDCorotatedFiberConstraints.h"
#include "Chaos/Plane.h"
#include "Chaos/Utilities.h"
#include "Chaos/PBDEvolution.h"
#include "Containers/ContainersFwd.h"
#include "Containers/StringConv.h"
#include "Containers/Set.h"
#include "CoreMinimal.h"
#include "GeometryCollection/Facades/CollectionKinematicBindingFacade.h"
#include "GeometryCollection/Facades/CollectionVertexBoneWeightsFacade.h"
#include "GeometryCollection/Facades/CollectionPositionTargetFacade.h"
#include "GeometryCollection/Facades/CollectionCollisionFacade.h"
#include "GeometryCollection/Facades/CollectionConstraintOverrideFacade.h"
#include "GeometryCollection/Facades/CollectionMeshFacade.h"
#include "GeometryCollection/Facades/CollectionMuscleActivationFacade.h"
#include "GeometryCollection/Facades/CollectionTetrahedralFacade.h"
#include "GeometryCollection/Facades/CollectionVolumeConstraintFacade.h"
#include "HAL/IConsoleManager.h"

#define PERF_SCOPE(X) SCOPE_CYCLE_COUNTER(X); TRACE_CPUPROFILER_EVENT_SCOPE(X);
DECLARE_CYCLE_STAT(TEXT("Chaos.Deformable.Solver.Destructor"), STAT_ChaosUnifiedDeformableSolver_Destructor, STATGROUP_Chaos);
DECLARE_CYCLE_STAT(TEXT("Chaos.Deformable.Solver.Simulate"), STAT_ChaosUnifiedDeformableSolver_Simulate, STATGROUP_Chaos);
DECLARE_CYCLE_STAT(TEXT("Chaos.Deformable.Solver.Reset"), STAT_ChaosUnifiedDeformableSolver_Reset, STATGROUP_Chaos);
DECLARE_CYCLE_STAT(TEXT("Chaos.Deformable.Solver.Update"), STAT_ChaosUnifiedDeformableSolver_Update, STATGROUP_Chaos);


DEFINE_LOG_CATEGORY_STATIC(LogChaosUnifiedDeformableSolver, Log, All);
namespace Chaos::Softs
{
	static bool bDeformableSolverDisableTimeDependentNumIterations = false;
	FAutoConsoleVariableRef CVarDeformableSolverDisableTimeDependentNumIterations(TEXT("p.Chaos.Deformable.DisableTimeDependentNumIterations"), bDeformableSolverDisableTimeDependentNumIterations, TEXT("Make the number of iterations independent from the time step."));

	namespace UnifiedDeformableSolverPrivate
	{
		constexpr int32 MinParallelBatchSize = 0;  // Particle loops always run in parallel
	}

	namespace DeformableSimulationSolverDefault
	{
		static const FSolverVec3 Gravity((FSolverReal)0., (FSolverReal)0., (FSolverReal)-980.665);  // cm/s^2
		static const FSolverVec3 WindVelocity((FSolverReal)0.);
		static const int32 NumIterations = 1;
		static const int32 MaxNumIterations = 10;
		static const int32 NumSubsteps = 1;
		static const FRealSingle DynamicSubstepDeltaTime = 0.f;
		static const bool bEnableNumSelfCollisionSubsteps = false;
		static const int32 NumSelfCollisionSubsteps = 1;
		static const bool bUseFloor = false;
	}

	namespace DeformableSimulationSolverConstant
	{
		static const FRealSingle WorldScale = 100.f;  // World is in cm, but values like wind speed and density are in SI unit and relates to m.
		static const Softs::FSolverReal StartDeltaTime = (Softs::FSolverReal)(1. / 30.);  // Initialize filtered timestep at 30fps
	}

	FUnifiedDeformableSolver::FUnifiedDeformableSolver(FDeformableSimulationConfig* InConfig)
		: Evolution(nullptr)
		, bEnableSolver(true)
		, Time(0.)
		, DeltaTime(DeformableSimulationSolverConstant::StartDeltaTime)
		, Gravity(DeformableSimulationSolverDefault::Gravity)
		, WindVelocity(DeformableSimulationSolverDefault::WindVelocity)
		, LegacyWindAdaption(0.f)
		, bIsDeformableGravityOverrideEnabled(false)
		, DeformableCrossAssetConstraints(MakeShared<FDeformableCrossAssetConstraints>())
		, DeformableCrossAssetSpringConstraintCreator(MakeShared<FCrossAssetDynamicSpringConstraintCreator>())
		, OldLocalSpaceLocation(0.)
		, LocalSpaceLocation(0.)
		, LocalSpaceRotation(FRotation3::Identity)
		, VelocityScale(1.)
	{
		SetConfig(InConfig); // This will generate a local default config if nullptr so we have something to use if there are no deformable assets.

		Evolution.Reset(
			new FDeformableEvolution(
				Config->GetProperties(SolverLOD)
			)
		);

		// Add simulation groups arrays
		Evolution->AddGroupArray(&PreSimulationTransforms);
		Evolution->AddGroupArray(&FictitiousAngularVelocities);
		Evolution->AddGroupArray(&ReferenceSpaceLocations);
		Evolution->AddGroupArray(&AppliedReferenceSpaceVelocities);
		Evolution->AddGroupArray(&AppliedRotationBoneVelocities);
		Evolution->AddGroupArray(&AppliedReferenceSpaceAngularVelocities);
		Evolution->AddGroupArray(&OriginalReferenceSpaceVelocities);
		Evolution->AddGroupArray(&OriginalReferenceSpaceAngularVelocities);

		Evolution->AddCollisionParticleArray(&CollisionBoneIndices);
		Evolution->AddCollisionParticleArray(&CollisionBaseTransforms);
		Evolution->AddCollisionParticleArray(&OldCollisionTransforms);
		Evolution->AddCollisionParticleArray(&CollisionTransforms);
		Evolution->AddCollisionParticleArray(&Collided);
		Evolution->AddCollisionParticleArray(&LastSubframeCollisionTransformsCCD);

		Evolution->SetKinematicUpdateFunction(
			[this](int32 SoftBodyId, const FSolverReal Dt, const FSolverReal LocalTime)
			{
				FPAndInvM* const PAndInvM = Evolution->GetSoftBodyParticlesRange(SoftBodyId).GetPAndInvM().GetData();
				FSolverVec3* const V = Evolution->GetSoftBodyParticlesRange(SoftBodyId).GetV().GetData();
				const FSolverVec3* const InterpPos = Evolution->GetSoftBodyInterpolatedAnimationPositions(SoftBodyId).GetData();
				const FSolverVec3* const AnimV = Evolution->GetSoftBodyAnimationVelocities(SoftBodyId).GetData();
				for (int32 Index = 0; Index < Evolution->GetSoftBodyParticleNum(SoftBodyId); ++Index)
				{
					if (PAndInvM[Index].InvM == (FSolverReal)0.)
					{
						PAndInvM[Index].P = InterpPos[Index];  // X is the step initial condition, here it's P that needs to be updated so that constraints works with the correct step target

						// This could be set per frame since we currently use linear interpolation, but it's cleaner to set here.
						V[Index] = AnimV[Index];
					}
				}
			});

		Evolution->SetCollisionKinematicUpdateFunction(
			[this](FSolverCollisionParticlesRange& ParticlesInput, const FSolverReal Dt, const FSolverReal LocalTime)
			{
				checkSlow(Dt > SMALL_NUMBER && DeltaTime > SMALL_NUMBER);
				const FSolverReal Alpha = (LocalTime - Time) / DeltaTime;
				const FSolverRigidTransform3* const CollisionTransformsLocal = ParticlesInput.GetConstArrayView(CollisionTransforms).GetData();
				const FSolverRigidTransform3* const OldCollisionTransformsLocal = ParticlesInput.GetConstArrayView(OldCollisionTransforms).GetData();
				FSolverRigidTransform3* const LastSubframeCollisionTransformsCCDLocal = ParticlesInput.GetArrayView(LastSubframeCollisionTransformsCCD).GetData();
				FSolverVec3* const X = ParticlesInput.XArray().GetData();
				FSolverVec3* const V = ParticlesInput.GetV().GetData();
				FSolverVec3* const W = ParticlesInput.GetW().GetData();
				FSolverRotation3* const R = ParticlesInput.GetR().GetData();

				for (int32 Index = 0; Index < ParticlesInput.GetRangeSize(); ++Index)
				{
					LastSubframeCollisionTransformsCCDLocal[Index] = FSolverRigidTransform3(X[Index], R[Index]);
					const FSolverVec3 NewX =
						Alpha * CollisionTransformsLocal[Index].GetTranslation() + ((FSolverReal)1. - Alpha) * OldCollisionTransformsLocal[Index].GetTranslation();
					V[Index] = (NewX - X[Index]) / Dt;
					X[Index] = NewX;
					const FSolverRotation3 NewR = FSolverRotation3::Slerp(OldCollisionTransformsLocal[Index].GetRotation(), CollisionTransformsLocal[Index].GetRotation(), Alpha);
					const FSolverRotation3 Delta = NewR * R[Index].Inverse();
					const FSolverReal Angle = Delta.GetAngle();
					const FSolverVec3 Axis = Delta.GetRotationAxis();
					W[Index] = (FSolverVec3)Axis * Angle / Dt;
					R[Index] = NewR;
				}

				const int32 CollisionRangeId = ParticlesInput.GetRangeId();
				if (FClothComplexColliders* const Colliders = GetComplexColliders(CollisionRangeId))
				{
					Colliders->KinematicUpdate(ParticlesInput, Dt, Alpha);
				}
			});
	}

	FUnifiedDeformableSolver::~FUnifiedDeformableSolver()
	{
		PERF_SCOPE(STAT_ChaosUnifiedDeformableSolver_Destructor);

		EventTeardown.Broadcast();
	}


	void FUnifiedDeformableSolver::Reset()
	{
		PERF_SCOPE(STAT_ChaosUnifiedDeformableSolver_Reset);

		Evolution->Reset();
		SoftBodyConstraintsMap.Reset();
		// The cross-asset constraints reference the soft bodies, the kept sources rebuild them once the deformables are added again
		DeformableCrossAssetConstraints = MakeShared<FDeformableCrossAssetConstraints>();
		DeformableCrossAssetSpringConstraintCreator = MakeShared<FCrossAssetDynamicSpringConstraintCreator>();
		ComplexColliders.Reset();
		FloorCollisionRangeIds.Reset();

		Frame = 0;
		Time = 0.f;
		Iteration = 0;
	}

	void FUnifiedDeformableSolver::Simulate(FSolverReal InDeltaTime)
	{
		PERF_SCOPE(STAT_ChaosUnifiedDeformableSolver_Simulate);
		if (GetNumIterations())
		{
			Update(InDeltaTime);
		}
	}

	void FUnifiedDeformableSolver::UpdateTransientConstraints()
	{
	}

	void FUnifiedDeformableSolver::PostProcessTransientConstraints()
	{
	}

	void FUnifiedDeformableSolver::SetLocalSpaceLocation(const FVec3& InLocalSpaceLocation, bool bReset)
	{
		LocalSpaceLocation = InLocalSpaceLocation;
		if (bReset)
		{
			OldLocalSpaceLocation = InLocalSpaceLocation;
		}
	}

	void FUnifiedDeformableSolver::SetLocalSpaceScale(FReal InLocalSpaceScale, bool bReset)
	{
		LocalSpaceScale = InLocalSpaceScale;
		if (bReset)
		{
			OldLocalSpaceScale = InLocalSpaceScale;
		}
	}

	FBoxSphereBounds FUnifiedDeformableSolver::CalculateBounds() const
	{
		FAABB3 WorldBox = FAABB3::EmptyAABB();
		bool bAnyValid = false;
		for (const FDeformableSimulationBase* const Deformable : Deformables)
		{
			if (!Deformable || !Deformable->GetMesh())
			{
				continue;
			}
			const FAABB3 DeformableBox = Deformable->CalculateBoundingBox();
			if (!DeformableBox.IsEmpty())
			{
				WorldBox.GrowToInclude(DeformableBox);
				bAnyValid = true;
			}
		}
		if (!bAnyValid)
		{
			// LocalSpaceLocation is the solver's local-space origin in world coordinates.
			return FBoxSphereBounds(LocalSpaceLocation, FVector(0.f), 0.f);
		}
		return FBoxSphereBounds(FBox(WorldBox.Min(), WorldBox.Max()));
	}

	void FUnifiedDeformableSolver::Update(FSolverReal InDeltaTime)
	{
		PERF_SCOPE(STAT_ChaosUnifiedDeformableSolver_Update);

		bDynamicConstraintIsUpdated = false;

		// Update time step
		DeltaTime = InDeltaTime;

		// Solver-level gravity override from dataflow (overrides the WorldGravity push from the proxy).
		if (Config)
		{
			const Softs::FCollectionPropertyConstFacade& Properties = Config->GetLODInvariantProperties();
			if (GetUseSolverGravityOverride(Properties, false))
			{
				const FVector3f Override = GetSolverGravityOverride(Properties, FVector3f(0.f, 0.f, -980.f));
				Gravity = FSolverVec3(Override);
			}
		}

		// Update deformables and colliders
		{
			Swap(OldCollisionTransforms, CollisionTransforms);
			Evolution->SwapSoftBodyAnimationData();
			for (TPair<int32, TUniquePtr<FClothComplexColliders>>& Collider : ComplexColliders)
			{
				if (Collider.Value)
				{
					Collider.Value->SwapBuffersForFrameFlip();
				}
			}

			// Run sequential pre-updates first
			for (FDeformableSimulationBase* const Deformable : Deformables)
			{
				Deformable->PreUpdate();
			}

			// Run parallel update
			PhysicsParallelFor(Deformables.Num(), [this](int32 DeformableIndex)
				{
					FDeformableSimulationBase* const Deformable = Deformables[DeformableIndex];
					const uint32 GroupId = Deformable->GetGroupId();

					Deformable->Update();
				}, /*bForceSingleThreaded =*/ false);

			// LOD switches in the parallel update only flag their soft bodies; build the group active lists serially
			if (Evolution)
			{
				Evolution->UpdateActiveSoftBodies();
			}

			// A LOD switch drops the cross asset contacts and re-detects; the static same-LOD springs need no rebuild
			{
				bool bAnyLODSwitched = false;
				const bool bHadLODRecord = DeformableLastLODIndices.Num() == Deformables.Num();
				DeformableLastLODIndices.SetNum(Deformables.Num());
				for (int32 DeformableIndex = 0; DeformableIndex < Deformables.Num(); ++DeformableIndex)
				{
					const int32 LODIndex = Deformables[DeformableIndex]->GetLODIndex();
					bAnyLODSwitched = bAnyLODSwitched || (bHadLODRecord && LODIndex != DeformableLastLODIndices[DeformableIndex]);
					DeformableLastLODIndices[DeformableIndex] = LODIndex;
				}
				if (bAnyLODSwitched)
				{
					DeformableCrossAssetConstraints->DropDynamicConstraints();
				}
			}

			UpdateFloorCollisions();
		}

		// Pre solver step, apply group space transforms for teleport and linear/delta ratios, ...etc
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FUnifiedDeformableSolver_UpdatePreSolverStep);

			ApplyPreSimulationTransforms();

			EventPreSolve.Broadcast(DeltaTime);
		}

		UpdateTransientConstraints();

		const bool bAdvanceTimeStep = (DeltaTime > Softs::FSolverReal(0.));
		if (bAdvanceTimeStep)
		{
			const int32 NumSubsteps = FMath::Clamp<int32>(GetNumSubsteps(), 0, INT_MAX);
			if (bEnableSolver && NumSubsteps)
			{
				// Dynamic substepping and self collision substepping, as in FClothingSimulationSolver
				int32 NumUsedSubsteps = NumSubsteps;
				int32 NumSubstepsPerSelfCollisionSubstep = 1;
				if (Config)
				{
					const Softs::FCollectionPropertyFacade& Properties = Config->GetProperties(SolverLOD);
					if (Evolution)
					{
						Evolution->SetSolverProperties(Properties, Config->GetLODInvariantProperties());
						Evolution->SetDisableTimeDependentNumIterations(bDeformableSolverDisableTimeDependentNumIterations);
					}
					const FSolverReal DynamicSubstepDeltaTime = GetDynamicSubstepDeltaTime(Properties, DeformableSimulationSolverDefault::DynamicSubstepDeltaTime);  // In ms
					NumUsedSubsteps = DynamicSubstepDeltaTime > (FSolverReal)0. ? FMath::Clamp(FMath::RoundToInt32(InDeltaTime * 1000.f / DynamicSubstepDeltaTime), 1, NumSubsteps) : NumSubsteps;

					const bool bEnableNumSelfCollisionSubsteps = GetEnableNumSelfCollisionSubsteps(Properties, DeformableSimulationSolverDefault::bEnableNumSelfCollisionSubsteps);
					const int32 NumSelfCollisionSubsteps = bEnableNumSelfCollisionSubsteps ? FMath::Clamp(GetNumSelfCollisionSubsteps(Properties, DeformableSimulationSolverDefault::NumSelfCollisionSubsteps), 1, NumUsedSubsteps) : NumUsedSubsteps;
					NumSubstepsPerSelfCollisionSubstep = (NumUsedSubsteps - 1) / NumSelfCollisionSubsteps + 1;
				}
				const FSolverReal SubDeltaTime = InDeltaTime / (FSolverReal)NumUsedSubsteps;

				// Once-per-frame pre-simulation work (e.g. inverse muscle activation). Runs only here, on advancing frames, so it is
				// never invoked on init or zero-dt ticks where the animated bone transforms / joint pivots are not yet valid.
				PhysicsParallelFor(Deformables.Num(), [this](int32 DeformableIndex)
					{
						Deformables[DeformableIndex]->PreSimulate();
					}, /*bForceSingleThreaded =*/ false);

				for (int32 i = 0; i < NumUsedSubsteps; ++i)
				{
					Iteration = i + 1;
					const Softs::FSolverReal InterpolationAlpha = FMath::Clamp((Softs::FSolverReal)(i + 1) / (Softs::FSolverReal)NumUsedSubsteps, (Softs::FSolverReal)0., (Softs::FSolverReal)1.);
					if (Evolution)
					{
						Evolution->SetCurrentInterpolationAlpha(InterpolationAlpha);
					}
					PreSubstep(InterpolationAlpha, i % NumSubstepsPerSelfCollisionSubstep == 0);
					Evolution->AdvanceOneTimeStep(SubDeltaTime, (FSolverReal)NumUsedSubsteps);
				}
				PostProcessTransientConstraints();
				Frame++;
			}
			Time = Evolution->GetTime();
		}

		// Post solver step, update normals, ...etc
		{
			EventPostSolve.Broadcast(DeltaTime);

			PhysicsParallelFor(Deformables.Num(), [this](int32 DeformableIndex)
				{
					FDeformableSimulationBase* const Deformable = Deformables[DeformableIndex];
					Deformable->PostUpdate();
				}, /*bForceSingleThreaded =*/ false);
		}

		// Save old space location for next update
		OldLocalSpaceLocation = LocalSpaceLocation;
	}

	void FUnifiedDeformableSolver::FPhysicsThreadAccess::Reset(const FDeformableSolverProperties& InProps)
	{
		if (Solver)
			Solver->Reset();
	}

	void FUnifiedDeformableSolver::FPhysicsThreadAccess::Simulate(FSolverReal InDeltaTime)
	{
		if (Solver)
			Solver->Simulate(InDeltaTime);
	}

	void FUnifiedDeformableSolver::FPhysicsThreadAccess::Update(FSolverReal InDeltaTime)
	{
		if (Solver)
			Solver->Update(InDeltaTime);
	}

	void FUnifiedDeformableSolver::FGameThreadAccess::SetEnableSolver(bool InbEnableSolver)
	{
		if (Solver)
			Solver->SetEnableSolver(InbEnableSolver);
	}

	bool FUnifiedDeformableSolver::FGameThreadAccess::GetEnableSolver()
	{
		if (Solver)
			return Solver->GetEnableSolver();
		return false;
	}

	namespace Private
	{
	template<typename T>
	TConstArrayView<T> GetParticleConstArrayView(const TUniquePtr<FDeformableEvolution>& Evolution, const int32 ParticleRangeId, const TArray<T>& Array)
	{
		return Evolution->GetSoftBodyParticlesRange(ParticleRangeId).GetConstArrayView(Array);
	}

	template<typename T>
	TArrayView<T> GetParticleArrayView(TUniquePtr<FDeformableEvolution>& Evolution, const int32 ParticleRangeId, TArray<T>& Array)
	{
		return Evolution->GetSoftBodyParticlesRange(ParticleRangeId).GetArrayView(Array);
	}

	template<typename T>
	TConstArrayView<T> GetCollisionParticleConstArrayView(const TUniquePtr<FDeformableEvolution>& Evolution, const int32 ParticleRangeId, const TArray<T>& Array)
	{
		return Evolution->GetCollisionParticleRange(ParticleRangeId).GetConstArrayView(Array);
	}

	template<typename T>
	TArrayView<T> GetCollisionParticleArrayView(TUniquePtr<FDeformableEvolution>& Evolution, const int32 ParticleRangeId, TArray<T>& Array)
	{
		return Evolution->GetCollisionParticleRange(ParticleRangeId).GetArrayView(Array);
	}
	}

	void FUnifiedDeformableSolver::SetConfig(FDeformableSimulationConfig* InConfig)
	{
		if (InConfig)
		{
			Config = InConfig;
		}
		else
		{
			// Create a default empty config object for coherence
			const TSharedPtr<FManagedArrayCollection> PropertyCollection = MakeShared<FManagedArrayCollection>();
			Config = new FDeformableSimulationConfig({ PropertyCollection });
		}
	}

	void FUnifiedDeformableSolver::SetSolverLOD(int32 LODIndex)
	{
		// Clamp to the config's LOD count so an out-of-range render LOD cannot index past the config's property collections.
		SolverLOD = (Config && Config->GetNumLODs() > 0) ? FMath::Clamp(LODIndex, 0, Config->GetNumLODs() - 1) : 0;
	}

	int32 FUnifiedDeformableSolver::GetNumIterations() const
	{
		return Config ? GetNumIterations(Config->GetProperties(SolverLOD), DeformableSimulationSolverDefault::NumIterations) :
			DeformableSimulationSolverDefault::NumIterations;
	}

	int32 FUnifiedDeformableSolver::GetMaxNumIterations() const
	{
		return Config ?
			GetMaxNumIterations(Config->GetProperties(SolverLOD), DeformableSimulationSolverDefault::MaxNumIterations) :
			DeformableSimulationSolverDefault::MaxNumIterations;
	}

	int32 FUnifiedDeformableSolver::GetNumSubsteps() const
	{
		return Config ?
			GetNumSubsteps(Config->GetProperties(SolverLOD), DeformableSimulationSolverDefault::NumSubsteps) :
			DeformableSimulationSolverDefault::NumSubsteps;
	}

	int32 FUnifiedDeformableSolver::AddCollisionParticles(int32 NumCollisionParticles, uint32 GroupId, int32 RecycledCollisionRangeId)
	{
		constexpr bool bActivateFalse = false;

		int32 CollisionRangeId = INDEX_NONE;
		if (Evolution)
		{
			if (Evolution->IsValidCollisionParticleRange(RecycledCollisionRangeId))
			{
				if (Evolution->GetCollisionParticleRange(RecycledCollisionRangeId).GetRangeSize() == NumCollisionParticles)
				{
					return RecycledCollisionRangeId;
				}
				// Size has changed. Remove the recycled collision range and reallocate some new particles
				Evolution->RemoveCollisionParticleRange(RecycledCollisionRangeId);
				ComplexColliders.Remove(RecycledCollisionRangeId);
				const TArray<int32>& GroupSoftBodies = Evolution->GetGroupSoftBodies(GroupId);
				for (int32 SoftBodyId : GroupSoftBodies)
				{
					if (TSharedPtr<FDeformableSoftBodyConstraints>* DeformableConstraints = SoftBodyConstraintsMap.Find(SoftBodyId))
					{
						check(DeformableConstraints);
						(*DeformableConstraints)->OnCollisionRangeRemoved(RecycledCollisionRangeId);
					}
				}
			}
			if (NumCollisionParticles)
			{
				CollisionRangeId = Evolution->AddCollisionParticleRange(GroupId, NumCollisionParticles, bActivateFalse);

				// Add an empty ComplexColliders
				ComplexColliders.Emplace(CollisionRangeId, MakeUnique<FClothComplexColliders>(CollisionRangeId));
			}
		}

		if (CollisionRangeId != INDEX_NONE)
		{
			// Always initialize the collision particle's transforms as otherwise setting the geometry will get NaNs detected during the bounding box updates
			TArrayView<FSolverRotation3> Rs = GetCollisionParticleRsView(CollisionRangeId);
			TArrayView<FSolverVec3> Xs = GetCollisionParticleXsView(CollisionRangeId);

			for (int32 Index = 0; Index < NumCollisionParticles; ++Index)
			{
				Xs[Index] = FSolverVec3(0.);
				Rs[Index] = FSolverRotation3::FromIdentity();
			}

			// Always starts with particles disabled
			EnableCollisionParticles(CollisionRangeId, false);
		}

		return CollisionRangeId;
	}

	void FUnifiedDeformableSolver::EnableCollisionParticles(int32 Offset, bool bEnable)
	{
		if (Evolution)
		{
			Evolution->ActivateCollisionParticleRange(Offset, bEnable);
		}
	}

	void FUnifiedDeformableSolver::ResetCollisionStartPose(int32 CollisionRangeId, int32 NumCollisionParticles)
	{
		const TConstArrayView<FSolverRigidTransform3> Transforms = GetCollisionTransformsView(CollisionRangeId);
		const TArrayView<FSolverRigidTransform3> OldTransforms = GetOldCollisionTransformsView(CollisionRangeId);
		const TArrayView<FSolverRotation3> Rs = GetCollisionParticleRsView(CollisionRangeId);
		const TArrayView<FSolverVec3> Xs = GetCollisionParticleXsView(CollisionRangeId);
		const TArrayView<FSolverRigidTransform3> LastSubframeCollisionTransformsCCDs = Evolution->GetCollisionParticleRange(CollisionRangeId).GetArrayView(LastSubframeCollisionTransformsCCD);

		for (int32 Index = 0; Index < NumCollisionParticles; ++Index)
		{
			OldTransforms[Index] = Transforms[Index];
			Xs[Index] = Transforms[Index].GetTranslation();
			Rs[Index] = Transforms[Index].GetRotation();
			LastSubframeCollisionTransformsCCDs[Index] = Transforms[Index];
		}
	}

	void FUnifiedDeformableSolver::UpdateFloorCollisions()
	{
		const bool bUseFloor = Config && GetUseFloor(Config->GetLODInvariantProperties(), DeformableSimulationSolverDefault::bUseFloor);

		// The floor stays at world Z = 0, so it moves against the solver's local space origin
		check(LocalSpaceScale > UE_SMALL_NUMBER);
		const FSolverRigidTransform3 FloorTransform(
			FSolverVec3((FSolverReal)0., (FSolverReal)0., (FSolverReal)(-LocalSpaceLocation.Z / LocalSpaceScale)),
			FSolverRotation3::FromIdentity());

		for (const FDeformableSimulationBase* const Deformable : Deformables)
		{
			const uint32 GroupId = Deformable->GetGroupId();
			if (const int32* const FloorCollisionRangeId = FloorCollisionRangeIds.Find(GroupId))
			{
				// Written even while disabled so that the previous frame transform is valid when re-enabled
				GetCollisionTransformsView(*FloorCollisionRangeId)[0] = FloorTransform;
				EnableCollisionParticles(*FloorCollisionRangeId, bUseFloor);
			}
			else if (bUseFloor)
			{
				const int32 CollisionRangeId = AddCollisionParticles(/*NumCollisionParticles =*/ 1, GroupId, /*RecycledCollisionRangeId =*/ INDEX_NONE);
				SetCollisionGeometry(CollisionRangeId, /*Index =*/ 0, MakeImplicitObjectPtr<TPlane<FReal, 3>>(FVec3(0.), FVec3(0., 0., 1.)));
				GetCollisionTransformsView(CollisionRangeId)[0] = FloorTransform;
				ResetCollisionStartPose(CollisionRangeId, /*NumCollisionParticles =*/ 1);
				EnableCollisionParticles(CollisionRangeId, true);
				FloorCollisionRangeIds.Add(GroupId, CollisionRangeId);
			}
		}
	}

	void FUnifiedDeformableSolver::ApplyPreSimulationTransforms()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FUnifiedDeformableSolver_ApplyPreSimulationTransforms);
		check(FMath::IsNearlyEqual(OldLocalSpaceScale, LocalSpaceScale)); // Otherwise will need to apply a DeltaLocalScale.
		const FSolverVec3 DeltaLocalSpaceLocation((LocalSpaceLocation - OldLocalSpaceLocation) / LocalSpaceScale);  // LWC, note that LocalSpaceLocation is FReal based. but the delta can be stored in FSolverReal
		const FSolverReal MaxVelocitySquared = ClothingSolverUtils::GetMaxVelocitySquared();
		const FSolverReal ReferenceVelocityScale = ClothingSolverUtils::GetReferenceVelocityScale();
		const TArray<uint32> ActiveGroups = Evolution->GetAllGroupsArray();
		PhysicsParallelFor(ActiveGroups.Num(), [this, &ActiveGroups, &DeltaLocalSpaceLocation, ReferenceVelocityScale, MaxVelocitySquared](int32 ActiveGroupIndex)
			{
				const uint32 GroupId = ActiveGroups[ActiveGroupIndex];
				const FSolverRigidTransform3& GroupSpaceTransform = PreSimulationTransforms[GroupId];
				const FSolverVec3 ReferenceVelocity = ReferenceVelocityScale * AppliedRotationBoneVelocities[GroupId];

				// Update particles
				for (const int32 SoftBodyId : Evolution->GetGroupActiveSoftBodies(GroupId))
				{
					FSolverParticlesRange Particles = Evolution->GetSoftBodyParticlesRange(SoftBodyId);
					ClothingSolverUtils::ApplyPreSimulationTransform(
						Particles,
						Evolution->GetSoftBodyOldAnimationPositions(SoftBodyId),
						Evolution->GetSoftBodyAnimationVelocities(SoftBodyId),
						Evolution->GetSoftBodyAnimationPositions(SoftBodyId),
						GroupSpaceTransform,
						ReferenceVelocity,
						DeltaLocalSpaceLocation,
						DeltaTime,
						MaxVelocitySquared,
						UnifiedDeformableSolverPrivate::MinParallelBatchSize);
				}

				// Update collision particles
				for (const int32 CollisionRangeId : Evolution->GetGroupActiveCollisionParticleRanges(GroupId))
				{
					FSolverCollisionParticlesRange& CollisionParticles = Evolution->GetCollisionParticleRange(CollisionRangeId);
					ClothingSolverUtils::ApplyPreSimulationTransform(CollisionParticles, CollisionParticles.GetArrayView(OldCollisionTransforms), GroupSpaceTransform, DeltaLocalSpaceLocation);
					if (FClothComplexColliders* const Colliders = GetComplexColliders(CollisionRangeId))
					{
						Colliders->ApplyPreSimulationTransforms(GroupSpaceTransform, DeltaLocalSpaceLocation, CollisionParticles.GetConstArrayView(OldCollisionTransforms),
							CollisionParticles.GetConstArrayView(CollisionTransforms), DeltaTime);
					}
				}
			}, /*bForceSingleThreaded =*/ false);

		for (FDeformableSimulationBase* const Deformable : Deformables)
		{
			Deformable->ApplyPreSimulationTransforms(DeltaLocalSpaceLocation, PreSimulationTransforms[Deformable->GetGroupId()], DeltaTime);
		}
	}

	void FUnifiedDeformableSolver::SetCollisionGeometry(int32 CollisionRangeId, int32 Index, FImplicitObjectPtr&& Geometry)
	{
		if (Evolution)
		{
			Evolution->GetCollisionParticleRange(CollisionRangeId).SetGeometry(Index, MoveTemp(Geometry));
		}
	}

	int32 FUnifiedDeformableSolver::AddParticles(int32 NumParticles, uint32 GroupId, EDeformableType DeformableType)
	{
		if (!NumParticles)
		{
			return INDEX_NONE;
		}
		constexpr bool bActivateFalse = false;
		check(Evolution);
		const int32 ParticleRangeId = Evolution->AddSoftBody(GroupId, NumParticles, bActivateFalse);
		check(!SoftBodyConstraintsMap.Find(ParticleRangeId));  // We cannot already have this ParticleRangeId in the map, particle ranges are always added, never removed (unless reset)
		if (DeformableType == FDeformableClothConstraints::Type)
		{
			TSharedPtr<FDeformableClothConstraints> Cloth = MakeShared<FDeformableClothConstraints>();
			Cloth->Initialize(
				Evolution.Get(),
				&PerSolverField,
				Evolution->GetSoftBodyInterpolatedAnimationPositions(ParticleRangeId),
				Evolution->GetSoftBodyInterpolatedAnimationNormals(ParticleRangeId),
				Evolution->GetSoftBodyAnimationVelocities(ParticleRangeId),
				Evolution->GetSoftBodyNormals(ParticleRangeId),
				LastSubframeCollisionTransformsCCD,
				Collided,
				CollisionContacts,
				CollisionNormals,
				CollisionPhis,
				ParticleRangeId);
			SoftBodyConstraintsMap.Emplace(ParticleRangeId, MoveTemp(Cloth));
		}
		else if (DeformableType == FDeformableFleshConstraints::Type)
		{
			TSharedPtr<FDeformableFleshConstraints> Flesh = MakeShared<FDeformableFleshConstraints>();
			Flesh->Initialize(
					Evolution.Get(),
					Evolution->GetSoftBodyNormals(ParticleRangeId),
					LastSubframeCollisionTransformsCCD,
					Collided,
					CollisionContacts,
					CollisionNormals,
					CollisionPhis,
					ParticleRangeId);
			SoftBodyConstraintsMap.Emplace(ParticleRangeId, MoveTemp(Flesh));
		}

		// Cloth starts disabled (the first Update activates its LOD); flesh stays active for its lifetime
		EnableParticles(ParticleRangeId, DeformableType != FDeformableClothConstraints::Type);
		return ParticleRangeId;
	}

	void FUnifiedDeformableSolver::SetLODInvariantCollection(const TSharedPtr<const FManagedArrayCollection>& InLODInvariantCollection)
	{
		LODInvariantCollection = InLODInvariantCollection;
	}

	FCollectionPropertyConstFacade FUnifiedDeformableSolver::GetDeformableCollectionProperties() const
	{
		// Empty fallback so property reads default safely when no collections were authored
		static const TSharedRef<const FManagedArrayCollection> EmptyCollection = MakeShared<FManagedArrayCollection>();
		return FCollectionPropertyConstFacade(LODInvariantCollection ? LODInvariantCollection : EmptyCollection.ToSharedPtr());
	}

	void FUnifiedDeformableSolver::InitializeCrossAssetConstraints(const TSharedPtr<const FManagedArrayCollection>& InLODInvariantCollection, TArray<FDeformableCrossAssetSource>&& InSources)
	{
		CrossAssetLODInvariantCollection = InLODInvariantCollection;
		CrossAssetSources = MoveTemp(InSources);
		bHasCrossAssetConstraints = true;
		RebuildCrossAssetConstraints();
	}

	void FUnifiedDeformableSolver::RebuildCrossAssetConstraints()
	{
		check(Evolution);
		Evolution->ClearCrossAssetRules();
		DeformableCrossAssetConstraints = MakeShared<FDeformableCrossAssetConstraints>();
		DeformableCrossAssetSpringConstraintCreator = MakeShared<FCrossAssetDynamicSpringConstraintCreator>();

		// Triangle mesh arrays are indexed by soft body id (one per LOD per deformable) and sized like the detection callback's soft body array;
		// gaps (free soft bodies) stay nullptr/0
		TArray<const FTriangleMesh*> TriangleMeshes;
		TArray<int32> NumParticles;
		TriangleMeshes.SetNumZeroed(Evolution->GetNumSoftBody());
		NumParticles.SetNumZeroed(Evolution->GetNumSoftBody());
		for (const FDeformableSimulationBase* const Deformable : Deformables)
		{
			const TArray<int32> ParticleRangeIds = Deformable->GetParticleRangeIds();
			for (int32 LODIndex = 0; LODIndex < ParticleRangeIds.Num(); ++LODIndex)
			{
				const int32 SoftBodyId = ParticleRangeIds[LODIndex];
				if (SoftBodyId == INDEX_NONE)
				{
					continue;
				}
				TriangleMeshes[SoftBodyId] = Deformable->GetTriangleMesh(LODIndex);
				NumParticles[SoftBodyId] = Deformable->GetLODNumParticles(LODIndex);
			}
		}

		// One collection array and one guid map per spring source, all the sources' first arrays before their second ones
		TArray<TArray<TSharedRef<const FManagedArrayCollection>>> SpringCollections;
		TArray<TMap<FGuid, TArray<int32>>> GuidToLODSoftBodyIdMaps;
		TArray<TMap<FGuid, TArray<int32>>> SourceGuidToLODSoftBodyIdMaps;
		SourceGuidToLODSoftBodyIdMaps.Reserve(CrossAssetSources.Num());
		int32 MaxNumSpringSources = 0;
		for (const FDeformableCrossAssetSource& Source : CrossAssetSources)
		{
			TMap<FGuid, TArray<int32>>& GuidToLODSoftBodyIdMap = SourceGuidToLODSoftBodyIdMaps.AddDefaulted_GetRef();
			for (const TPair<FGuid, const FDeformableSimulationBase*>& Piece : Source.Pieces)
			{
				GuidToLODSoftBodyIdMap.Add(Piece.Key, Piece.Value->GetParticleRangeIds());
			}
			MaxNumSpringSources = FMath::Max(MaxNumSpringSources, Source.SpringCollections.Num());
		}
		for (int32 SpringSourceIndex = 0; SpringSourceIndex < MaxNumSpringSources; ++SpringSourceIndex)
		{
			for (int32 SourceIndex = 0; SourceIndex < CrossAssetSources.Num(); ++SourceIndex)
			{
				if (CrossAssetSources[SourceIndex].SpringCollections.IsValidIndex(SpringSourceIndex))
				{
					SpringCollections.Add(CrossAssetSources[SourceIndex].SpringCollections[SpringSourceIndex]);
					GuidToLODSoftBodyIdMaps.Add(SourceGuidToLODSoftBodyIdMaps[SourceIndex]);
				}
			}
		}

		// Read the properties from the passed collection so this doesn't depend on the solver's current collection
		static const TSharedRef<const FManagedArrayCollection> EmptyCollection = MakeShared<FManagedArrayCollection>();
		const TSharedRef<const FManagedArrayCollection> LocalLODInvariantCollection = CrossAssetLODInvariantCollection ? CrossAssetLODInvariantCollection.ToSharedRef() : EmptyCollection;
		const FCollectionPropertyConstFacade InCollectionProperties(LocalLODInvariantCollection);
		DeformableCrossAssetConstraints->Initialize(Evolution.Get(), SpringCollections, InCollectionProperties,
			GuidToLODSoftBodyIdMaps, GetSoftBodyConstraintsMap());
		DeformableCrossAssetSpringConstraintCreator->Initialize(Evolution.Get(), LocalLODInvariantCollection, TriangleMeshes, NumParticles,
			DeformableCrossAssetConstraints);
		// Initialize static color for GS constraints after individual & cross-asset constraints have been initialized
		for (TPair<int32, TSharedPtr<FDeformableSoftBodyConstraints>>& Pair : SoftBodyConstraintsMap)
		{
			Pair.Value->InitializeStaticColor();
		}
	}

	void FUnifiedDeformableSolver::RemoveGroupCollisionParticles(uint32 GroupId)
	{
		for (const int32 CollisionRangeId : Evolution->RemoveGroupCollisionParticleRanges(GroupId))
		{
			ComplexColliders.Remove(CollisionRangeId);
		}
		FloorCollisionRangeIds.Remove(GroupId);
	}

	void FUnifiedDeformableSolver::EnableParticles(int32 ParticleRangeId, bool bEnable)
	{
		if (Evolution)
		{
			Evolution->ActivateSoftBody(ParticleRangeId, bEnable);
		}
	}

	void FUnifiedDeformableSolver::ResetStartPose(int32 ParticleRangeId, int32 NumParticles)
	{
		TArrayView<Softs::FPAndInvM> PandInvMs = GetParticlePandInvMsView(ParticleRangeId);
		TArrayView<Softs::FSolverVec3> Xs = GetParticleXsView(ParticleRangeId);
		TArrayView<Softs::FSolverVec3> Vs = GetParticleVsView(ParticleRangeId);
		TArrayView<Softs::FSolverVec3> As = GetParticleAsView(ParticleRangeId);
		TConstArrayView<Softs::FSolverVec3> Positions = GetAnimationPositionsView(ParticleRangeId);
		TConstArrayView<Softs::FSolverVec3> AnimNormals = GetAnimationNormalsView(ParticleRangeId);
		TArrayView<Softs::FSolverVec3> OldPositions = GetOldAnimationPositionsView(ParticleRangeId);
		TArrayView<Softs::FSolverVec3> InterpolatedPositions = GetInterpolatedAnimationPositionsView(ParticleRangeId);
		TArrayView<Softs::FSolverVec3> AnimationVs = GetAnimationVelocitiesView(ParticleRangeId);
		TArrayView<Softs::FSolverVec3> OldAnimNormals = GetOldAnimationNormalsView(ParticleRangeId);
		TArrayView<Softs::FSolverVec3> InterpolatedNormals = GetInterpolatedAnimationNormalsView(ParticleRangeId);

		for (int32 Index = 0; Index < NumParticles; ++Index)
		{
			PandInvMs[Index].P = Xs[Index] = OldPositions[Index] = InterpolatedPositions[Index] = Positions[Index];
			OldAnimNormals[Index] = InterpolatedNormals[Index] = AnimNormals[Index];
			Vs[Index] = AnimationVs[Index] = Softs::FSolverVec3(0.);
			As[Index] = Softs::FSolverVec3(0.); //Reset acceleration here (in case no external forces set the acceleration)
		}
	}

	void FUnifiedDeformableSolver::SetProperties(int32 ParticleRangeId, const FCollectionPropertyConstFacade& InPropertyCollection,
		const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps, const FSolverReal DefaultDampingCoefficient)
	{
		if (Evolution)
		{
			const uint32 GroupId = Evolution->GetSoftBodyGroupId(ParticleRangeId);
			Evolution->SetSoftBodyProperties(ParticleRangeId, InPropertyCollection, WeightMaps, ReferenceSpaceLocations[GroupId], AppliedReferenceSpaceVelocities[GroupId], AppliedReferenceSpaceAngularVelocities[GroupId], DefaultDampingCoefficient);
			// Set properties to constraints that come from the solver (e.g., solver-level gravity, wind)
			if (FDeformableSoftBodyConstraints* const Constraints = FindSoftBodyDeformableConstraints(ParticleRangeId))
			{
				Constraints->UpdateFromSolver(
					Gravity, bIsDeformableGravityOverrideEnabled,
					FictitiousAngularVelocities[GroupId], ReferenceSpaceLocations[GroupId],
					WindVelocity, LegacyWindAdaption);
			}
		}
	}

	TConstArrayView<FSolverVec3> FUnifiedDeformableSolver::GetOldAnimationPositionsView(int32 ParticleRangeId) const
	{
		return Evolution->GetSoftBodyOldAnimationPositions(ParticleRangeId);
	}

	TArrayView<FSolverVec3> FUnifiedDeformableSolver::GetOldAnimationPositionsView(int32 ParticleRangeId)
	{
		return Evolution->GetSoftBodyOldAnimationPositions(ParticleRangeId);
	}

	TConstArrayView<FSolverVec3> FUnifiedDeformableSolver::GetAnimationPositionsView(int32 ParticleRangeId) const
	{
		return Evolution->GetSoftBodyAnimationPositions(ParticleRangeId);
	}

	TArrayView<FSolverVec3> FUnifiedDeformableSolver::GetAnimationPositionsView(int32 ParticleRangeId)
	{
		return Evolution->GetSoftBodyAnimationPositions(ParticleRangeId);
	}

	TConstArrayView<FSolverVec3> FUnifiedDeformableSolver::GetInterpolatedAnimationPositionsView(int32 ParticleRangeId) const
	{
		return Evolution->GetSoftBodyInterpolatedAnimationPositions(ParticleRangeId);
	}

	TArrayView<FSolverVec3> FUnifiedDeformableSolver::GetInterpolatedAnimationPositionsView(int32 ParticleRangeId)
	{
		return Evolution->GetSoftBodyInterpolatedAnimationPositions(ParticleRangeId);
	}

	TConstArrayView<FSolverVec3> FUnifiedDeformableSolver::GetOldAnimationNormalsView(int32 ParticleRangeId) const
	{
		return Evolution->GetSoftBodyOldAnimationNormals(ParticleRangeId);
	}

	TArrayView<FSolverVec3> FUnifiedDeformableSolver::GetOldAnimationNormalsView(int32 ParticleRangeId)
	{
		return Evolution->GetSoftBodyOldAnimationNormals(ParticleRangeId);
	}

	TConstArrayView<FSolverVec3> FUnifiedDeformableSolver::GetAnimationNormalsView(int32 ParticleRangeId) const
	{
		return Evolution->GetSoftBodyAnimationNormals(ParticleRangeId);
	}

	TArrayView<FSolverVec3> FUnifiedDeformableSolver::GetAnimationNormalsView(int32 ParticleRangeId)
	{
		return Evolution->GetSoftBodyAnimationNormals(ParticleRangeId);
	}

	TConstArrayView<FSolverVec3> FUnifiedDeformableSolver::GetInterpolatedAnimationNormalsView(int32 ParticleRangeId) const
	{
		return Evolution->GetSoftBodyInterpolatedAnimationNormals(ParticleRangeId);
	}

	TArrayView<FSolverVec3> FUnifiedDeformableSolver::GetInterpolatedAnimationNormalsView(int32 ParticleRangeId)
	{
		return Evolution->GetSoftBodyInterpolatedAnimationNormals(ParticleRangeId);
	}

	TConstArrayView<FSolverVec3> FUnifiedDeformableSolver::GetNormalsView(int32 ParticleRangeId) const
	{
		return Evolution->GetSoftBodyNormals(ParticleRangeId);
	}

	TArrayView<FSolverVec3> FUnifiedDeformableSolver::GetNormalsView(int32 ParticleRangeId)
	{
		return Evolution->GetSoftBodyNormals(ParticleRangeId);
	}

	TConstArrayView<FSolverVec3> FUnifiedDeformableSolver::GetAnimationVelocitiesView(int32 ParticleRangeId) const
	{
		return Evolution->GetSoftBodyAnimationVelocities(ParticleRangeId);
	}

	TArrayView<FSolverVec3> FUnifiedDeformableSolver::GetAnimationVelocitiesView(int32 ParticleRangeId)
	{
		return Evolution->GetSoftBodyAnimationVelocities(ParticleRangeId);
	}

	TConstArrayView<FPAndInvM> FUnifiedDeformableSolver::GetParticlePandInvMsView(int32 ParticleRangeId) const
	{
		return Evolution->GetSoftBodyParticlesRange(ParticleRangeId).GetPAndInvM();
	}

	TArrayView<FPAndInvM> FUnifiedDeformableSolver::GetParticlePandInvMsView(int32 ParticleRangeId)
	{
		return Evolution->GetSoftBodyParticlesRange(ParticleRangeId).GetPAndInvM();
	}

	TConstArrayView<FSolverVec3> FUnifiedDeformableSolver::GetParticleXsView(int32 ParticleRangeId) const
	{
		return Evolution->GetSoftBodyParticlesRange(ParticleRangeId).XArray();
	}

	TArrayView<FSolverVec3> FUnifiedDeformableSolver::GetParticleXsView(int32 ParticleRangeId)
	{
		return Evolution->GetSoftBodyParticlesRange(ParticleRangeId).XArray();
	}

	TConstArrayView<FSolverVec3> FUnifiedDeformableSolver::GetParticleVsView(int32 ParticleRangeId) const
	{
		return Evolution->GetSoftBodyParticlesRange(ParticleRangeId).GetV();
	}

	TArrayView<FSolverVec3> FUnifiedDeformableSolver::GetParticleVsView(int32 ParticleRangeId)
	{
		return Evolution->GetSoftBodyParticlesRange(ParticleRangeId).GetV();
	}

	TArrayView<FSolverVec3> FUnifiedDeformableSolver::GetParticleAsView(int32 ParticleRangeId)
	{
		return Evolution->GetSoftBodyParticlesRange(ParticleRangeId).GetAcceleration();
	}

	TConstArrayView<FSolverReal> FUnifiedDeformableSolver::GetParticleInvMassesView(int32 ParticleRangeId) const
	{
		return Evolution->GetSoftBodyParticlesRange(ParticleRangeId).GetInvM();
	}

	TArrayView<FSolverReal> FUnifiedDeformableSolver::GetParticleInvMassesView(int32 ParticleRangeId)
	{
		return Evolution->GetSoftBodyParticlesRange(ParticleRangeId).GetInvM();
	}

	TConstArrayView<FSolverVec3> FUnifiedDeformableSolver::GetCollisionParticleXsView(int32 CollisionRangeId) const
	{
		return Evolution->GetCollisionParticleRange(CollisionRangeId).XArray();
	}

	TArrayView<FSolverVec3> FUnifiedDeformableSolver::GetCollisionParticleXsView(int32 CollisionRangeId)
	{
		return Evolution->GetCollisionParticleRange(CollisionRangeId).XArray();
	}

	TConstArrayView<FSolverRotation3> FUnifiedDeformableSolver::GetCollisionParticleRsView(int32 CollisionRangeId) const
	{
		return Evolution->GetCollisionParticleRange(CollisionRangeId).GetR();
	}

	TArrayView<FSolverRotation3> FUnifiedDeformableSolver::GetCollisionParticleRsView(int32 CollisionRangeId)
	{
		return Evolution->GetCollisionParticleRange(CollisionRangeId).GetR();
	}

	TConstArrayView<int32> FUnifiedDeformableSolver::GetCollisionBoneIndicesView(int32 CollisionRangeId) const
	{
		return Evolution->GetCollisionParticleRange(CollisionRangeId).GetConstArrayView(CollisionBoneIndices);
	}

	TArrayView<int32> FUnifiedDeformableSolver::GetCollisionBoneIndicesView(int32 CollisionRangeId)
	{
		return Evolution->GetCollisionParticleRange(CollisionRangeId).GetArrayView(CollisionBoneIndices);
	}

	TConstArrayView<FSolverRigidTransform3> FUnifiedDeformableSolver::GetCollisionBaseTransformsView(int32 CollisionRangeId) const
	{
		return Evolution->GetCollisionParticleRange(CollisionRangeId).GetConstArrayView(CollisionBaseTransforms);
	}

	TArrayView<FSolverRigidTransform3> FUnifiedDeformableSolver::GetCollisionBaseTransformsView(int32 CollisionRangeId)
	{
		return Evolution->GetCollisionParticleRange(CollisionRangeId).GetArrayView(CollisionBaseTransforms);
	}

	TConstArrayView<FSolverRigidTransform3> FUnifiedDeformableSolver::GetOldCollisionTransformsView(int32 CollisionRangeId) const
	{
		return Evolution->GetCollisionParticleRange(CollisionRangeId).GetConstArrayView(OldCollisionTransforms);
	}

	TArrayView<FSolverRigidTransform3> FUnifiedDeformableSolver::GetOldCollisionTransformsView(int32 CollisionRangeId)
	{
		return Evolution->GetCollisionParticleRange(CollisionRangeId).GetArrayView(OldCollisionTransforms);
	}

	TConstArrayView<FSolverRigidTransform3> FUnifiedDeformableSolver::GetCollisionTransformsView(int32 CollisionRangeId) const
	{
		return Evolution->GetCollisionParticleRange(CollisionRangeId).GetConstArrayView(CollisionTransforms);
	}

	TArrayView<FSolverRigidTransform3> FUnifiedDeformableSolver::GetCollisionTransformsView(int32 CollisionRangeId)
	{
		return Evolution->GetCollisionParticleRange(CollisionRangeId).GetArrayView(CollisionTransforms);
	}

	TConstArrayView<FImplicitObjectPtr> FUnifiedDeformableSolver::GetCollisionGeometryView(int32 CollisionRangeId) const
	{
		return Evolution->GetCollisionParticleRange(CollisionRangeId).GetAllGeometry();
	}

	TConstArrayView<bool> FUnifiedDeformableSolver::GetCollisionStatusView(int32 CollisionRangeId) const
	{
		return Evolution->GetCollisionParticleRange(CollisionRangeId).GetConstArrayView(Collided);
	}

	void FUnifiedDeformableSolver::SetWindVelocity(const FSolverVec3& InWindVelocity)
	{
		WindVelocity = InWindVelocity * DeformableSimulationSolverConstant::WorldScale;
	}

	void FUnifiedDeformableSolver::SetParticleMassUniform(int32 ParticleRangeId, const FVector2f& UniformMass, const TConstArrayView<FRealSingle>& UniformMassMultipliers, FRealSingle MinPerParticleMass, const FTriangleMesh& Mesh, const TFunctionRef<bool(int32)>& KinematicPredicate)
	{
		FSolverParticlesRange Particles = Evolution->GetSoftBodyParticlesRange(ParticleRangeId);

		const FPBDFlatWeightMapView UniformMasses(UniformMass, UniformMassMultipliers, Particles.Size());

		// Set mass from uniform mass
		const TSet<int32> Vertices = Mesh.GetVertices();
		for (int32 Index = 0; Index < Particles.Size(); ++Index)
		{
			Particles.M(Index) = Vertices.Contains(Index) ? UniformMasses.GetValue(Index) : (FSolverReal)0.;
		}
		ParticleMassClampAndKinematicStateUpdate(Particles, (FSolverReal)MinPerParticleMass, KinematicPredicate);
	}

	void FUnifiedDeformableSolver::SetParticleMassFromTotalMass(int32 ParticleRangeId, FRealSingle TotalMass, FRealSingle MinPerParticleMass, const FTriangleMesh& Mesh, const TFunctionRef<bool(int32)>& KinematicPredicate)
	{
		FSolverParticlesRange Particles = Evolution->GetSoftBodyParticlesRange(ParticleRangeId);

		// Set mass per area
		const FSolverReal TotalArea = SetParticleMassPerArea(Particles, Mesh);

		// Find density
		const FSolverReal Density = TotalArea > (FSolverReal)0. ? (FSolverReal)TotalMass / TotalArea : (FSolverReal)1.;

		// Update mass from mesh and density
		ParticleMassUpdateDensity(Particles, Mesh, FSolverVec2(Density), TConstArrayView<FRealSingle>());

		ParticleMassClampAndKinematicStateUpdate(Particles, (FSolverReal)MinPerParticleMass, KinematicPredicate);
	}

	void FUnifiedDeformableSolver::SetParticleMassFromDensity(int32 ParticleRangeId, const FVector2f& Density, const TConstArrayView<float>& DensityMultipliers, FRealSingle MinPerParticleMass, const FTriangleMesh& Mesh, const TFunctionRef<bool(int32)>& KinematicPredicate)
	{
		FSolverParticlesRange Particles = Evolution->GetSoftBodyParticlesRange(ParticleRangeId);

		// Set mass per area
		const FSolverReal TotalArea = SetParticleMassPerArea(Particles, Mesh);

		// Set density from cm2 to m2
		const FSolverVec2 DensityScaled = Density / FMath::Square(DeformableSimulationSolverConstant::WorldScale);

		// Update mass from mesh and density
		ParticleMassUpdateDensity(Particles, Mesh, DensityScaled, DensityMultipliers);

		ParticleMassClampAndKinematicStateUpdate(Particles, (FSolverReal)MinPerParticleMass, KinematicPredicate);
	}

	void FUnifiedDeformableSolver::SetReferenceVelocityScale(uint32 GroupId,
		const FRigidTransform3& OldReferenceSpaceTransform,
		const FRigidTransform3& OldRotationReferenceBoneTransform,
		const FRigidTransform3& ReferenceSpaceTransform,
		const FRigidTransform3& RotationReferenceBoneTransform,
		TVec3<FReal>& InOutAppliedReferenceVelocity, // Old reference velocity is passed in. New reference velocity is returned.
		TVec3<FReal>& InOutAppliedRotationBoneVelocity, // Old rotation reference bone velocity is passed in. New one is returned.
		TVec3<FReal>& InOutAppliedReferenceAngularVelocity, // Old reference velocity is passed in. New reference velocity is returned.
		const EChaosSoftsSimulationSpace VelocityScaleSpace, // the space the following linear velocity properties are in.
		const TVec3<FRealSingle>& LinearVelocityScale,
		const TVec3<FRealSingle>& MaxLinearVelocity,
		const TVec3<FRealSingle>& MaxLinearAcceleration,
		FRealSingle AngularVelocityScale,
		FRealSingle MaxAngularVelocity,
		FRealSingle MaxAngularAcceleration,
		FRealSingle FictitiousAngularScale,
		FRealSingle MaxVelocityScale,
		bool bDisableFictitiousForces
	)
	{
		ClothingSolverUtils::FReferenceVelocityScaleSolverState SolverState;
		SolverState.OldLocalSpaceLocation = OldLocalSpaceLocation;
		SolverState.OldLocalSpaceScale = OldLocalSpaceScale;
		SolverState.LocalSpaceLocation = LocalSpaceLocation;
		SolverState.LocalSpaceScale = LocalSpaceScale;
		SolverState.LocalSpaceRotation = LocalSpaceRotation;
		SolverState.DeltaTime = DeltaTime;
		SolverState.SolverVelocityScale = ClothingSolverUtils::GetSolverVelocityScale(VelocityScale);

		const ClothingSolverUtils::FReferenceVelocityScaleResult Result = ClothingSolverUtils::CalculateReferenceVelocityScale(
			SolverState,
			OldReferenceSpaceTransform,
			OldRotationReferenceBoneTransform,
			ReferenceSpaceTransform,
			RotationReferenceBoneTransform,
			InOutAppliedReferenceVelocity,
			InOutAppliedRotationBoneVelocity,
			InOutAppliedReferenceAngularVelocity,
			VelocityScaleSpace,
			LinearVelocityScale,
			MaxLinearVelocity,
			MaxLinearAcceleration,
			AngularVelocityScale,
			MaxAngularVelocity,
			MaxAngularAcceleration,
			FictitiousAngularScale,
			MaxVelocityScale,
			bDisableFictitiousForces ? EChaosClothingSimulationSolverFictitiousForcesModel::None : EChaosClothingSimulationSolverFictitiousForcesModel::Legacy);

		PreSimulationTransforms[GroupId] = Result.PreSimulationTransform;
		FictitiousAngularVelocities[GroupId] = Result.FictitiousAngularVelocity;
		ReferenceSpaceLocations[GroupId] = Result.ReferenceSpaceLocation;
		AppliedReferenceSpaceVelocities[GroupId] = Result.AppliedReferenceSpaceVelocity;
		AppliedRotationBoneVelocities[GroupId] = Result.AppliedRotationBoneVelocity;
		AppliedReferenceSpaceAngularVelocities[GroupId] = Result.AppliedReferenceSpaceAngularVelocity;
		OriginalReferenceSpaceVelocities[GroupId] = Result.OriginalReferenceSpaceVelocity;
		OriginalReferenceSpaceAngularVelocities[GroupId] = Result.OriginalReferenceSpaceAngularVelocity;
	}

	FSolverReal FUnifiedDeformableSolver::SetParticleMassPerArea(FSolverParticlesRange& Particles, const FTriangleMesh& Mesh)
	{
		// Zero out masses
		for (int32 Index = 0; Index < Particles.Size(); ++Index)
		{
			Particles.M(Index) = (FSolverReal)0.;
		}

		// Assign per particle mass proportional to connected area.
		const TArray<TVec3<int32>>& MeshSurfaceElements = Mesh.GetSurfaceElements();
		FSolverReal TotalArea = (FSolverReal)0.;
		for (const TVec3<int32>& Tri : MeshSurfaceElements)
		{
			const FSolverReal TriArea = (FSolverReal)0.5 * FSolverVec3::CrossProduct(
				Particles.X(Tri[1]) - Particles.X(Tri[0]),
				Particles.X(Tri[2]) - Particles.X(Tri[0])).Size();
			TotalArea += TriArea;
			const FSolverReal ThirdTriArea = TriArea / (FSolverReal)3.;
			Particles.M(Tri[0]) += ThirdTriArea;
			Particles.M(Tri[1]) += ThirdTriArea;
			Particles.M(Tri[2]) += ThirdTriArea;
		}

		UE_LOGF(LogChaosUnifiedDeformableSolver, Verbose, "Total area: %f, SI total area: %f", TotalArea, TotalArea / FMath::Square(DeformableSimulationSolverConstant::WorldScale));
		return TotalArea;

	}

	void FUnifiedDeformableSolver::ParticleMassUpdateDensity(FSolverParticlesRange& Particles, const FTriangleMesh& Mesh, const FSolverVec2& Density, const TConstArrayView<float>& DensityMultipliers)
	{
		const FPBDFlatWeightMapView Densities(Density, DensityMultipliers, Particles.Size());
		const TSet<int32> Vertices = Mesh.GetVertices();
		FReal TotalMass = 0.f;
		for (const int32 Vertex : Vertices)
		{
			Particles.M(Vertex) *= Densities.GetValue(Vertex);
			TotalMass += Particles.M(Vertex);
		}

		UE_LOGF(LogChaosUnifiedDeformableSolver, Verbose, "Total mass: %f, ", TotalMass);
	}

	void FUnifiedDeformableSolver::ParticleMassClampAndKinematicStateUpdate(FSolverParticlesRange& Particles, FSolverReal MinPerParticleMass, const TFunctionRef<bool(int32)>& KinematicPredicate)
	{
		for (int32 Index = 0; Index < Particles.Size(); ++Index)
		{
			Particles.M(Index) = FMath::Max(Particles.M(Index), MinPerParticleMass);
			Particles.InvM(Index) = KinematicPredicate(Index) ? (FSolverReal)0. : (FSolverReal)1. / Particles.M(Index);
			Particles.PAndInvM(Index).InvM = Particles.InvM(Index); //TODO: Replace this in ApplyPreSimulationTransforms()
		}
	}

	void FUnifiedDeformableSolver::SetDeformables(TArray<FDeformableSimulationBase*>&& InDeformables)
	{
		// Remove old deformables
		RemoveDeformables();

		// Update array
		Deformables = MoveTemp(InDeformables);

		// Add the new deformables' particles
		for (FDeformableSimulationBase* const Deformable : Deformables)
		{
			check(Deformable);

			// Add the deformable's particles
			Deformable->Add(this);

			// Set initial state
			Deformable->PreUpdate();
			Deformable->Update();
		}

		// Record the post-initial-update LODs so the first tick doesn't see a spurious LOD switch
		DeformableLastLODIndices.SetNum(Deformables.Num());
		for (int32 DeformableIndex = 0; DeformableIndex < Deformables.Num(); ++DeformableIndex)
		{
			DeformableLastLODIndices[DeformableIndex] = Deformables[DeformableIndex]->GetLODIndex();
		}
	}

	void FUnifiedDeformableSolver::AddDeformable(FDeformableSimulationBase* InDeformable)
	{
		check(InDeformable);

		if (Deformables.Find(InDeformable) != INDEX_NONE)
		{
			return;
		}

		// Add the deformable to the solver update array
		Deformables.Emplace(InDeformable);

		// Add the deformable's particles
		InDeformable->Add(this);

		// Set initial state
		InDeformable->PreUpdate();
		InDeformable->Update();

		// The cross-asset collision detection and Gauss-Seidel coloring cover every soft body, so they're rebuilt to include the new ones
		if (bHasCrossAssetConstraints)
		{
			if (DeformableCrossAssetConstraints->UsesGSRules())
			{
				RefreshDeformables();
			}
			else
			{
				RebuildCrossAssetConstraints();
			}
		}
	}

	void FUnifiedDeformableSolver::RemoveDeformable(FDeformableSimulationBase* InDeformable)
	{
		const int32 DeformableIndex = Deformables.Find(InDeformable);
		if (DeformableIndex == INDEX_NONE)
		{
			return;
		}

		for (FDeformableCrossAssetSource& Source : CrossAssetSources)
		{
			for (TMap<FGuid, const FDeformableSimulationBase*>::TIterator PieceIt = Source.Pieces.CreateIterator(); PieceIt; ++PieceIt)
			{
				if (PieceIt.Value() == InDeformable)
				{
					PieceIt.RemoveCurrent();
				}
			}
		}

		// The soft body ids are read before Remove resets them
		const TArray<int32> ParticleRangeIds = InDeformable->GetParticleRangeIds();

		// Remove reference to this solver
		InDeformable->Remove();

		// Remove deformable from array, keeping the order of the others
		Deformables.RemoveAt(DeformableIndex);
		if (DeformableLastLODIndices.IsValidIndex(DeformableIndex))
		{
			DeformableLastLODIndices.RemoveAt(DeformableIndex);
		}

		// The Gauss-Seidel cross-asset rules live in the other soft bodies' main constraints, so these need a full rebuild
		if (DeformableCrossAssetConstraints->UsesGSRules())
		{
			RefreshDeformables();
			return;
		}

		// Free the deformable's soft bodies, the other deformables keep theirs
		for (const int32 ParticleRangeId : ParticleRangeIds)
		{
			if (ParticleRangeId != INDEX_NONE)
			{
				Evolution->RemoveSoftBody(ParticleRangeId);
				SoftBodyConstraintsMap.Remove(ParticleRangeId);
			}
		}
		const uint32 GroupId = InDeformable->GetGroupId();
		if (!Deformables.ContainsByPredicate([GroupId](const FDeformableSimulationBase* const Deformable) { return Deformable->GetGroupId() == GroupId; }))
		{
			RemoveGroupCollisionParticles(GroupId);
		}

		if (bHasCrossAssetConstraints)
		{
			RebuildCrossAssetConstraints();
		}
	}

	void FUnifiedDeformableSolver::RemoveDeformables()
	{
		// Remove all deformables from array
		for (FDeformableSimulationBase* const Deformable : Deformables)
		{
			Deformable->Remove();
		}
		Deformables.Reset();
		DeformableLastLODIndices.Reset();
		CrossAssetLODInvariantCollection.Reset();
		CrossAssetSources.Reset();
		bHasCrossAssetConstraints = false;

		// Reset solver collisions
		// Reset deformable particles and associated elements
		Reset();
	}

	void FUnifiedDeformableSolver::RefreshDeformable(FDeformableSimulationBase* InDeformable)
	{
		if (Deformables.Find(InDeformable) == INDEX_NONE)
		{
			return;
		}

		// TODO: Add different ways to refresh deformables without recreating everything (collisions, constraints, particles)
		RefreshDeformables();
	}

	const FDeformableSimulationBase* FUnifiedDeformableSolver::GetDeformable(int32 SoftBodyId) const
	{
		// Deformables without a current LOD also report INDEX_NONE
		if (SoftBodyId == INDEX_NONE)
		{
			return nullptr;
		}
		for (const FDeformableSimulationBase* Deformable : Deformables)
		{
			if (Deformable->GetParticleRangeId() == SoftBodyId)
			{
				return Deformable;
			}
		}
		return nullptr;
	}

	void FUnifiedDeformableSolver::RefreshReferenceSpaceTransforms()
	{
		for (FDeformableSimulationBase* const Deformable : Deformables)
		{
			if (Deformable)
			{
				Deformable->UpdateReferenceSpaceTransform();
			}
		}
	}

	void FUnifiedDeformableSolver::RefreshDeformables()
	{
		// Remove the deformables' & collisions' particles
		for (FDeformableSimulationBase* const Deformable : Deformables)
		{
			// Remove any solver data held by Deformables
			Deformable->Remove();
		}

		// Reset evolution particles and constraints
		Reset();

		// Re-add the deformables' & collisions' particles
		for (FDeformableSimulationBase* const Deformable : Deformables)
		{
			// Re-add the deformable's and collisions' particles
			Deformable->Add(this);

			// Set initial state
			Deformable->PreUpdate();
			Deformable->Update();
		}

		// The reset dropped the cross-asset rules, rebuild them for the new soft body ids
		if (bHasCrossAssetConstraints)
		{
			RebuildCrossAssetConstraints();
		}
	}

	void FUnifiedDeformableSolver::PreSubstep(const Softs::FSolverReal InterpolationAlpha, bool bDetectSelfCollisions)
	{
		const TArray<uint32> ActiveGroups = Evolution->GetAllGroupsArray();
		PhysicsParallelFor(ActiveGroups.Num(), [this, &ActiveGroups, InterpolationAlpha, bDetectSelfCollisions](int32 ActiveGroupIndex)
			{
				const uint32 GroupId = ActiveGroups[ActiveGroupIndex];
				const TSet<int32>& ActiveSoftBodies = Evolution->GetGroupActiveSoftBodies(GroupId);

				bool bDoTriangleMeshUpdate = false;

				for (const int32 SoftBodyId : ActiveSoftBodies)
				{
					if (FDeformableClothConstraints* const ClothConstraints = GetSoftBodyTypedDeformableConstraints<FDeformableClothConstraints>(SoftBodyId))
					{
						ClothConstraints->SetSkipSelfCollisionInit(!bDetectSelfCollisions);
						if (const TSharedPtr<Softs::FPBDSkinnedTriangleMeshCollisionConstraints>& TriMeshConstraint = ClothConstraints->GetSkinnedTriangleCollisionsConstraint())
						{
							bDoTriangleMeshUpdate |= TriMeshConstraint->IsEnabled() && (!TriMeshConstraint->GetUseSelfCollisionSubstepsForSkinnedTriangleMeshes() || bDetectSelfCollisions);
						}
					}
					ClothingSolverUtils::PreSubstepInterpolation(
						Evolution->GetSoftBodyInterpolatedAnimationPositions(SoftBodyId),
						Evolution->GetSoftBodyInterpolatedAnimationNormals(SoftBodyId),
						Evolution->GetSoftBodyAnimationPositions(SoftBodyId),
						Evolution->GetSoftBodyOldAnimationPositions(SoftBodyId),
						Evolution->GetSoftBodyAnimationNormals(SoftBodyId),
						Evolution->GetSoftBodyOldAnimationNormals(SoftBodyId),
						InterpolationAlpha,
						UnifiedDeformableSolverPrivate::MinParallelBatchSize);
				}

				const TSet<int32>& ActiveCollisionRanges = Evolution->GetGroupActiveCollisionParticleRanges(GroupId);
				for (const int32 CollisionRangeId : ActiveCollisionRanges)
				{
					if (FClothComplexColliders* const Colliders = GetComplexColliders(CollisionRangeId))
					{
						Colliders->SetSkipSkinnedTriangleMeshKinematicUpdate(!bDoTriangleMeshUpdate);
					}
				}

			}, /*bForceSingleThreaded =*/ false);

		{
			TRACE_CPUPROFILER_EVENT_SCOPE(ChaosPBDClearCollidedArray);
			memset(Collided.GetData(), 0, Collided.Num() * sizeof(bool));
		}
		CollisionContacts.Reset();
		CollisionNormals.Reset();
		CollisionPhis.Reset();

		for (FDeformableSimulationBase* const Deformable : Deformables)
		{
			check(Deformable);
			Deformable->PreSubstep(InterpolationAlpha);
		}
	}

#if CHAOS_DEBUG_DRAW

void FUnifiedDeformableSolver::DebugDraw(const TBitArray<>& EnabledModes, const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& InParams) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	auto IsEnabled = [&EnabledModes](EDeformableDebugDraw Mode)
	{
		const int32 Bit = static_cast<int32>(Mode);
		return EnabledModes.IsValidIndex(Bit) && EnabledModes[Bit];
	};

	FUnifiedDeformableDebugDrawParams Params = InParams;
	Params.LocalSpaceScale = GetLocalSpaceScale();
	Params.LocalSpaceLocation = FVector(GetLocalSpaceLocation());

	// Solver-level modes (no per-deformable iteration)
	if (IsEnabled(EDeformableDebugDraw::LocalSpace))
	{
		DebugDrawLocalSpace(Handle, Params);
	}

	// Cross-asset modes (per-group). Also dispatched per-body in the deformable loop below.
	if (IsEnabled(EDeformableDebugDraw::CollisionSprings) || IsEnabled(EDeformableDebugDraw::StaticSprings))
	{
		TFunction<const TSet<int32>*(int32)> ResolveVertexSet = [this, &InParams](int32 SoftBodyId) -> const TSet<int32>*
		{
			if (InParams.Filter.VertexSet.IsNone())
			{
				return nullptr;
			}
			const FDeformableSimulationBase* Deformable = GetDeformable(SoftBodyId);
			return Deformable ? Deformable->GetVertexSetByName(InParams.Filter.VertexSet.ToString()) : nullptr;
		};
		if (IsEnabled(EDeformableDebugDraw::CollisionSprings))
		{
			DeformableCrossAssetConstraints->DebugDraw(EDeformableDebugDraw::CollisionSprings, Handle, Params, ResolveVertexSet);
		}
		if (IsEnabled(EDeformableDebugDraw::StaticSprings))
		{
			DeformableCrossAssetConstraints->DebugDraw(EDeformableDebugDraw::StaticSprings, Handle, Params, ResolveVertexSet);
		}
	}

	// Shaded mesh modes (aggregate across deformables into a single mesh per mode)
	if (IsEnabled(EDeformableDebugDraw::PhysMeshShaded))
	{
		DebugDrawShadedMesh(Handle, [this](const FDeformableSimulationBase* Deformable, FDeformableDebugDrawMesh& OutMesh, const FUnifiedDeformableDebugDrawParams& P)
		{
			Deformable->AppendPhysMeshShaded(OutMesh, P);
		}, Params);
	}
	if (IsEnabled(EDeformableDebugDraw::WeightMap))
	{
		DebugDrawShadedMesh(Handle, [this](const FDeformableSimulationBase* Deformable, FDeformableDebugDrawMesh& OutMesh, const FUnifiedDeformableDebugDrawParams& P)
		{
			Deformable->AppendWeightMapMesh(OutMesh, P.WeightMapName.ToString(), P);
		}, Params);
	}
	if (IsEnabled(EDeformableDebugDraw::InpaintWeightsMatched))
	{
		DebugDrawShadedMesh(Handle, [this](const FDeformableSimulationBase* Deformable, FDeformableDebugDrawMesh& OutMesh, const FUnifiedDeformableDebugDrawParams& P)
		{
			// Produced by FChaosClothAssetTransferSkinWeightsNode.
			static const FName InpaintWeightMaskName(TEXT("_InpaintWeightMask"));
			Deformable->AppendWeightMapMesh(OutMesh, InpaintWeightMaskName.ToString(), P);
		}, Params);
	}
	if (IsEnabled(EDeformableDebugDraw::SelfCollisionLayers))
	{
		DebugDrawShadedMesh(Handle, [this](const FDeformableSimulationBase* Deformable, FDeformableDebugDrawMesh& OutMesh, const FUnifiedDeformableDebugDrawParams& P)
		{
			Deformable->AppendSelfCollisionLayersMesh(OutMesh, P);
		}, Params);
	}
	if (IsEnabled(EDeformableDebugDraw::MuscleActivation))
	{
		DebugDrawShadedMesh(Handle, [this](const FDeformableSimulationBase* Deformable, FDeformableDebugDrawMesh& OutMesh, const FUnifiedDeformableDebugDrawParams& P)
		{
			// Pull this soft body's per-particle activation from its flesh constraints; non-flesh bodies have none and draw white.
			const FDeformableFleshConstraints* const Flesh = GetSoftBodyTypedDeformableConstraints<FDeformableFleshConstraints>(Deformable->GetParticleRangeId());
			const TConstArrayView<float> Activation = Flesh ? TConstArrayView<float>(Flesh->GetParticleActivation()) : TConstArrayView<float>();
			const bool bHasActivation = Activation.Num() == Deformable->GetNumParticles();
			Deformable->AppendColoredMeshData(OutMesh,
				[Activation, bHasActivation](int32 /*ElementIndex*/, int32 VertexIndex)
				{
					const float A = (bHasActivation && Activation.IsValidIndex(VertexIndex)) ? Activation[VertexIndex] : -1.f;
					return A < 0.f ? FColor::White : FLinearColor(A, 0.f, 1.f - A).ToFColor(true);
				}, P);
		}, Params);
	}

	// Modes dispatched via FDeformableSoftBodyConstraints::DebugDraw per deformable.
	static const EDeformableDebugDraw PerBodyConstraintModes[] = {
		EDeformableDebugDraw::FictitiousAngularForces,
		EDeformableDebugDraw::EdgeConstraints,
		EDeformableDebugDraw::BendingConstraints,
		EDeformableDebugDraw::LongRangeConstraints,
		EDeformableDebugDraw::Backstops,
		EDeformableDebugDraw::BackstopDistances,
		EDeformableDebugDraw::MaxDistances,
		EDeformableDebugDraw::AnimDrive,
		EDeformableDebugDraw::SelfCollision,
		EDeformableDebugDraw::SelfIntersection,
		EDeformableDebugDraw::SelfCollisionThickness,
		EDeformableDebugDraw::ExtremeDeformation,
		EDeformableDebugDraw::Wind,
		EDeformableDebugDraw::CollisionSprings,
		EDeformableDebugDraw::StaticSprings,
		EDeformableDebugDraw::ClothClothConstraints,
		EDeformableDebugDraw::ClothCollisionThickness,
		EDeformableDebugDraw::InnerCollisionThickness,
		EDeformableDebugDraw::KinematicColliderWired,
		EDeformableDebugDraw::KinematicColliderShaded,
	};

	TSet<uint32> CollisionDrawnGroupIds;
	const TConstArrayView<const FDeformableSimulationBase*> AllDeformables = GetDeformables();
	for (int32 DeformableIndex = 0; DeformableIndex < AllDeformables.Num(); ++DeformableIndex)
	{
		const FDeformableSimulationBase* const Deformable = AllDeformables[DeformableIndex];
		const int32 ParticleRangeId = Deformable->GetParticleRangeId();
		if (InParams.Filter.SoftBodyIndex != INDEX_NONE && InParams.Filter.SoftBodyIndex != ParticleRangeId)
		{
			continue;
		}

		FDeformableDebugDrawFilter ResolvedFilter = InParams.Filter;
		if (!InParams.Filter.VertexSet.IsNone())
		{
			ResolvedFilter.VertexSetData = Deformable->GetVertexSetByName(InParams.Filter.VertexSet.ToString());
			if (!ResolvedFilter.VertexSetData)
			{
				continue;  // This deformable doesn't have the requested vertex set
			}
		}
		Params.Filter = ResolvedFilter;

		// Simple per-deformable modes
		if (IsEnabled(EDeformableDebugDraw::PhysMeshWired))          { Deformable->DebugDrawPhysMeshWired(Handle, Params); }
		if (IsEnabled(EDeformableDebugDraw::AnimMeshWired))          { Draw.SetColor(DeformableDebugDraw::DynamicColor); Deformable->DebugDrawAnimMeshWired(Handle, Params); }
		if (IsEnabled(EDeformableDebugDraw::ParticleIndices))        { Deformable->DebugDrawParticleIndices(Handle, Params); }
		if (IsEnabled(EDeformableDebugDraw::ParticleMass))           { Deformable->DebugDrawParticleMass(Handle, Params); }
		if (IsEnabled(EDeformableDebugDraw::ElementIndices))         { Draw.SetColor(DeformableDebugDraw::DynamicColor); Deformable->DebugDrawElementIndices(Handle, Params); }
		if (IsEnabled(EDeformableDebugDraw::PointNormals))           { Deformable->DebugDrawPointNormals(Handle, Params.PointNormalLength, Params); }
		if (IsEnabled(EDeformableDebugDraw::PointVelocities))        { Deformable->DebugDrawPointVelocities(Handle, Params); }
		if (IsEnabled(EDeformableDebugDraw::AnimNormals))            { Draw.SetColor(FLinearColor(FColor::Magenta)); Deformable->DebugDrawAnimNormals(Handle, Params.AnimatedNormalLength, Params); }
		if (IsEnabled(EDeformableDebugDraw::Gravity))                { Draw.SetColor(FLinearColor::Red); Deformable->DebugDrawGravity(Handle, Params); }
		if (IsEnabled(EDeformableDebugDraw::OpenEdges))              { Draw.SetColor(FLinearColor::Yellow); Deformable->DebugDrawOpenEdges(Handle, Params); }
		if (IsEnabled(EDeformableDebugDraw::LocalSpaceBoneNames))    { Deformable->DebugDrawLocalSpaceBoneNames(Handle); }
		if (IsEnabled(EDeformableDebugDraw::TeleportReset))          { Deformable->DebugDrawTeleportReset(Handle, Params); }
		if (IsEnabled(EDeformableDebugDraw::MaxDistancesAsNumbers))  { Deformable->DebugDrawMaxDistancesAsNumbers(Handle, Params); }
		if (IsEnabled(EDeformableDebugDraw::SimMorphTarget))         { Deformable->DebugDrawSimMorphTarget(Handle, Params.MorphTargetName.ToString(), Params); }
		if (IsEnabled(EDeformableDebugDraw::Collision) || IsEnabled(EDeformableDebugDraw::CollisionWireframe))
		{
			// The deformables of a group share its collision particles, draw them once
			bool bIsGroupDrawn = false;
			CollisionDrawnGroupIds.Add(Deformable->GetGroupId(), &bIsGroupDrawn);
			if (!bIsGroupDrawn)
			{
				if (IsEnabled(EDeformableDebugDraw::Collision))          { Deformable->DebugDrawCollision(Handle, /*bWireframe=*/false); }
				if (IsEnabled(EDeformableDebugDraw::CollisionWireframe)) { Deformable->DebugDrawCollision(Handle, /*bWireframe=*/true); }
			}
		}
		if (IsEnabled(EDeformableDebugDraw::AccessoryMesh))          { Deformable->DebugDrawAccessoryMesh(Handle, Params); }
		if (IsEnabled(EDeformableDebugDraw::AccessoryMeshNormals))   { Deformable->DebugDrawAccessoryMeshNormals(Handle, Params); }
		if (IsEnabled(EDeformableDebugDraw::VelocityScale))          { Deformable->DebugDrawVelocityScale(Handle, Params); }
		if (IsEnabled(EDeformableDebugDraw::WindVelocity))           { Deformable->DebugDrawWindVelocity(Handle, Params); }

		// Per-body constraint-container modes
		if (const FDeformableSoftBodyConstraints* const Constraints = FindSoftBodyDeformableConstraints(ParticleRangeId))
		{
			const FSolverParticlesRange Particles = Evolution->GetSoftBodyParticlesRange(ParticleRangeId);
			for (EDeformableDebugDraw ConstraintMode : PerBodyConstraintModes)
			{
				if (IsEnabled(ConstraintMode))
				{
					Constraints->DebugDraw(ConstraintMode, Particles, Handle, Params);
				}
			}
		}
	}
}

TArray<FString> FUnifiedDeformableSolver::GetAllWeightMapNames() const
{
	TSet<FString> AllNames;
	ForEachDeformable([&](const FDeformableSimulationBase* Deformable)
	{
		AllNames.Append(Deformable->GetAllWeightMapNames());
	});
	return AllNames.Array();
}

TArray<FString> FUnifiedDeformableSolver::GetAllMorphTargetNames() const
{
	TSet<FString> AllNames;
	ForEachDeformable([&](const FDeformableSimulationBase* Deformable)
	{
		AllNames.Append(Deformable->GetAllMorphTargetNames());
	});
	return AllNames.Array();
}

TArray<FString> FUnifiedDeformableSolver::GetAllAccessoryMeshNames() const
{
	TSet<FString> AllNames;
	ForEachDeformable([&AllNames](const FDeformableSimulationBase* Deformable)
	{
		for (const FName& AccessoryMeshName : Deformable->GetAllAccessoryMeshNames())
		{
			AllNames.Add(AccessoryMeshName.ToString());
		}
	});
	return AllNames.Array();
}

TArray<FString> FUnifiedDeformableSolver::GetAllVertexSetNames() const
{
	TSet<FString> AllNames;
	ForEachDeformable([&](const FDeformableSimulationBase* Deformable)
	{
		AllNames.Append(Deformable->GetAllVertexSetNames());
	});
	return AllNames.Array();
}

void FUnifiedDeformableSolver::GetAllMuscleActivationStatistics(TArray<FString>& OutNames, TArray<float>& OutActivations) const
{
	OutNames.Reset();
	OutActivations.Reset();
	for (const FDeformableSimulationBase* const Deformable : GetDeformables())
	{
		if (const FDeformableFleshConstraints* const Flesh = GetSoftBodyTypedDeformableConstraints<FDeformableFleshConstraints>(Deformable->GetParticleRangeId()))
		{
			TArray<FString> BodyNames;
			TArray<float> BodyActivations;
			Flesh->GetMuscleActivationStatistics(BodyNames, BodyActivations);
			OutNames.Append(BodyNames);
			OutActivations.Append(BodyActivations);
		}
	}
}

void FUnifiedDeformableSolver::DebugDrawShadedMesh(const Chaos::FDebugDrawHandle& Handle, const TFunctionRef<void(const FDeformableSimulationBase*, FDeformableDebugDrawMesh&, const FUnifiedDeformableDebugDrawParams&)>& AppendDeformableMeshData, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	FDeformableDebugDrawMesh Mesh;

	ForEachFilteredDeformable(Params.Filter, [&](const FDeformableSimulationBase* Deformable, const FDeformableDebugDrawFilter& ResolvedFilter)
	{
		FUnifiedDeformableDebugDrawParams ResolvedParams = Params;
		ResolvedParams.Filter = ResolvedFilter;
		AppendDeformableMeshData(Deformable, Mesh, ResolvedParams);
	});

	// Group meshes together for efficiency
	if (Mesh.GetMaxTriangleIndex() > 0)
	{
		Mesh.DrawTo(Handle);
	}
}

void FUnifiedDeformableSolver::DebugDrawLocalSpace(const Chaos::FDebugDrawHandle& Handle, const FUnifiedDeformableDebugDrawParams& Params) const
{
	Chaos::IDebugDrawInterface& Draw = Handle.GetInterface();
	auto DrawAxis = [&Draw](const FVector& Origin, const FVector& Direction, const FLinearColor& Color, FSolverReal Length)
	{
		Draw.SetColor(Color);
		Draw.DrawLine(Origin, Origin + Direction * Length);
	};

	const FVector SolverOrigin = GetLocalSpaceLocation();
	const FSolverReal AxisLength = 5. * GetLocalSpaceScale();

	// Solver local space (identity rotation)
	DrawAxis(SolverOrigin, FVector::XAxisVector, FLinearColor::Red, AxisLength);
	DrawAxis(SolverOrigin, FVector::YAxisVector, FLinearColor::Green, AxisLength);
	DrawAxis(SolverOrigin, FVector::ZAxisVector, FLinearColor::Blue, AxisLength);

	// Solver rotated space
	const FQuat SolverRotation = GetLocalSpaceRotation();
	const FSolverReal RotatedAxisLength = 7. * GetLocalSpaceScale();
	DrawAxis(SolverOrigin, SolverRotation.RotateVector(FVector::XAxisVector), FLinearColor::Red, RotatedAxisLength);
	DrawAxis(SolverOrigin, SolverRotation.RotateVector(FVector::YAxisVector), FLinearColor::Green, RotatedAxisLength);
	DrawAxis(SolverOrigin, SolverRotation.RotateVector(FVector::ZAxisVector), FLinearColor::Blue, RotatedAxisLength);

	// Per-deformable reference spaces
	ForEachFilteredDeformable(Params.Filter, [&](const FDeformableSimulationBase* Deformable, const FDeformableDebugDrawFilter&) { Deformable->DebugDrawLocalSpace(Handle); });
}

#endif // CHAOS_DEBUG_DRAW

}; // Namespace Chaos::Softs
