// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/Internal/IRigidGeometryCollection.h"
#include "RigidPhysics/RigidBodyContainer.h"
#include "RigidPhysics/RigidGeometryCollectionHandle.h"
#include "RigidPhysics/RigidObjectPtr.h"

namespace UE::Physics
{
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