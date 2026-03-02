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

	void IJointConstraint6DOF::Activate()
	{
		RIGIDPHYSICS_API_UNSUPPORTED();
	}

	void IJointConstraint6DOF::SetBodies(IRigidBody* Body0, IRigidBody* Body1)
	{
		RIGIDPHYSICS_API_UNSUPPORTED();
	}

	void IJointConstraint6DOF::SetJointTransforms(const FTransform3d& InTransform0, const FTransform3d& InTransform1)
	{
		RIGIDPHYSICS_API_UNSUPPORTED();
	}

	double IJointConstraint6DOF::GetLinearLimit() const
	{
		RIGIDPHYSICS_API_UNSUPPORTED();
		return 0;
	}

	void IJointConstraint6DOF::SetLinearLimit(const double InLinearLimit)
	{
		RIGIDPHYSICS_API_UNSUPPORTED();
	}

	EJointMotionType IJointConstraint6DOF::GetLinearMotionTypesX() const
	{
		RIGIDPHYSICS_API_UNSUPPORTED();
		return EJointMotionType::Free;
	}

	void IJointConstraint6DOF::SetLinearMotionTypesX(EJointMotionType InMotionType)
	{
		RIGIDPHYSICS_API_UNSUPPORTED();
	}

	EJointMotionType IJointConstraint6DOF::GetLinearMotionTypesY() const
	{
		RIGIDPHYSICS_API_UNSUPPORTED();
		return EJointMotionType::Free;
	}

	void IJointConstraint6DOF::SetLinearMotionTypesY(EJointMotionType InMotionType)
	{
		RIGIDPHYSICS_API_UNSUPPORTED();
	}

	EJointMotionType IJointConstraint6DOF::GetLinearMotionTypesZ() const
	{
		RIGIDPHYSICS_API_UNSUPPORTED();
		return EJointMotionType::Free;
	}

	void IJointConstraint6DOF::SetLinearMotionTypesZ(EJointMotionType InMotionType)
	{
		RIGIDPHYSICS_API_UNSUPPORTED();
	}
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED
