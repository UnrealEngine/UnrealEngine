// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/RigidBody.h"
#include "RigidPhysics/RigidBodyContainer.h"
#include "RigidPhysics/RigidGeometryCollectionHandle.h"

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

		FRigidGeometryCollectionHandle GetHandle() const
		{
			if (GeometryCollectionRaw != nullptr)
			{
				FRigidBodyContainerHandle BodyContainerHandle = GeometryCollectionRaw->GetHandle();
				return FRigidGeometryCollectionHandle(BodyContainerHandle.GetSceneHandle(), BodyContainerHandle.GetId());
			}
			return FRigidGeometryCollectionHandle();
		}

		bool IsInScene() const
		{
			return GeometryCollectionRaw->IsInScene();
		}

		int32 GetNumBodies() const
		{
			return GeometryCollectionRaw->GetNumBodies();
		}

		TRigidBodyPtr<FContext> GetBodyAt(int32 InBodyIndex) const
		{
			return GeometryCollectionRaw->GetBodyAt(InBodyIndex);
		}

		TRigidBodyPtr<FContext> GetBody(const FRigidObjectId& InBodyId) const
		{
			return GeometryCollectionRaw->GetBody(InBodyId);
		}

		UE_INTERNAL IRigidGeometryCollection* Get() const
		{
			return GeometryCollectionRaw;
		}

	private:
		// Pointer to implementation, object depends on Context type
		IRigidGeometryCollection* GeometryCollectionRaw;
	};
}

#endif // UE_RIGIDPHYSICS_API_ENABLED