// Copyright Epic Games, Inc. All Rights Reserved.
#include "RigidPhysics/RigidBodyHandle.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/RigidScene.h"

namespace UE::Physics
{
	FRigidBodyHandle::FRigidBodyHandle(const FRigidSceneId& InSceneId, const FRigidObjectId& InBodyId)
		: BodyId(InBodyId)
		, SceneId(InSceneId)
	{
	}

	const FRigidObjectId& FRigidBodyHandle::GetId() const
	{
		return BodyId;
	}

	const FRigidSceneId& FRigidBodyHandle::GetSceneId() const
	{
		return SceneId;
	}

	void FRigidBodyHandle::Reset()
	{
		SceneId.Reset();
		BodyId.Reset();
	}

	IRigidBody* FRigidBodyHandle::PinInternal(const IRigidScene* Scene) const
	{
		return Scene->GetBody(GetId());
	}
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED
