// Copyright Epic Games, Inc. All Rights Reserved.
#include "ChaosRigidPhysicsAsync/RigidBodyContainerAsync.h"

#include "ChaosRigidPhysicsAsync/RigidBodyAsync.h"
#include "ChaosRigidPhysicsAsync/RigidSceneAsync.h"
#include "RigidPhysics/RigidAccessor.h"
#include "RigidPhysics/RigidBody.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace Chaos::Rigids::Async
{
	UE::Physics::FRigidBodyContainerTypeId FRigidBodyContainerAsyncGT::StaticRigidBodyContainerTypeId()
	{
		using namespace UE::Physics;

		static const TCHAR* StaticTypeName = TEXT("RigidBodyContainerAsyncGT");
		static FRigidBodyContainerTypeId StaticTypeId = FRigidBodyContainerTypeId(StaticTypeName);
		return StaticTypeId;
	}

	FRigidBodyContainerAsyncGT::FRigidBodyContainerAsyncGT(const UE::Physics::FRigidBodyContainerId& InContainerId)
		: UE::Physics::IRigidBodyContainer(StaticRigidBodyContainerTypeId())
		, Scene(nullptr)
		, ContainerId(InContainerId)
		, Solver(nullptr)
		, BodyPool(1000, 0)
		, Bodies()
		, BodiesFreeIndices()
		, NextBodyIdIndex(0)
	{
	}

	FRigidBodyContainerAsyncGT::~FRigidBodyContainerAsyncGT()
	{
		check(BodyPool.GetNumAllocated() == 0);
		check(BodiesFreeIndices.Num() == Bodies.Num());
	}

	UE::Physics::IRigidScene* FRigidBodyContainerAsyncGT::GetScene() const
	{
		return GetSceneAsync();
	}

	UE::Physics::FRigidBodyContainerId FRigidBodyContainerAsyncGT::GetContainerId() const
	{
		return ContainerId;
	}

	FRigidBodyAsyncGT* FRigidBodyContainerAsyncGT::GetRigidBody(const UE::Physics::FRigidBodyId& BodyId) const
	{
		// Extract the AsyncId data from the BodyId
		FRigidBodyIdAsync AsyncId = FRigidBodyIdAsync(BodyId);
		if (Bodies.IsValidIndex(AsyncId.GetBodyIndex()))
		{
			// If the Epochs match the BodyId is current and we can return the body
			const FRigidBodyArrayEntry& BodyEntry = Bodies[AsyncId.GetBodyIndex()];
			if (BodyEntry.Epoch == AsyncId.GetEpoch())
			{
				return BodyEntry.Body;
			}
		}

		// If the Epochs don't match, the Body with BodyId was destroyed
		return nullptr;
	}

	UE::Physics::FRigidBodyContainerHandle FRigidBodyContainerAsyncGT::GetContainerHandle() const
	{
		check(Scene != nullptr);
		return UE::Physics::FRigidBodyContainerHandle(Scene->GetSceneHandle(), GetContainerId());
	}

	void FRigidBodyContainerAsyncGT::Init(FRigidSceneAsyncGT* InScene, FPBDRigidsSolver* InSolver)
	{
		Scene = InScene;
		Solver = InSolver;
	}

	FRigidBodyAsyncGT* FRigidBodyContainerAsyncGT::CreateRigidBody(const UE::Physics::FRigidNamePtr& InName, UE::Physics::ERigidMovementType InMovementType)
	{
		using namespace UE::Physics;

		TUniquePtr<FGeometryParticle> Particle;
		if (InMovementType == ERigidMovementType::Static)
		{
			Particle = FGeometryParticle::CreateParticle();
		}
		else
		{
			TUniquePtr<FPBDRigidParticle> RigidParticle = FPBDRigidParticle::CreateParticle();
			if (InMovementType == ERigidMovementType::Kinematic)
			{
				RigidParticle->SetObjectState(EObjectStateType::Kinematic);
			}
			Particle = MoveTemp(RigidParticle);
		}


#if CHAOS_DEBUG_NAME
		Particle->SetDebugName(InName);
#endif

		// Create a default shape for testing
		FImplicitObjectPtr Geom = FImplicitObjectPtr(new FImplicitBox3(FVec3(-50), FVec3(50)));
		FImplicitObjectPtr Union = new FImplicitObjectUnion(TArray<FImplicitObjectPtr>({ Geom }));

		Particle->SetGeometry(Union);

		return CreateRigidBodyForProxy(FSingleParticlePhysicsProxy::Create(MoveTemp(Particle)));
	}

	FRigidBodyAsyncGT* FRigidBodyContainerAsyncGT::CreateRigidBodyForProxy(FSingleParticlePhysicsProxy* InProxy)
	{
		// Store the proxy with a unique Id (unique within this container)
		return AllocBody(InProxy);
	}

	void FRigidBodyContainerAsyncGT::DestroyRigidBody(const UE::Physics::FRigidBodyId& BodyId)
	{
		if (FRigidBodyAsyncGT* BodyGT = GetRigidBody(BodyId))
		{
			// TODO_CHAOSAPI: Register/Unregister asymmetry.
			// NOTE: This is the correct place for removing the body from the pool, but see RemoveRigidBodyFromScene 
			// which is where it usually happens atm. It still needs to be here as well to destroy particles that were 
			// never added to the scene. If the particle is destroyed in RemoveRigidBodyFromScene,  then GetRigidBody() 
			// will have returned null so there's no danger of duplicate destruction.
			FreeBody(BodyGT);
		}
	}

	void FRigidBodyContainerAsyncGT::AddRigidBodyToScene(const UE::Physics::FRigidBodyId& BodyId)
	{
		// This ensure will fire if you try to re-add a body to a scene after removing it. This should be supported
		// but FPBDRigidsSolver::UnregisterObject destroys the proxy so we would have to recreate it and we would
		// lose any changes the user may have made. For now just treat this as an error.
		FRigidBodyAsyncGT* BodyGT = GetRigidBody(BodyId);
		if (ensure(BodyGT != nullptr))
		{
			if (!BodyGT->IsInScene())
			{
				// NOTE: Handle GT and PT
				Solver->RegisterObject(BodyGT->GetProxy());
			}
		}
	}

	void FRigidBodyContainerAsyncGT::RemoveRigidBodyFromScene(const UE::Physics::FRigidBodyId& BodyId)
	{
		if (FRigidBodyAsyncGT* BodyGT = GetRigidBody(BodyId))
		{
			if (BodyGT->IsInScene())
			{
				// NOTE: Handles GT and PT
				Solver->UnregisterObject(BodyGT->GetProxy());
			}

			// TODO_CHAOSAPI: Register/Unregister asymmetry.
			// This should be called from DestroyRigidBody but FPBDRigidsSolver::UnregisterObject 
			// enqueues a command that destroys the proxy from the physics thread. That command may be executed
			// before we call DestroyRigidBody which would leave the body with a dangling proxy pointer
			// unless we also free the body here.
			FreeBody(BodyGT);
		}
	}

	FRigidSceneAsyncGT* FRigidBodyContainerAsyncGT::GetSceneAsync() const
	{
		return Scene;
	}

	void FRigidBodyContainerAsyncGT::OnRigidBodyTransformUpdated(FRigidBodyAsyncGT* Body)
	{
		if (Scene != nullptr)
		{
			Scene->OnRigidBodyTransformUpdated(Body);
		}
	}

	FRigidBodyAsyncGT* FRigidBodyContainerAsyncGT::AllocBody(FSingleParticlePhysicsProxy* InProxy)
	{
		// Make sure we have free array entries
		if (BodiesFreeIndices.IsEmpty())
		{
			ReserveBodyArray(Bodies.Num() + 1000);
		}

		// Assign an array index
		int32 BodyIndex = BodiesFreeIndices.Pop(EAllowShrinking::No);
		FRigidBodyArrayEntry& BodyEntry = Bodies[BodyIndex];
		check(BodyEntry.Body == nullptr);

		// Build the Id from the BodyIndex and Epoch
		FRigidBodyIdAsync AsyncId = FRigidBodyIdAsync(BodyIndex, BodyEntry.Epoch);

		// Allocate the body from the pool
		FRigidBodyAsyncGT* Body = BodyPool.Alloc(this, InProxy, AsyncId);

		// Store the body in the ID->Body Map
		Bodies[BodyIndex].Body = Body;

		return Body;
	}

	void FRigidBodyContainerAsyncGT::FreeBody(FRigidBodyAsyncGT* BodyGT)
	{
		check(BodyGT != nullptr);

		// Get the entry in the Id->Body map
		FRigidBodyIdAsync AsyncId = BodyGT->GetBodyIdAsync();
		FRigidBodyArrayEntry& BodyEntry = Bodies[AsyncId.GetBodyIndex()];

		// When FreeBody is called we must know we have a body from this container
		check(BodyEntry.Epoch == AsyncId.GetEpoch());
		check(BodyEntry.Body == BodyGT);

		// Reset the entry and increment the epoch to invalidate outstanding handles
		BodyEntry.Body = nullptr;
		BodyEntry.Epoch = BodyEntry.Epoch + 1;

		// Add the array item back into the free pool
		BodiesFreeIndices.Push(AsyncId.GetBodyIndex());

		// Return the body to the pool
		BodyPool.Free(BodyGT);
	}

	void FRigidBodyContainerAsyncGT::ReserveBodyArray(int32 MaxBodies)
	{
		if (MaxBodies > Bodies.Num())
		{
			int32 PrevNumBodies = Bodies.Num();
			Bodies.SetNum(MaxBodies);
			BodiesFreeIndices.Reserve(MaxBodies);

			// Loop backawards so we allocate lowest indices first by popping from BodiesFreeIndices
			for (int32 BodyIndex = MaxBodies - 1; BodyIndex >= PrevNumBodies; --BodyIndex)
			{
				Bodies[BodyIndex].Body = nullptr;
				Bodies[BodyIndex].Epoch = 0;
				BodiesFreeIndices.Push(BodyIndex);
			}
		}
	}
}


namespace Chaos::Rigids::Async
{
	UE::Physics::FRigidBodyContainerTypeId FRigidBodyContainerAsyncPT::StaticRigidBodyContainerTypeId()
	{
		using namespace UE::Physics;

		static const TCHAR* StaticTypeName = TEXT("RigidBodyContainerAsyncPT");
		static FRigidBodyContainerTypeId StaticTypeId = FRigidBodyContainerTypeId(StaticTypeName);
		return StaticTypeId;
	}

	FRigidBodyContainerAsyncPT::FRigidBodyContainerAsyncPT(const UE::Physics::FRigidBodyContainerId& InContainerId)
		: IRigidBodyContainer(StaticRigidBodyContainerTypeId())
		, Scene(nullptr)
		, ContainerId(InContainerId)
		, Solver(nullptr)
		, BodyPool(1000, 0)
		, IdToBodyMap()
	{
	}

	FRigidBodyContainerAsyncPT::~FRigidBodyContainerAsyncPT()
	{
		check(BodyPool.GetNumAllocated() == 0);
		check(IdToBodyMap.IsEmpty());
	}

	UE::Physics::IRigidScene* FRigidBodyContainerAsyncPT::GetScene() const
	{
		return Scene;
	}

	UE::Physics::FRigidBodyContainerId FRigidBodyContainerAsyncPT::GetContainerId() const
	{
		return ContainerId;
	}

	FRigidBodyAsyncPT* FRigidBodyContainerAsyncPT::GetRigidBody(const UE::Physics::FRigidBodyId& BodyId) const
	{
		const FRigidBodyAsyncPT* const* PBody = IdToBodyMap.Find(BodyId);
		if (PBody != nullptr)
		{
			return const_cast<FRigidBodyAsyncPT*>(*PBody);
		}
		return nullptr;
	}

	void FRigidBodyContainerAsyncPT::Init(FRigidSceneAsyncPT* InScene, FPBDRigidsSolver* InSolver)
	{
		Scene = InScene;
		Solver = InSolver;
	}

	UE::Physics::FRigidBodyContainerHandle FRigidBodyContainerAsyncPT::GetContainerHandle() const
	{
		check(Scene != nullptr);
		return UE::Physics::FRigidBodyContainerHandle(Scene->GetSceneHandle(), GetContainerId());
	}

	void FRigidBodyContainerAsyncPT::CreateRigidBody(const FRigidBodyIdAsync& InBodyId, FSingleParticlePhysicsProxy* InProxy)
	{
		FRigidBodyAsyncPT* Body = BodyPool.Alloc(this, InProxy, InBodyId);
		IdToBodyMap.Add(InBodyId.AsRigidBodyId(), Body);
	}

	void FRigidBodyContainerAsyncPT::DestroyRigidBody(const UE::Physics::FRigidBodyId& BodyId)
	{
		if (FRigidBodyAsyncPT* Body = GetRigidBody(BodyId))
		{
			IdToBodyMap.Remove(BodyId);
			BodyPool.Free(Body);
		}
	}

	void FRigidBodyContainerAsyncPT::AddRigidBodyToScene(const UE::Physics::FRigidBodyId& BodyId)
	{
		// TODO_CHAOSAPI: nothing to do for now because RegisterObject does GT and PT
		// See FRigidBodyContainerAsyncGT::AddRigidBodyToScene
	}

	void FRigidBodyContainerAsyncPT::RemoveRigidBodyFromScene(const UE::Physics::FRigidBodyId& BodyId)
	{
		// TODO_CHAOSAPI: nothing to do for now because UnregisterObject does GT and PT
		// See FRigidBodyContainerAsyncGT::RemoveRigidBodyFromScene
	}

}

#endif // UE_RIGIDPHYSICS_API_ENABLED