// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "Math/Transform.h"
#include "RigidPhysics/JointConstraint.h"
#include "RigidPhysics/JointConstraint6DOFHandle.h"

namespace UE::Physics
{
	class UE_INTERNAL IJointConstraint6DOF : public IJointConstraint
	{
	public:
		UE_RIGIDPHYSICS_RIGIDTYPED_DECL(RIGIDPHYSICS_API, IJointConstraint6DOF);

		IJointConstraint6DOF() = default;
		virtual ~IJointConstraint6DOF() = default;

		UE_INTERNAL virtual FJointConstraintHandle GetHandle() const = 0;
		UE_INTERNAL RIGIDPHYSICS_API FJointConstraint6DOFHandle GetTypedHandle() const;

		UE_INTERNAL RIGIDPHYSICS_API virtual void Activate();

		UE_INTERNAL RIGIDPHYSICS_API virtual void SetBodies(IRigidBody* Body0, IRigidBody* Body1);

		UE_INTERNAL RIGIDPHYSICS_API virtual void SetJointTransforms(const FTransform3d& InTransform0, const FTransform3d& InTransform1);

		UE_INTERNAL RIGIDPHYSICS_API virtual double GetLinearLimit() const;
		UE_INTERNAL RIGIDPHYSICS_API virtual void SetLinearLimit(const double InLinearLimit);

		UE_INTERNAL RIGIDPHYSICS_API virtual EJointMotionType GetLinearMotionTypesX() const;
		UE_INTERNAL RIGIDPHYSICS_API virtual void SetLinearMotionTypesX(EJointMotionType InMotionType);

		UE_INTERNAL RIGIDPHYSICS_API virtual EJointMotionType GetLinearMotionTypesY() const;
		UE_INTERNAL RIGIDPHYSICS_API virtual void SetLinearMotionTypesY(EJointMotionType InMotionType);

		UE_INTERNAL RIGIDPHYSICS_API virtual EJointMotionType GetLinearMotionTypesZ() const;
		UE_INTERNAL RIGIDPHYSICS_API virtual void SetLinearMotionTypesZ(EJointMotionType InMotionType);
	};
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED
