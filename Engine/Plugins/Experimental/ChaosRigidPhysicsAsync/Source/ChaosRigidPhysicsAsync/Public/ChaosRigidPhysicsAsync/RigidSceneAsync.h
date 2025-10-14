// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "ChaosRigidPhysicsAsync/RigidFwdAsync.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "Async/TaskGraphInterfaces.h"
#include "Chaos/ObjectPool.h"
#include "ChaosRigidPhysicsAsync/RigidBodyAsync.h"
#include "ChaosRigidPhysicsAsync/RigidBodyContainerAsync.h"
#include "ChaosRigidPhysicsAsync/RigidFactoryAsync.h"
#include "ChaosSolversModule.h"
#include "Containers/Map.h"
#include "Logging/StructuredLog.h"
#include "PBDRigidsSolver.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "RigidPhysics/RigidAccessor.h"
#include "RigidPhysics/RigidBody.h"

namespace Chaos::Rigids::Async
{
	//
	//
	// RIGID SCENE GT/PT
	//
	// The GT/PT scenes are implemented as a wrapper around Chaos::FPBDRigidsSolver
	// (the equivalen of a "SceneProxy"). GT and PT Scenes reference the same solver,
	// and each implements IRigidScene, forwarding the functions to the appropriate
	// solver function for the context.
	//
	//

	class UE_INTERNAL FRigidSceneAsyncGT : public UE::Physics::IRigidScene, public TSharedFromThis<FRigidSceneAsyncGT, ESPMode::ThreadSafe>
	{
	public:
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API FRigidSceneAsyncGT(const FRigidSceneSettingsAsync& InSceneSettings);
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API FRigidSceneAsyncGT(FPBDRigidsSolver* InSolver);
		virtual ~FRigidSceneAsyncGT();

		//
		// IRIGIDSCENE BEGIN
		//
	public:
		virtual void Lock(UE::Physics::EContextLockType InLockType) override final;
		virtual void Unlock(UE::Physics::EContextLockType InLockType) override final;
		virtual FRigidBodyAsyncGT* CreateRigidBody(const UE::Physics::FRigidNamePtr& InName, UE::Physics::ERigidMovementType InMovementType) override final;
		virtual void DestroyRigidBody(const UE::Physics::FRigidBodyHandle& BodyHandle) override final;
		virtual void RegisterRigidBody(const UE::Physics::FRigidBodyHandle& BodyHandle) override final;
		virtual void UnregisterRigidBody(const UE::Physics::FRigidBodyHandle& BodyHandle) override final;
		virtual FRigidBodyContainerAsyncGT* GetRigidBodyContainer(const UE::Physics::FRigidBodyContainerId& InBodyContainerId) override final;
		virtual void RegisterModifier(UE::Physics::IRigidSceneModifier* Modifier) override final;
		virtual void UnregisterModifier(UE::Physics::IRigidSceneModifier* Modifier) override final;
		virtual bool Query(const UE::Physics::FRigidQueryDesc& QueryDesc, TArray<UE::Physics::FRigidQueryHit>& OutHits) override final;
		virtual void Tick(float Dt) override final;

	protected:
		virtual const char* GetTypeName() const override final;

		//
		// IRIGIDSCENE END
		//

	public:
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API UE::Physics::FRigidSceneHandle GetSceneHandle() const;
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API void Startup();
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API void Shutdown();
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API void OnRigidBodyTransformUpdated(FRigidBodyAsyncGT* Body);

	private:
		UE::Physics::FRigidSceneHandle GetHandle();
		void CheckGameReadLocked() const;
		void CheckGameWriteLocked() const;
		void OnPreSimulate(FReal Dt);
		void OnPostSimulate(FReal Dt);
		void UpdateRigidBodyInAccelerationStructure(FRigidBodyAsyncGT* Body);

		FRigidSceneSettingsAsync SceneSettings;

		FPBDRigidsSolver* Solver;
		ISpatialAccelerationCollection<FAccelerationStructureHandle, FReal, 3>* SpatialAcceleration;

		UE::Physics::FRigidSceneHandle SceneHandle;
		FRigidBodyContainerAsyncGT SingleBodyContainer;

		TArray<UE::Physics::IRigidSceneModifier*> SceneModifiers;

		TUniquePtr<FRigidSceneAsyncPT> ScenePT;

		// TODO_CHAOSAPI: Temp until solver is created through new API
		bool bOwnsSolver;
	};


	class UE_INTERNAL FRigidSceneAsyncPT : public UE::Physics::IRigidScene
	{
	public:
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API FRigidSceneAsyncPT(const UE::Physics::FRigidBodyContainerId& InSingleBodyContainerId);

		//
		// IRIGIDSCENE BEGIN
		//

	public:
		virtual void Lock(UE::Physics::EContextLockType InLockType) override final;
		virtual void Unlock(UE::Physics::EContextLockType InLockType) override final;
		virtual FRigidBodyAsyncPT* CreateRigidBody(const UE::Physics::FRigidNamePtr& InName, UE::Physics::ERigidMovementType InMovementType) override final;
		virtual void DestroyRigidBody(const UE::Physics::FRigidBodyHandle& BodyHandle) override final;
		virtual void RegisterRigidBody(const UE::Physics::FRigidBodyHandle& BodyHandle) override final;
		virtual void UnregisterRigidBody(const UE::Physics::FRigidBodyHandle& BodyHandle) override final;
		virtual FRigidBodyContainerAsyncPT* GetRigidBodyContainer(const UE::Physics::FRigidBodyContainerId& InBodyContainerId) override final;
		virtual void RegisterModifier(UE::Physics::IRigidSceneModifier* Modifier) override final;
		virtual void UnregisterModifier(UE::Physics::IRigidSceneModifier* Modifier) override final;
		virtual bool Query(const UE::Physics::FRigidQueryDesc& QueryDesc, TArray<UE::Physics::FRigidQueryHit>& OutHits) override final;
		virtual void Tick(float Dt) override final;

	protected:
		virtual const char* GetTypeName() const override final;

		//
		// IRIGIDSCENE END
		//

	public:
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API UE::Physics::FRigidSceneHandle GetSceneHandle() const;
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API void Startup(UE::Physics::FRigidSceneHandle InSceneHandle, FPBDRigidsSolver* InSolver);
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API void Shutdown();
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API void CreateRigidBody(const FRigidBodyIdAsync& InBodyId, FSingleParticlePhysicsProxy* Proxy);
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API void DestroyRigidBody(const UE::Physics::FRigidBodyId& InBodyId);
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API void RegisterRigidBody(const UE::Physics::FRigidBodyId& InBodyId);
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API void UnregisterRigidBody(const UE::Physics::FRigidBodyId& InBodyId);

	private:
		void CheckGameContext() const;
		void CheckSimContext() const;

		void OnPreTick(FReal Dt);
		void OnPostTick(FReal Dt);

		UE::Physics::FRigidSceneHandle SceneHandle;
		FPBDRigidsSolver* Solver;
		FRigidBodyContainerAsyncPT SingleBodyContainer;
		TArray<UE::Physics::IRigidSceneModifier*> SceneModifiers;
		UE::Physics::FSimContextRW Context;
	};
}

#endif // UE_RIGIDPHYSICS_API_ENABLED
