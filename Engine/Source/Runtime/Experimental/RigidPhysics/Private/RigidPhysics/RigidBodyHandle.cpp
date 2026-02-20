// Copyright Epic Games, Inc. All Rights Reserved.
#include "RigidPhysics/RigidBodyHandle.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/RigidScene.h"

namespace UE::Physics
{
	FRigidBodyHandle::FRigidBodyHandle(const FRigidSceneHandle& InSceneHandle, const FRigidObjectId& InBodyId)
		: BodyId(InBodyId)
		, SceneHandle(InSceneHandle)
	{
	}

	const FRigidObjectId& FRigidBodyHandle::GetId() const
	{
		return BodyId;
	}

	void FRigidBodyHandle::Reset()
	{
		SceneHandle.Reset();
		BodyId.Reset();
	}

	IRigidBody* FRigidBodyHandle::PinInternal(const IRigidScene* Scene) const
	{
		return Scene->GetBody(GetId());
	}
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED
