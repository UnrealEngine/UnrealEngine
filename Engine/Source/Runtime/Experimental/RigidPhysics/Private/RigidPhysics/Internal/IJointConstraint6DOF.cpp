// Copyright Epic Games, Inc. All Rights Reserved.
#include "RigidPhysics/Internal/IJointConstraint6DOF.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/RigidLog.h"

namespace UE::Physics
{
	UE_RIGIDPHYSICS_RIGIDTYPED_IMPL(IJointConstraint6DOF, IJointConstraint);

	FJointConstraint6DOFHandle IJointConstraint6DOF::GetTypedHandle() const
	{
		return FJointConstraint6DOFHandle(GetHandle());
	}
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED
