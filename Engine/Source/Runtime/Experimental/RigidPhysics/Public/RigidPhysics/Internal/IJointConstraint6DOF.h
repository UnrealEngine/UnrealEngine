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

		UE_INTERNAL RIGIDPHYSICS_API virtual FJointConstraintHandle GetHandle() const = 0;
		UE_INTERNAL RIGIDPHYSICS_API FJointConstraint6DOFHandle GetTypedHandle() const;

		UE_INTERNAL RIGIDPHYSICS_API virtual void Activate()
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual void SetBodies(IRigidBody* Body0, IRigidBody* Body1)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual void SetJointTransforms(const FTransform3d& InTransform0, const FTransform3d& InTransform1)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual double GetLinearLimit() const
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return 0;
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual void SetLinearLimit(const double InLinearLimit)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual EJointMotionType GetLinearMotionTypesX() const
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return EJointMotionType::Free;
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual void SetLinearMotionTypesX(EJointMotionType InMotionType)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual EJointMotionType GetLinearMotionTypesY() const
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return EJointMotionType::Free;
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual void SetLinearMotionTypesY(EJointMotionType InMotionType)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual EJointMotionType GetLinearMotionTypesZ() const
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
			return EJointMotionType::Free;
		}

		UE_INTERNAL RIGIDPHYSICS_API virtual void SetLinearMotionTypesZ(EJointMotionType InMotionType)
		{
			RIGIDPHYSICS_API_UNSUPPORTED();
		}
	};
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED
