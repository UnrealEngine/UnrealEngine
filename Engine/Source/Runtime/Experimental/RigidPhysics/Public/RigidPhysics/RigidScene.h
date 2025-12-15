// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/RigidLockable.h"
#include "RigidPhysics/RigidLog.h"
#include "RigidPhysics/RigidObjectId.h"
#include "RigidPhysics/RigidObjectPtr.h"
#include "RigidPhysics/RigidTyped.h"
#include "Templates/SharedPointer.h"


namespace UE::Physics
{
	class IRigidSceneFactory
	{
	public:
		IRigidSceneFactory()
		{
		}

		virtual ~IRigidSceneFactory()
		{
		}

		virtual FRigidSceneHandle CreateScene(const FRigidDebugName& InName) = 0;
		virtual void DestroyScene(const FRigidSceneHandle& InSceneHandle) = 0;
	};

	// The interface to a rigid body scene. The rigid body scene owns the physics simulations and
	// manages a set of rigid body containers which in turn manage sets of rigid bodies.
	class UE_INTERNAL IRigidScene : public IRigidLockable
	{
	public:
		UE_RIGIDPHYSICS_RIGIDTYPED_DECL(RIGIDPHYSICS_API, IRigidScene);

		IRigidScene()
		{
		}

		virtual ~IRigidScene()
		{
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual FRigidSceneHandle GetHandle() const = 0;

		UE_INTERNAL RIGIDPHYSICS_API virtual IRigidBodyContainer* GetBodyContainer(const FRigidObjectId& InBodyContainerId) const = 0;

		UE_INTERNAL RIGIDPHYSICS_API virtual IRigidGeometryCollection* GetGeometryCollection(const FRigidObjectId& InGeometryCollectionId) const = 0;

		UE_INTERNAL RIGIDPHYSICS_API virtual bool Query(const FRigidQueryDesc& InQueryDesc, TArray<FRigidQueryHit>& OutHits)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return false;
		}

		// Advance the simulation by Dt. If the implementation is asynchronous, this will return immediately
		UE_INTERNAL RIGIDPHYSICS_API virtual void Tick(float InDt)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		// GT Only API - Move this somehow
		UE_INTERNAL RIGIDPHYSICS_API virtual void RegisterModifier(IRigidSceneModifier* InModifier)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual void UnregisterModifier(IRigidSceneModifier* InModifier)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual IRigidBody* CreateBody(const FRigidDebugName& InName, ERigidMovementType InMovementType)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return nullptr;
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual void DestroyBody(IRigidBody* InBody)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual IRigidGeometryCollection* CreateGeometryCollection(const FRigidDebugName& InName, const FSimulationParameters& InParameters)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return nullptr;
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual void DestroyGeometryCollection(IRigidGeometryCollection* InGC)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

	};

	//
	// Base class for the Game Context Scene. This provides the BodyContainerRegistry, partly for convenience
	// and partly so that we can convert Handles to Objects in the debugger with natvis
	//
	class UE_INTERNAL FRigidScene : public IRigidScene
	{
	public:
		RIGIDPHYSICS_API FRigidScene();
		RIGIDPHYSICS_API virtual ~FRigidScene();

		UE_INTERNAL RIGIDPHYSICS_API virtual IRigidBodyContainer* GetBodyContainer(const FRigidObjectId& InBodyContainerId) const override final;
		UE_INTERNAL RIGIDPHYSICS_API virtual IRigidGeometryCollection* GetGeometryCollection(const FRigidObjectId& InGeometryCollectionId) const override final;

	protected:
		UE_INTERNAL RIGIDPHYSICS_API FRigidBodyContainerRegistry* GetBodyContainerRegistry() const
		{
			return BodyContainerRegistry.Get();
		}

	private:
		TUniquePtr<FRigidBodyContainerRegistry> BodyContainerRegistry;

	};


	// A wrapper around IRigidScene.
	// Exists only to give pointer semantics to TRigidScenePtr.
	template<typename ContextType>
	class UE_INTERNAL TRigidScenePtrImpl
	{
	public:
		using FContext = ContextType;
		using FInterface = IRigidScene;
		using FHandle = FRigidSceneHandle;

		UE_INTERNAL TRigidScenePtrImpl()
			: SceneRaw(nullptr)
		{
		}

		UE_INTERNAL TRigidScenePtrImpl(IRigidScene* InScene)
			: SceneRaw(InScene)
		{
		}

		~TRigidScenePtrImpl()
		{
		}

		void Reset()
		{
			SceneRaw = nullptr;
		}

		bool IsValid() const
		{
			return (SceneRaw != nullptr);
		}

		FRigidSceneHandle GetHandle() const;

		IRigidBodyContainer* GetBodyContainer(const FRigidObjectId& InBodyContainerId) const
		{
			return SceneRaw->GetBodyContainer(InBodyContainerId);
		}

		IRigidGeometryCollection* GetGeometryCollection(const FRigidObjectId& InGeometryCollectionId) const
		{
			return SceneRaw->GetGeometryCollection(InGeometryCollectionId);
		}

		void RegisterModifier(IRigidSceneModifier* Modifier)
		{
			SceneRaw->RegisterModifier(Modifier);
		}

		void UnregisterModifier(IRigidSceneModifier* Modifier)
		{
			SceneRaw->UnregisterModifier(Modifier);
		}

		// Impl in RigidBody.h
		TRigidBodyPtr<FContext> CreateBody(const FRigidDebugName& InName, ERigidMovementType InMovementType);
		void DestroyBody(TRigidBodyPtr<FContext>&& InBody);

		// Impl in RigidGeometryCollection.h
		TRigidGeometryCollectionPtr<FContext> CreateGeometryCollection(const FRigidDebugName& InName, const FSimulationParameters& InParameters);
		void DestroyGeometryCollection(TRigidGeometryCollectionPtr<ContextType>&& InGC);

		bool Query(const FRigidQueryDesc& QueryDesc, TArray<FRigidQueryHit>& OutHits)  const
		{
			return SceneRaw->Query(QueryDesc, OutHits);
		}

		void Tick(float Dt)
		{
			SceneRaw->Tick(Dt);
		}

		UE_INTERNAL IRigidScene* Get() const
		{
			return SceneRaw;
		}

	private:
		IRigidScene* SceneRaw;
	};


	// A handle to a rigid body scene. FRigidSceneHandle is only used in the GameContext
	// because all PhysicsContect use cases (callbacks, modifiers, etc.) will be passed their
	// scene as a TRigidScenePtr.
	class FRigidSceneHandle
	{
	public:
		RIGIDPHYSICS_API FRigidSceneHandle();
		UE_INTERNAL RIGIDPHYSICS_API FRigidSceneHandle(FRigidScene* InScene);

		// Lock the scene on the game thread and return a locked context for use in pinning object handles
		RIGIDPHYSICS_API FRigidContextGameRO LockRO() const;
		RIGIDPHYSICS_API FRigidContextGameRW LockRW() const;

		UE_INTERNAL RIGIDPHYSICS_API void Reset();
		UE_INTERNAL RIGIDPHYSICS_API IRigidScene* Get() const;

		friend bool operator==(const FRigidSceneHandle& L, const FRigidSceneHandle& R) = default;
		friend bool operator!=(const FRigidSceneHandle& L, const FRigidSceneHandle& R) = default;

	private:
		// Impl in RigidContext.h
		template<typename ContextType>
		ContextType Lock() const;

		// NOTE: Always the GT Scene, but never accessed on PT
		FRigidScene* SceneRaw;
#if UE_RIGIDPHYSICS_SCENEHANDLE_SAFTEY_ENABLED
		FRigidSceneWeakPtr SceneWeak;
#endif
	};

	template<typename ContextType>
	FRigidSceneHandle TRigidScenePtrImpl<ContextType>::GetHandle() const
	{
		return SceneRaw->GetHandle();
	}
}

#endif // UE_RIGIDPHYSICS_API_ENABLED