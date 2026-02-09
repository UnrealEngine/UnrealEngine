// Copyright Epic Games, Inc. All Rights Reserved.
#include "RigidPhysics/RigidBodyHandle.h"

#include "RigidPhysics/RigidBodyContainer.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace UE::Physics
{
	FRigidBodyHandle::FRigidBodyHandle(const FRigidBodyContainerHandle& InBodyContainerHandle, const FRigidObjectId& InBodyId)
		: BodyId(InBodyId)
		, BodyContainerHandle(InBodyContainerHandle)
	{
	}

	const FRigidObjectId& FRigidBodyHandle::GetId() const
	{
		return BodyId;
	}

	const FRigidBodyContainerHandle& FRigidBodyHandle::GetContainerHandle() const
	{
		return BodyContainerHandle;
	}

	void FRigidBodyHandle::Reset()
	{
		BodyContainerHandle.Reset();
		BodyId.Reset();
	}

	IRigidBody* FRigidBodyHandle::PinInternal(const IRigidBodyContainer* Container) const
	{
		return Container->GetBody(GetId());
	}
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED