// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/RigidLockable.h"
#include "RigidPhysics/RigidLog.h"
#include "RigidPhysics/RigidBody.h"
#include "RigidPhysics/RigidBodyContainer.h"
#include "RigidPhysics/RigidGeometryCollection.h"
#include "RigidPhysics/RigidScene.h"

namespace UE::Physics
{
	// A Context holds a lock (RW or RO) and converts object handles
	// to context-specific object pointers.
	template<ERigidContextType ContextTypeParam, ERigidLockType LockTypeParam>
	class TRigidContext
	{
	public:
		static const ERigidContextType ContextType = ContextTypeParam;
		static const ERigidLockType LockType = LockTypeParam;
		static const bool bWriteEnabled = (LockType == ERigidLockType::ReadWrite);

		using FContext = TRigidContext<ContextType, LockType>;

		UE_INTERNAL TRigidContext(IRigidScene* InScene)
		{
			if (InScene != nullptr)
			{
				InScene->Lock(LockType);
				ScenePtr.Init(InScene);
			}
		}

		~TRigidContext()
		{
			if (ScenePtr.IsValid())
			{
				ScenePtr.Get()->Unlock(LockType);
			}
		}

		bool IsValid() const
		{
			return ScenePtr.IsValid();
		}

		operator bool() const
		{
			return IsValid();
		}

		// Expose Scene API on Context
		const TRigidScenePtrImpl<FContext>* operator->() const requires (!FContext::bWriteEnabled)
		{
			return ScenePtr.operator->();
		}

		TRigidScenePtrImpl<FContext>* operator->() const requires (FContext::bWriteEnabled)
		{
			return ScenePtr.operator->();
		}

		UE_INTERNAL const TRigidScenePtr<FContext>& GetScene() const
		{
			return ScenePtr;
		}

	private:
		TRigidScenePtr<FContext> ScenePtr;
	};


	//
	// Functions below are here to prevent circular dependencies
	//

	template<typename ContextType>
	inline ContextType FRigidSceneHandle::Lock() const
	{
#if UE_RIGIDPHYSICS_SCENEHANDLE_SAFTEY_ENABLED
		// NOTE: In order to support the UE_RIGIDPHYSICS_SCENEHANDLE_SAFTEY_ENABLED=0 optimization
		// SceneHandles cannot be used after the scene has expired. The onus is on the 
		// user to ensure that this is the case, but when we have handle safety
		// enabled we can assert on this. Without the weak pointer, there's no way 
		// to know that the raw pointer held in SceneWrapper points to a deleted object.
		check(SceneRaw == SceneWeak.Pin().Get());
#endif
		return ContextType(SceneRaw);
	}

	template<typename ContextType>
	inline TRigidBodyContainerPtr<ContextType> FRigidBodyContainerHandle::Pin(const ContextType& InContext) const
	{
		// NOTE: we don't use our copy of SceneHandle here (or anywhere!)
		if (InContext.IsValid())
		{
			return InContext.GetScene()->GetBodyContainer(GetId());
		}
		return nullptr;
	}

	template<typename ContextType>
	inline TRigidGeometryCollectionPtr<ContextType> FRigidGeometryCollectionHandle::Pin(const ContextType& InContext) const
	{
		if (InContext.IsValid())
		{
			// TODO_CHAOSAPI: Could use checked cast here because a FRigidGeometryCollectionHandle will 
			// always reference a GC or nothing. Currently it will perform an RTTI cast.
			return BodyContainerHandle.Pin(InContext);
		}
		return nullptr;
	}

	template<typename ContextType>
	inline TRigidBodyPtr<ContextType> FRigidBodyHandle::Pin(const ContextType& InContext) const
	{
		if (InContext.IsValid())
		{
			if (TRigidBodyContainerPtr<ContextType> BodyContainer = BodyContainerHandle.Pin(InContext))
			{
				return BodyContainer->GetBody(GetId());
			}
		}
		return TRigidBodyPtr<ContextType>();
	}
}

#endif // UE_RIGIDPHYSICS_API_ENABLED