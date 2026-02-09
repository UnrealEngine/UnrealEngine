// Copyright Epic Games, Inc. All Rights Reserved.
#include "RigidPhysics/RigidGeometryCollectionHandle.h"

#include "RigidPhysics/RigidBodyContainer.h"
#include "RigidPhysics/RigidGeometryCollection.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace UE::Physics
{
	FRigidGeometryCollectionHandle::FRigidGeometryCollectionHandle(const FRigidSceneHandle& InSceneHandle, const FRigidObjectId& InBodyContainerId)
		: BodyContainerHandle(InSceneHandle, InBodyContainerId)
	{
	}

	void FRigidGeometryCollectionHandle::Reset()
	{
		BodyContainerHandle.Reset();
	}

	const FRigidObjectId& FRigidGeometryCollectionHandle::GetId() const
	{
		return BodyContainerHandle.GetId();
	}

	const FRigidSceneHandle FRigidGeometryCollectionHandle::GetSceneHandle() const
	{
		return BodyContainerHandle.GetSceneHandle();
	}

	FRigidBodyContainerHandle FRigidGeometryCollectionHandle::AsBodyContainerHandle() const
	{
		return BodyContainerHandle;
	}

	FRigidGeometryCollectionHandle::operator FRigidBodyContainerHandle() const
	{
		return AsBodyContainerHandle();
	}

	IRigidGeometryCollection* FRigidGeometryCollectionHandle::PinInternal(IRigidBodyContainer* Container) const
	{
		// TODO_CHAOSAPI: Could use checked cast here because a FRigidGeometryCollectionHandle will 
		// always reference a GC or nothing. Currently it will perform an RTTI cast.
		if (Container != nullptr)
		{
			return Container->AsA<IRigidGeometryCollection>();
		}
		return nullptr;
	}
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED