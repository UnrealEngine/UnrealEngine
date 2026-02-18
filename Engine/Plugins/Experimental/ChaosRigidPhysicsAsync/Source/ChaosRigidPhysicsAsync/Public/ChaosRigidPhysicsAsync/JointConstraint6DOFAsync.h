// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once 

#include "ChaosRigidPhysicsAsync/RigidFwdAsync.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/JointConstraint6DOF.h"

namespace Chaos
{
	class FJointConstraint;
} // namespace Chaos

namespace Chaos::Rigids::Async
{
	class UE_INTERNAL FJointConstraint6DOFAsyncGT : public UE::Physics::IJointConstraint6DOF
	{
		using EJointMotionType = UE::Physics::EJointMotionType;
		using IRigidBody = UE::Physics::IRigidBody;

	public:
		UE_RIGIDPHYSICS_RIGIDTYPED_DECL(CHAOSRIGIDPHYSICSASYNC_API, FJointConstraint6DOFAsyncGT);

		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API FJointConstraint6DOFAsyncGT(FRigidSceneAsyncGT* InScene);
		UE_INTERNAL virtual ~FJointConstraint6DOFAsyncGT();

		UE_INTERNAL virtual FJointConstraintHandle GetHandle() const override final;

		UE_INTERNAL virtual void Activate() override final;
		UE_INTERNAL virtual void SetBodies(IRigidBody* Body0, IRigidBody* Body1) override final;
		UE_INTERNAL virtual void SetJointTransforms(const FTransform3d& InTransform0, const FTransform3d& InTransform1) override final;

		UE_INTERNAL virtual double GetLinearLimit() const override final;
		UE_INTERNAL virtual void SetLinearLimit(const double InLinearLimit) override final;

		UE_INTERNAL virtual EJointMotionType GetLinearMotionTypesX() const override final;
		UE_INTERNAL virtual void SetLinearMotionTypesX(const EJointMotionType InMotionType) override final;

		UE_INTERNAL virtual EJointMotionType GetLinearMotionTypesY() const override final;
		UE_INTERNAL virtual void SetLinearMotionTypesY(const EJointMotionType InMotionType) override final;

		UE_INTERNAL virtual EJointMotionType GetLinearMotionTypesZ() const override final;
		UE_INTERNAL virtual void SetLinearMotionTypesZ(const EJointMotionType InMotionType) override final;

		UE_INTERNAL void SetId(const FRigidObjectId& InId);
		UE_INTERNAL Chaos::FJointConstraint* GetJointConstraint();
		UE_INTERNAL const Chaos::FJointConstraint* GetJointConstraint() const;

	private:
		UE::Physics::FRigidObjectId ConstraintId;
		FRigidSceneAsyncGT* Scene = nullptr;
		Chaos::FJointConstraint* Constraint = nullptr;
	};

	class UE_INTERNAL FJointConstraint6DOFAsyncPT : public UE::Physics::IJointConstraint6DOF
	{
		using EJointMotionType = UE::Physics::EJointMotionType;

	public:
		UE_RIGIDPHYSICS_RIGIDTYPED_DECL(CHAOSRIGIDPHYSICSASYNC_API, FJointConstraint6DOFAsyncPT);

		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API FJointConstraint6DOFAsyncPT(const FJointConstraintHandle& InHandle, FRigidSceneAsyncPT* InScene, Chaos::FJointConstraint* InConstraint);
		UE_INTERNAL virtual ~FJointConstraint6DOFAsyncPT() = default;

		UE_INTERNAL virtual FJointConstraintHandle GetHandle() const override final;

		UE_INTERNAL virtual double GetLinearLimit() const override final;
		UE_INTERNAL virtual void SetLinearLimit(const double InLinearLimit) override final;

		UE_INTERNAL virtual EJointMotionType GetLinearMotionTypesX() const override final;
		UE_INTERNAL virtual void SetLinearMotionTypesX(const EJointMotionType InMotionType) override final;

		UE_INTERNAL virtual EJointMotionType GetLinearMotionTypesY() const override final;
		UE_INTERNAL virtual void SetLinearMotionTypesY(const EJointMotionType InMotionType) override final;

		UE_INTERNAL virtual EJointMotionType GetLinearMotionTypesZ() const override final;
		UE_INTERNAL virtual void SetLinearMotionTypesZ(const EJointMotionType InMotionType) override final;

	private:
		FJointConstraintHandle Handle;
		FRigidSceneAsyncPT* Scene = nullptr;
		Chaos::FJointConstraint* Constraint = nullptr;
	};
} // namespace Chaos::Rigids::Async

#endif // UE_RIGIDPHYSICS_API_ENABLED
