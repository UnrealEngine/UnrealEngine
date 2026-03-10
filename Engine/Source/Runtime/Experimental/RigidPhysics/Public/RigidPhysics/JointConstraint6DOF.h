// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/Internal/IJointConstraint6DOF.h"
#include "RigidPhysics/JointConstraint.h"
#include "RigidPhysics/JointConstraint6DOFHandle.h"

UE_EXPERIMENTAL(5.8, "The new Chaos API is experimental")
namespace UE::Physics
{
	template <typename ContextType>
	class TJointConstraint6DOFPtrImpl
	{
	public:
		using FContext = ContextType;
		using FInterface = IJointConstraint6DOF;
		using FHandle = FJointConstraint6DOFHandle;

		UE_INTERNAL TJointConstraint6DOFPtrImpl() = default;
		UE_INTERNAL TJointConstraint6DOFPtrImpl(IJointConstraint6DOF* InConstraint)
			: ConstraintRaw(InConstraint)
		{
		}

		// Construct from base class (does a safe downcast)
		UE_INTERNAL TJointConstraint6DOFPtrImpl(IJointConstraint* InConstraint)
			: ConstraintRaw(InConstraint ? InConstraint->AsA<IJointConstraint6DOF>() : nullptr)
		{
		}

		TJointConstraint6DOFPtrImpl(const TJointConstraint6DOFPtrImpl&) = delete;

		TJointConstraint6DOFPtrImpl(TJointConstraint6DOFPtrImpl&& InPtr)
			: ConstraintRaw(InPtr.ConstraintRaw)
		{
			InPtr.ConstraintRaw = nullptr;
		}

		~TJointConstraint6DOFPtrImpl()
		{
			Reset();
		}

		friend bool operator==(const TJointConstraint6DOFPtrImpl&, const TJointConstraint6DOFPtrImpl&) = default;
		friend bool operator!=(const TJointConstraint6DOFPtrImpl&, const TJointConstraint6DOFPtrImpl&) = default;

		bool IsValid() const
		{
			return (ConstraintRaw != nullptr);
		}

		FJointConstraint6DOFHandle GetHandle() const
		{
			if (ConstraintRaw != nullptr)
			{
				return ConstraintRaw->GetTypedHandle();
			}
			return FJointConstraint6DOFHandle();
		}

		void Activate()
		{
			ConstraintRaw->Activate();
		}

		void SetBodies(const TRigidBodyPtr<ContextType>& Body0, const TRigidBodyPtr<ContextType>& Body1) requires CIsGameContext<FContext>
		{
			ConstraintRaw->SetBodies(Body0.Get(), Body1.Get());
		}

		void SetJointTransforms(const FTransform3d& InTransform0, const FTransform3d& InTransform1) requires CIsGameContext<FContext>
		{
			ConstraintRaw->SetJointTransforms(InTransform0, InTransform1);
		}

		double GetLinearLimit() const
		{
			return ConstraintRaw->GetLinearLimit();
		}

		void SetLinearLimit(const double InLinearLimit)
		{
			ConstraintRaw->SetLinearLimit(InLinearLimit);
		}

		EJointMotionType GetLinearMotionTypesX()
		{
			return ConstraintRaw->GetLinearMotionTypesX();
		}

		void SetLinearMotionTypesX(const EJointMotionType InMotionType)
		{
			ConstraintRaw->SetLinearMotionTypesX(InMotionType);
		}

		EJointMotionType GetLinearMotionTypesY()
		{
			return ConstraintRaw->GetLinearMotionTypesY();
		}

		void SetLinearMotionTypesY(const EJointMotionType InMotionType)
		{
			ConstraintRaw->SetLinearMotionTypesY(InMotionType);
		}

		EJointMotionType GetLinearMotionTypesZ()
		{
			return ConstraintRaw->GetLinearMotionTypesZ();
		}

		void SetLinearMotionTypesZ(const EJointMotionType InMotionType)
		{
			ConstraintRaw->SetLinearMotionTypesZ(InMotionType);
		}

		UE_INTERNAL void Reset()
		{
			ConstraintRaw = nullptr;
		}

		UE_INTERNAL const FRigidTypeId& GetTypeId() const
		{
			return ConstraintRaw->GetTypeId();
		}

		UE_INTERNAL IJointConstraint6DOF* Get() const
		{
			return ConstraintRaw;
		}
	private:
		IJointConstraint6DOF* ConstraintRaw = nullptr;
	};
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED
