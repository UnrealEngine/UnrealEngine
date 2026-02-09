// Copyright Epic Games, Inc. All Rights Reserved.
#include "RigidPhysics/RigidBodyContainerHandle.h"

#include "RigidPhysics/RigidScene.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace UE::Physics
{
	FRigidBodyContainerHandle::FRigidBodyContainerHandle(const FRigidSceneHandle& InSceneHandle, const FRigidObjectId& InBodyContainerId)
		: BodyContainerId(InBodyContainerId)
		, SceneHandle(InSceneHandle)
	{
	}

	void FRigidBodyContainerHandle::Reset()
	{
		BodyContainerId.Reset();
		SceneHandle.Reset();
	}

	const FRigidObjectId& FRigidBodyContainerHandle::GetId() const
	{
		return BodyContainerId;
	}

	const FRigidSceneHandle FRigidBodyContainerHandle::GetSceneHandle() const
	{
		return SceneHandle;
	}

	IRigidBodyContainer* FRigidBodyContainerHandle::PinInternal(const IRigidScene* InScene) const
	{
		return InScene->GetBodyContainer(GetId());
	}
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED