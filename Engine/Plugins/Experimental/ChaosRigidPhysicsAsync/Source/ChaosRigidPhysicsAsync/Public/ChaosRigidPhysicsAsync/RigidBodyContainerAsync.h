// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "ChaosRigidPhysicsAsync/RigidFwdAsync.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "Async/TaskGraphInterfaces.h"
#include "Chaos/ObjectPool.h"
#include "ChaosRigidPhysicsAsync/RigidBodyAsync.h"
#include "ChaosSolversModule.h"
#include "Containers/Map.h"
#include "PBDRigidsSolver.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "RigidPhysics/RigidAccessor.h"
#include "RigidPhysics/RigidBody.h"

namespace Chaos::Rigids::Async
{
	//
	//
	// RIGID BODY CONTAINER GT/PT
	//
	// The GT and PT containers hold the set of GT and PT particles respectively.
	//
	//

	class UE_INTERNAL FRigidBodyContainerAsyncGT : public UE::Physics::IRigidBodyContainer
	{
	public:
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API static UE::Physics::FRigidBodyContainerTypeId StaticRigidBodyContainerTypeId();

		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API FRigidBodyContainerAsyncGT(const UE::Physics::FRigidBodyContainerId& InContainerId);

		virtual ~FRigidBodyContainerAsyncGT();

		//
		// IRIGIDBODYCONTAINER BEGIN
		//

		virtual UE::Physics::IRigidScene* GetScene() const override final;
		virtual UE::Physics::FRigidBodyContainerId GetContainerId() const override final;
		virtual FRigidBodyAsyncGT* GetRigidBody(const UE::Physics::FRigidBodyId& BodyId) const override final;

		//
		// IRIGIDBODYCONTAINER END
		//

		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API UE::Physics::FRigidBodyContainerHandle GetContainerHandle() const;

		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API void Init(FRigidSceneAsyncGT* InScene, FPBDRigidsSolver* InSolver);

		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API FRigidBodyAsyncGT* CreateRigidBody(const UE::Physics::FRigidNamePtr& InName, UE::Physics::ERigidMovementType InMovementType);

		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API FRigidBodyAsyncGT* CreateRigidBodyForProxy(FSingleParticlePhysicsProxy* InProxy);

		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API void DestroyRigidBody(const UE::Physics::FRigidBodyId& BodyId);

		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API void AddRigidBodyToScene(const UE::Physics::FRigidBodyId& BodyId);

		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API void RemoveRigidBodyFromScene(const UE::Physics::FRigidBodyId& BodyId);

		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API void OnRigidBodyTransformUpdated(FRigidBodyAsyncGT* Body);

		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API FRigidSceneAsyncGT* GetSceneAsync() const;

	private:

		// Store the Epoch with the body to validate handles
		struct FRigidBodyArrayEntry
		{
			FRigidBodyAsyncGT* Body;
			int32 Epoch;
		};

		FRigidBodyAsyncGT* AllocBody(FSingleParticlePhysicsProxy* InProxy);
		void FreeBody(FRigidBodyAsyncGT* BodyGT);
		void ReserveBodyArray(int32 MaxBodies);

		FRigidSceneAsyncGT* Scene;
		UE::Physics::FRigidBodyContainerId ContainerId;
		FPBDRigidsSolver* Solver;

		// Body allocator
		TObjectPool<FRigidBodyAsyncGT> BodyPool;

		// BodyId->Body mapping
		TArray<FRigidBodyArrayEntry> Bodies;
		TArray<int32> BodiesFreeIndices;
		int64 NextBodyIdIndex;
	};


	class UE_INTERNAL FRigidBodyContainerAsyncPT : public UE::Physics::IRigidBodyContainer
	{
	public:
		UE_INTERNAL static UE::Physics::FRigidBodyContainerTypeId StaticRigidBodyContainerTypeId();

		UE_INTERNAL FRigidBodyContainerAsyncPT(const UE::Physics::FRigidBodyContainerId& InContainerId);

		virtual ~FRigidBodyContainerAsyncPT();

		//
		// IRIGIDBODYCONTAINER BEGIN
		//

		virtual UE::Physics::IRigidScene* GetScene() const override final;
		virtual UE::Physics::FRigidBodyContainerId GetContainerId() const override final;
		virtual FRigidBodyAsyncPT* GetRigidBody(const UE::Physics::FRigidBodyId& BodyId) const override final;

		//
		// IRIGIDBODYCONTAINER END
		//

		UE_INTERNAL void Init(FRigidSceneAsyncPT* InScene, FPBDRigidsSolver* InSolver);

		UE_INTERNAL UE::Physics::FRigidBodyContainerHandle GetContainerHandle() const;

		UE_INTERNAL void CreateRigidBody(const FRigidBodyIdAsync& InBodyId, FSingleParticlePhysicsProxy* InProxy);

		UE_INTERNAL void DestroyRigidBody(const UE::Physics::FRigidBodyId& BodyId);

		UE_INTERNAL void AddRigidBodyToScene(const UE::Physics::FRigidBodyId& BodyId);

		UE_INTERNAL void RemoveRigidBodyFromScene(const UE::Physics::FRigidBodyId& BodyId);

	private:
		FRigidSceneAsyncPT* Scene;
		UE::Physics::FRigidBodyContainerId ContainerId;
		FPBDRigidsSolver* Solver;
		TObjectPool<FRigidBodyAsyncPT> BodyPool;
		TMap<UE::Physics::FRigidBodyId, FRigidBodyAsyncPT*> IdToBodyMap;
	};

}

#endif // UE_RIGIDPHYSICS_API_ENABLED