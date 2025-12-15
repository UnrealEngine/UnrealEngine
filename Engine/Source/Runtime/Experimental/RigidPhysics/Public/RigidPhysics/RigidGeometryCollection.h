// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/RigidBody.h"
#include "RigidPhysics/RigidBodyContainer.h"


namespace UE::Physics
{
	// The interface for rigid body containers. There will be several implementations of this API. E.g., synchronous
	// physics, asynchronous physics, immediate physics, remote physics, etc. 
	class UE_INTERNAL IRigidGeometryCollection : public IRigidBodyContainer
	{
	public:
		UE_RIGIDPHYSICS_RIGIDTYPED_DECL(RIGIDPHYSICS_API, IRigidGeometryCollection);

		UE_INTERNAL IRigidGeometryCollection()
		{
		}

		UE_INTERNAL virtual ~IRigidGeometryCollection()
		{
		}

		// TODO_CHAOSAPI: Figure out the public GeometryCollection API!!
		UE_INTERNAL RIGIDPHYSICS_API virtual IRigidBody* GetBodyAt(int32 BodyIndex) const = 0;
	};

	// Utility wrapper around IRigidGeometryCollection that adds Context and allows
	// TRigidGeometryCollectionPtr to have pointer semantics without exposing IRigidGeometryCollection
	template<typename ContextType>
	class UE_INTERNAL TRigidGeometryCollectionPtrImpl
	{
	public:
		using FContext = ContextType;
		using FInterface = IRigidGeometryCollection;
		using FHandle = FRigidGeometryCollectionHandle;
		using FRigidScenePtr = TRigidScenePtr<FContext>;

		UE_INTERNAL TRigidGeometryCollectionPtrImpl(IRigidGeometryCollection* InGeometryCollection)
			: GeometryCollectionRaw(InGeometryCollection)
		{
		}

		UE_INTERNAL TRigidGeometryCollectionPtrImpl(IRigidBodyContainer* InBodyContainer)
			: GeometryCollectionRaw(nullptr)
		{
			if (InBodyContainer != nullptr)
			{
				GeometryCollectionRaw = InBodyContainer->AsA<IRigidGeometryCollection>();
			}
		}

		virtual ~TRigidGeometryCollectionPtrImpl()
		{
		}

		UE_INTERNAL void Reset()
		{
			GeometryCollectionRaw = nullptr;
		}

		UE_INTERNAL bool IsValid() const
		{
			return (GeometryCollectionRaw != nullptr);
		}

		const FRigidTypeId& GetTypeId() const
		{
			return GeometryCollectionRaw->GetTypeId();
		}

		FRigidObjectId GetId() const
		{
			return GeometryCollectionRaw->GetId();
		}

		FRigidGeometryCollectionHandle GetHandle() const;

		bool IsInScene() const
		{
			return GeometryCollectionRaw->IsInScene();
		}

		int32 GetNumBodies() const
		{
			return GeometryCollectionRaw->GetNumBodies();
		}

		// Impl in RigidBody.h
		TRigidBodyPtr<FContext> GetBodyAt(int32 InBodyIndex) const;
		TRigidBodyPtr<FContext> GetBody(const FRigidObjectId& InBodyId) const;

		UE_INTERNAL IRigidGeometryCollection* Get() const
		{
			return GeometryCollectionRaw;
		}

	private:
		// Pointer to implementation, object depends on Context type
		IRigidGeometryCollection* GeometryCollectionRaw;
	};

	// A handle to a GeometryCollection. A GeometryCollection is a type of BodyContainer and the handle
	// is auto-castable to FRigidBodyContainerHandle, but the reverse is more complex.
	//
	// NOTE: If the GeometryCollectionHandle has a valid BodyContainerHandle, it will always reference a GC. 
	// There should be no way to get a GCHandle that contains a non-GC body container handle. This is enforced
	// because the only way to create a FRigidGeometryCollectionHandle is from a TRigidGeometryCollectionPtr.
	// 
	// To safely convert a FRigidBodyContainerHandle to FRigidGeometryCollectionHandle we must go through
	// pointer conversion:
	// 
	//		FRigidBodyContainerHandle BodyContainerHandle = ...;
	//		TRigidGeomatryCollectionPtr<FRigidContextGameRW> GCPtr = BodyContainerHandle.Pin(Context);
	//		FRigidGeometryCollectionHandle GCHandle = GCPtr;
	// 
	// This ensures that we get an empty handle if BodyContainerHandle is not a GC, because the cast from
	// TRigidBodyContainerPtr to TRigidGeometryCollectionPtr will fail and return nullptr.
	//
	class FRigidGeometryCollectionHandle
	{
	public:
		FRigidGeometryCollectionHandle()
		{
		}

		UE_INTERNAL FRigidGeometryCollectionHandle(const FRigidSceneHandle& InSceneHandle, const FRigidObjectId& InBodyContainerId)
			: BodyContainerHandle(InSceneHandle, InBodyContainerId)
		{
		}

		void Reset()
		{
			BodyContainerHandle.Reset();
		}

		const FRigidObjectId& GetId() const
		{
			return BodyContainerHandle.GetId();
		}

		const FRigidSceneHandle GetSceneHandle() const
		{
			return BodyContainerHandle.GetSceneHandle();
		}

		FRigidBodyContainerHandle AsBodyContainerHandle() const
		{
			return BodyContainerHandle;
		}

		operator FRigidBodyContainerHandle() const
		{
			return AsBodyContainerHandle();
		}

		// Convert the handle to a pointer in the specified context
		// Impl in RigidContext.h
		template<typename ContextType>
		TRigidGeometryCollectionPtr<ContextType> Pin(const ContextType& InContext) const;

		friend bool operator==(const FRigidBodyContainerHandle& L, const FRigidBodyContainerHandle& R) = default;
		friend bool operator!=(const FRigidBodyContainerHandle& L, const FRigidBodyContainerHandle& R) = default;

	private:
		FRigidBodyContainerHandle BodyContainerHandle;
	};


	template<typename ContextType>
	FRigidGeometryCollectionHandle TRigidGeometryCollectionPtrImpl<ContextType>::GetHandle() const
	{
		if (GeometryCollectionRaw != nullptr)
		{
			FRigidBodyContainerHandle BodyContainerHandle = GeometryCollectionRaw->GetHandle();
			return FRigidGeometryCollectionHandle(BodyContainerHandle.GetSceneHandle(), BodyContainerHandle.GetId());
		}
		return FRigidGeometryCollectionHandle();
	}

	template<typename ContextType>
	TRigidBodyPtr<ContextType> TRigidGeometryCollectionPtrImpl<ContextType>::GetBodyAt(int32 InBodyIndex) const
	{
		return GeometryCollectionRaw->GetBodyAt(InBodyIndex);
	}

	template<typename ContextType>
	TRigidBodyPtr<ContextType> TRigidGeometryCollectionPtrImpl<ContextType>::GetBody(const FRigidObjectId& InBodyId) const
	{
		return GeometryCollectionRaw->GetBody(InBodyId);
	}

	template<typename ContextType>
	TRigidGeometryCollectionPtr<ContextType> TRigidScenePtrImpl<ContextType>::CreateGeometryCollection(const FRigidDebugName& InName, const FSimulationParameters& InParameters)
	{
		return SceneRaw->CreateGeometryCollection(InName, InParameters);
	}

	template<typename ContextType>
	void TRigidScenePtrImpl<ContextType>::DestroyGeometryCollection(TRigidGeometryCollectionPtr<ContextType>&& InGC)
	{
		SceneRaw->DestroyGeometryCollection(InGC.Get());
		InGC.Reset();
	}
}

#endif // UE_RIGIDPHYSICS_API_ENABLED