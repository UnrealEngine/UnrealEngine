// Copyright Epic Games, Inc. All Rights Reserved.
#include "TestHarness.h"
#include "CoreMinimal.h"
#include "PBDRigidsSolver.h"
#include "ChaosSolversModule.h"
#include "Chaos/ChaosScene.h"
#include "SpatialReadinessAPI.h"
#include "SpatialReadinessSimCallback.h"
#include "Engine/EngineTypes.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "Physics/PhysicsFiltering.h"

namespace
{
	const FBox UnitBounds(FVector(-.5), FVector(.5));

	void AdvanceAndWait(Chaos::FPBDRigidsSolver* InSolver, float DeltaTime = 1)
	{
		if (InSolver)
		{
			InSolver->AdvanceAndDispatch_External(DeltaTime);
			InSolver->WaitOnPendingTasks_External();
		}
	}

	FSingleParticlePhysicsProxy* MakeDynamicBox(FChaosScene& Scene, const FBox& Bounds, const bool bGravityEnabled=true)
	{
		// Create a box implicit geometry from the same bounds as the unready volume
		const FVec3 BoxCenter = (Bounds.Min + Bounds.Max) * .5f;
		const FVec3 BoxHalfExtent = Bounds.Max - Bounds.Min;
		Chaos::FImplicitObjectPtr BoxGeom = MakeImplicitObjectPtr<TBox<FReal, 3>>(-BoxHalfExtent, BoxHalfExtent);

		// Create a new static particle to represent the volume
		FActorCreationParams Params;
		Params.bSimulatePhysics = true;
		Params.bStatic = false;
		Params.InitialTM = FTransform(FQuat::Identity, BoxCenter);
		Params.Scene = &Scene;
		FSingleParticlePhysicsProxy* ParticleProxy = nullptr;
		FChaosEngineInterface::CreateActor(Params, ParticleProxy);
		FRigidBodyHandle_External& ParticleHandle = ParticleProxy->GetGameThreadAPI();
		REQUIRE(ParticleProxy);

		// Create collision response container
		FCollisionResponseContainer CollisionResponse;
		CollisionResponse.SetAllChannels(ECollisionResponse::ECR_Block);

		// Create collision filter data for the particle
		FCollisionFilterData QueryFilterData, SimFilterData;
		CreateShapeFilterData(
			/* MyChannel */            static_cast<uint8>(ECollisionChannel::ECC_WorldDynamic),
			/* MaskFilter */           FMaskFilter(0),
			/* SourceObjectID */       0,
			/* ResponseToChannels */   CollisionResponse,
			/* ComponentID */          0,
			/* BodyIndex */            0,
			/* OutQueryData */         QueryFilterData,
			/* OutSimData */           SimFilterData,
			/* bEnableCCD */           true,
			/* bEnableContactNotify */ false,
			/* bStaticShape */         false);

		// Make the geometry
		ParticleHandle.SetGeometry(BoxGeom);
		ParticleHandle.SetShapeSimCollisionEnabled(0, true);
		ParticleHandle.SetShapeQueryCollisionEnabled(0, false);
		ParticleHandle.SetShapeSimData(0, SimFilterData);
		ParticleHandle.SetGravityEnabled(bGravityEnabled);
		ParticleHandle.SetObjectState(EObjectStateType::Dynamic, false, true);
#if CHAOS_DEBUG_NAME
		ParticleHandle.SetDebugName(MakeShared<FString>(TEXT("Dynamic Box")));
#endif

		// Add the new particle to the scene
		TArray<FPhysicsActorHandle> Actors = { ParticleProxy };
		Scene.AddActorsToScene_AssumesLocked(Actors);

		// Return the particle proxy
		return ParticleProxy;
	}

	class FTestSpatialReadinessSimCallback : public FSpatialReadinessSimCallback
	{
	public:
		FTestSpatialReadinessSimCallback(FChaosScene& InScene) : FSpatialReadinessSimCallback(InScene) { }

		const TSparseArray<FSingleParticlePhysicsProxy*>& GetUnreadyVolumeParticles_GT() const
		{
			return UnreadyVolumeParticles_GT;
		}

		const TSet<FSingleParticlePhysicsProxy*>& GetUnreadyVolumeParticles_PT() const
		{
			return UnreadyVolumeParticles_PT;
		}

		const TSet<FPBDRigidParticleHandle*>& GetUnreadyRigidParticles_PT() const
		{
			return UnreadyRigidParticles_PT;
		}
	};
}

