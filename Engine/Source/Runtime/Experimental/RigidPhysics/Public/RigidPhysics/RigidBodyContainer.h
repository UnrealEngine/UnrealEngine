// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/RigidLog.h"
#include "RigidPhysics/RigidObjectId.h"
#include "RigidPhysics/RigidObjectPtr.h"
#include "RigidPhysics/RigidObjectRegistry.h"
#include "RigidPhysics/RigidScene.h"
#include "RigidPhysics/RigidTyped.h"

namespace UE::Physics
{
	// The interface for rigid body containers. There will be several implementations of this API. E.g., synchronous
	// physics, asynchronous physics, immediate physics, remote physics, etc. 
	class UE_INTERNAL IRigidBodyContainer : public IRigidTyped
	{
	public:
		UE_RIGIDPHYSICS_RIGIDTYPED_DECL(RIGIDPHYSICS_API, IRigidBodyContainer);

		UE_INTERNAL IRigidBodyContainer()
		{
		}

		UE_INTERNAL virtual ~IRigidBodyContainer()
		{
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual FRigidBodyContainerHandle GetHandle() const = 0;

		UE_INTERNAL RIGIDPHYSICS_API virtual int32 GetNumBodies() const = 0;

		UE_INTERNAL RIGIDPHYSICS_API virtual IRigidBody* GetBody(const FRigidObjectId& InBodyId) const = 0;

		//
		// Below here is GT only. See if we can separate the Game and SimCallback APIs
		//

		UE_INTERNAL RIGIDPHYSICS_API virtual void SetId(const FRigidObjectId& InBodyId)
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

	};

	class UE_INTERNAL FRigidBodyContainer : public IRigidBodyContainer
	{
	public:
		UE_INTERNAL RIGIDPHYSICS_API FRigidBodyContainer();
		UE_INTERNAL RIGIDPHYSICS_API virtual ~FRigidBodyContainer();

		UE_INTERNAL RIGIDPHYSICS_API virtual IRigidBody* GetBody(const FRigidObjectId& InBodyId) const override final;

	protected:
		FRigidBodyRegistry* GetBodyRegistry() const
		{
			return BodyRegistry.Get();
		}

	private:
		TUniquePtr<FRigidBodyRegistry> BodyRegistry;
	};

	// Utility wrapper around IRigidBodyContainer that adds Context and allows
	// TRigidBodyContainerPtr to have pointer semantics without exposing IRigidBodyContainer
	template<typename ContextType>
	class UE_INTERNAL TRigidBodyContainerPtrImpl
	{
	public:
		using FContext = ContextType;
		using FInterface = IRigidBodyContainer;
		using FHandle = FRigidBodyContainerHandle;
		using FRigidScenePtr = TRigidScenePtr<FContext>;

		UE_INTERNAL TRigidBodyContainerPtrImpl(IRigidBodyContainer* InBodyContainer)
			: BodyContainerRaw(InBodyContainer)
		{
		}

		virtual ~TRigidBodyContainerPtrImpl()
		{
		}

		UE_INTERNAL void Reset()
		{
			BodyContainerRaw = nullptr;
		}

		UE_INTERNAL bool IsValid() const
		{
			return (BodyContainerRaw != nullptr);
		}

		const FRigidTypeId& GetTypeId() const
		{
			return BodyContainerRaw->GetTypeId();
		}

		FRigidObjectId GetId() const
		{
			return BodyContainerRaw->GetId();
		}

		FRigidBodyContainerHandle GetHandle() const;

		bool IsInScene() const
		{
			return BodyContainerRaw->IsInScene();
		}

		int32 GetNumBodies() const
		{
			return BodyContainerRaw->GetNumBodies();
		}

		// Impl in RigidBody.h
		TRigidBodyPtr<FContext> GetBody(const FRigidObjectId& InBodyId) const;
		TRigidBodyPtr<FContext> CreateBody(const FRigidDebugName& InName, ERigidMovementType InMovementType) const;
		void DestroyBody(TRigidBodyPtr<FContext>&& InBodyPtr);

		UE_INTERNAL IRigidBodyContainer* Get() const
		{
			return BodyContainerRaw;
		}

	private:
		// Pointer to implementation, object depends on Context type
		IRigidBodyContainer* BodyContainerRaw;
	};


	class FRigidBodyContainerHandle
	{
	public:
		FRigidBodyContainerHandle()
		{
		}

		UE_INTERNAL FRigidBodyContainerHandle(const FRigidSceneHandle& InSceneHandle, const FRigidObjectId& InBodyContainerId)
			: BodyContainerId(InBodyContainerId)
			, SceneHandle(InSceneHandle)
		{
		}

		void Reset()
		{
			BodyContainerId.Reset();
			SceneHandle.Reset();
		}

		const FRigidObjectId& GetId() const
		{
			return BodyContainerId;
		}

		// NOTE: We don't really need the scene handle because it is provided by the Context
		// in Pin(). It is only needed for the debugger visualizers (see RigidPhysics.natvis).
		// TODO_CHAOSAPI: Consider making SceneHandle shipping only
		const FRigidSceneHandle GetSceneHandle() const
		{
			return SceneHandle;
		}

		// Convert the handle to a pointer in the specified context
		// Impl in RigidContext.h
		template<typename ContextType>
		TRigidBodyContainerPtr<ContextType> Pin(const ContextType& InContext) const;

		friend bool operator==(const FRigidBodyContainerHandle& L, const FRigidBodyContainerHandle& R) = default;
		friend bool operator!=(const FRigidBodyContainerHandle& L, const FRigidBodyContainerHandle& R) = default;

	private:
		FRigidObjectId BodyContainerId;
		FRigidSceneHandle SceneHandle;
	};

	template<typename ContextType>
	FRigidBodyContainerHandle TRigidBodyContainerPtrImpl<ContextType>::GetHandle() const
	{
		return BodyContainerRaw->GetHandle();
	}
}

#endif // UE_RIGIDPHYSICS_API_ENABLED