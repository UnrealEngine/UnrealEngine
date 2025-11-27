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
#include "RigidPhysics/RigidBodyContainer.h"

namespace Chaos::Rigids::Async
{
	class UE_INTERNAL FRigidBodyPoolAsyncGT : public UE::Physics::FRigidBodyContainer
	{
	public:
		UE_RIGIDPHYSICS_RIGIDTYPED_DECL(CHAOSRIGIDPHYSICSASYNC_API, FRigidBodyPoolAsyncGT);

		UE_INTERNAL FRigidBodyPoolAsyncGT(FRigidSceneAsyncGT* InScene, const UE::Physics::FRigidDebugName& InName);
		virtual ~FRigidBodyPoolAsyncGT();

		//
		// Begin IRigidBodyContainer
		//
		UE_INTERNAL virtual UE::Physics::FRigidBodyContainerHandle GetHandle() const override final;
		UE_INTERNAL virtual int32 GetNumBodies() const override final;
		UE_INTERNAL virtual FRigidBodyAsyncGT* CreateBody(const UE::Physics::FRigidDebugName& InName, UE::Physics::ERigidMovementType InMovementType) override final;
		UE_INTERNAL virtual void DestroyBody(UE::Physics::IRigidBody* InBody) override final;
		//
		// End IRigidBodyContainer
		//

		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API void SetId(const UE::Physics::FRigidObjectId& InId);
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API FRigidSceneAsyncGT* GetScene() const;
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API void VisitBodies(const TFunctionRef<UE::Physics::ERigidVisitorResponse(UE::Physics::IRigidBody*)>& InVisitor);

	private:
		void CheckIsLocked() const;

		UE::Physics::FRigidDebugName Name;
		UE::Physics::FRigidObjectId BodyContainerId;
		FRigidSceneAsyncGT* Scene;
		TObjectPool<FRigidBodyAsyncGT> BodyPool;
	};

	class UE_INTERNAL FRigidBodyPoolAsyncPT : public UE::Physics::IRigidBodyContainer
	{
	public:
		UE_RIGIDPHYSICS_RIGIDTYPED_DECL(CHAOSRIGIDPHYSICSASYNC_API, FRigidBodyPoolAsyncPT);

		UE_INTERNAL FRigidBodyPoolAsyncPT(const UE::Physics::FRigidDebugName& InName, const UE::Physics::FRigidBodyContainerHandle& InContainerHandle);

		virtual ~FRigidBodyPoolAsyncPT();

		//
		// Begin IRigidBodyContainer
		//
		UE_INTERNAL virtual UE::Physics::FRigidBodyContainerHandle GetHandle() const override final;
		UE_INTERNAL virtual int32 GetNumBodies() const override final;
		UE_INTERNAL virtual FRigidBodyAsyncPT* GetBody(const UE::Physics::FRigidObjectId& InBodyId) const override final;
		//
		// End IRigidBodyContainer
		//

		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API void CreateBodyPT(const UE::Physics::FRigidBodyHandle& InBodyHandle, FSingleParticlePhysicsProxy* InProxy);
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API void DestroyBodyPT(const UE::Physics::FRigidBodyHandle& InBodyHandle);

	private:
		UE::Physics::FRigidBodyContainerHandle Handle;
		FPBDRigidsSolver* Solver;
		TObjectPool<FRigidBodyAsyncPT> BodyPool;
		TMap<UE::Physics::FRigidObjectId, FRigidBodyAsyncPT*> IdToBodyMap;
	};

}

#endif // UE_RIGIDPHYSICS_API_ENABLED