/*
TEST_CASE("Sim Callback", "[physics spatial readiness]")
{
	// Create a solver in the solvers module
	FChaosScene Scene(nullptr, -1);
	Chaos::FPBDRigidsSolver* Solver = Scene.GetSolver();
	Solver->SetThreadingMode_External(EThreadingModeTemp::TaskGraph);

	// Create a test SpatialReadinessSimCallback
	FTestSpatialReadinessSimCallback* SimCallback = Solver->CreateAndRegisterSimCallbackObject_External<FTestSpatialReadinessSimCallback>(Scene);
	AdvanceAndWait(Solver);

	// Create an API object which is hooked up to the SimCallback's functions
	FSpatialReadinessAPI SpatialReadiness(SimCallback,
		&FTestSpatialReadinessSimCallback::AddUnreadyVolume_GT,
		&FTestSpatialReadinessSimCallback::RemoveUnreadyVolume_GT);

	SECTION("Create unready volume, and let the readiness system go out of scope")
	{
		// Make a volume
		FSpatialReadinessVolume Handle = SpatialReadiness.AddReadinessVolume(UnitBounds, TEXT("Test Volume"));
		REQUIRE(SimCallback->GetUnreadyVolumeParticles_GT().Num() == 1);
		REQUIRE(SimCallback->GetUnreadyVolumeParticles_PT().Num() == 0);

		// Advance the solver, which should result in the unready volume existing
		// on the physics thread
		AdvanceAndWait(Solver);
		REQUIRE(SimCallback->GetUnreadyVolumeParticles_GT().Num() == 1);
		REQUIRE(SimCallback->GetUnreadyVolumeParticles_PT().Num() == 1);

		// The volume handle should be "valid"
		REQUIRE(Handle.IsValid());

		// Destroy the sim callback
		Solver->UnregisterAndFreeSimCallbackObject_External(SimCallback);
		AdvanceAndWait(Solver);

		// The volume handle should now be "invalid"
		REQUIRE(!Handle.IsValid());
	}

	SECTION("Spawn dynamic particle overlapping unready volume, no gravity")
	{
		// Make a volume
		FSpatialReadinessVolume Handle = SpatialReadiness.AddReadinessVolume(UnitBounds, TEXT("Test Volume"));
		AdvanceAndWait(Solver);
		REQUIRE(SimCallback->GetUnreadyRigidParticles_PT().Num() == 0);

		// Make a particle which should overlap that volume
		FSingleParticlePhysicsProxy* BoxProxy = MakeDynamicBox(Scene, UnitBounds, false);
		AdvanceAndWait(Solver);

		// Advance one more tick to detect the midphase
		AdvanceAndWait(Solver);
		REQUIRE(SimCallback->GetUnreadyRigidParticles_PT().Num() == 1);
	}

	SECTION("Spawn dynamic particle overlapping unready volume, with gravity")
	{
		// Make a volume
		FSpatialReadinessVolume Handle = SpatialReadiness.AddReadinessVolume(UnitBounds, TEXT("Test Volume"));
		AdvanceAndWait(Solver);
		REQUIRE(SimCallback->GetUnreadyRigidParticles_PT().Num() == 0);

		// Make a particle which should overlap that volume
		FSingleParticlePhysicsProxy* BoxProxy = MakeDynamicBox(Scene, UnitBounds, true);
		AdvanceAndWait(Solver);

		// Advance one more tick to detect the midphase
		AdvanceAndWait(Solver);
		REQUIRE(SimCallback->GetUnreadyRigidParticles_PT().Num() == 1);
	}

	SECTION("Dynamic particle with gravity stops falling when it hits an unready volume")
	{
		// Make a physics thread scope to avoid any thread context checks
		FPhysicsThreadContextScope PTScope(true);

		// Make a volume
		FBox UnreadyBox(FVector(-1000, -1000, -10000), FVector(1000, 1000, 0));
		FSpatialReadinessVolume Handle = SpatialReadiness.AddReadinessVolume(UnreadyBox, TEXT("Test Volume"));
		AdvanceAndWait(Solver);
		REQUIRE(SimCallback->GetUnreadyRigidParticles_PT().Num() == 0);

		// Make a particle which should overlap that volume
		FBox FallingBox(FVector(-1, -1, 2), FVector(1, 1, 3));
		FSingleParticlePhysicsProxy* BoxProxy = MakeDynamicBox(Scene, FallingBox, true);
		AdvanceAndWait(Solver);

		// Advance one more tick to detect the midphase and record the position of the particle
		AdvanceAndWait(Solver);
		REQUIRE(SimCallback->GetUnreadyRigidParticles_PT().Num() == 1);
		const FVec3 FrozenX0 = BoxProxy->GetPhysicsThreadAPI()->X();

		// Advance again and make sure the box didn't move. Do it 10 times for good measure
		for (int32 Iteration = 0; Iteration < 10; ++Iteration)
		{
			AdvanceAndWait(Solver);
			const FVec3 FrozenX1 = BoxProxy->GetPhysicsThreadAPI()->X();
			REQUIRE(FrozenX0 == FrozenX1);
		}

		// Mark the volume handle as "ready" and advance again - the particle
		// should be removed from the list of unready particles
		Handle.MarkReady();
		AdvanceAndWait(Solver);
		REQUIRE(SimCallback->GetUnreadyRigidParticles_PT().Num() == 0);

		// Advancing one more frame, we should see the particle start to fall
		// again.
		AdvanceAndWait(Solver);
		const FVec3 FrozenX2 = BoxProxy->GetPhysicsThreadAPI()->X();
		REQUIRE(FrozenX2.Z < FrozenX0.Z);
	}
}
*/
