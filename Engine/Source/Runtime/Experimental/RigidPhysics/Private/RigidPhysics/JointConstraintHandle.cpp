// Copyright Epic Games, Inc. All Rights Reserved.
#include "RigidPhysics/JointConstraintHandle.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/RigidLog.h"
#include "RigidPhysics/RigidScene.h"

namespace UE::Physics
{
	FJointConstraintHandle::FJointConstraintHandle(const FRigidSceneHandle& InSceneHandle, const FRigidObjectId& InConstraintId)
		: SceneHandle(InSceneHandle)
		, ConstraintId(InConstraintId)
	{
	}

	FRigidSceneHandle FJointConstraintHandle::GetSceneHandle() const
	{
		return SceneHandle;
	}

	const FRigidObjectId& FJointConstraintHandle::GetId() const
	{
		return ConstraintId;
	}

	void FJointConstraintHandle::Reset()
	{
		SceneHandle.Reset();
		ConstraintId.Reset();
	}

	IJointConstraint* FJointConstraintHandle::PinInternal(const IRigidScene* Scene) const
	{
		return Scene->GetJointConstraint(ConstraintId);
	}
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED
