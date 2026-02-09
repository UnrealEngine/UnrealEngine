// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/RigidLockable.h"
#include "RigidPhysics/RigidLog.h"
#include "RigidPhysics/RigidObjectId.h"
#include "RigidPhysics/RigidObjectPtr.h"
#include "RigidPhysics/RigidSceneHandle.h"
#include "RigidPhysics/RigidTyped.h"
#include "Templates/SharedPointer.h"


namespace UE::Physics
{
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

		FRigidSceneHandle GetHandle() const
		{
			return SceneRaw->GetHandle();
		}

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

		TRigidBodyPtr<FContext> CreateBody(const FRigidDebugName& InName, ERigidMovementType InMovementType)
		{
			return SceneRaw->CreateBody(InName, InMovementType);
		}

		void DestroyBody(TRigidBodyPtr<FContext>&& InBody)
		{
			if (InBody.IsValid())
			{
				SceneRaw->DestroyBody(InBody.Get());
				InBody.Reset();
			}
		}

		TRigidGeometryCollectionPtr<FContext> CreateGeometryCollection(const FRigidDebugName& InName, const FSimulationParameters& InParameters)
		{
			return SceneRaw->CreateGeometryCollection(InName, InParameters);
		}

		void DestroyGeometryCollection(TRigidGeometryCollectionPtr<ContextType>&& InGC)
		{
			SceneRaw->DestroyGeometryCollection(InGC.Get());
			InGC.Reset();
		}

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
}

#endif // UE_RIGIDPHYSICS_API_ENABLED