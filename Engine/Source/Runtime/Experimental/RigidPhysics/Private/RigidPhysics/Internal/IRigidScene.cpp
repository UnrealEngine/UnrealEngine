// Copyright Epic Games, Inc. All Rights Reserved.
#include "RigidPhysics/Internal/IRigidScene.h"

#include "RigidPhysics/RigidBodyContainer.h"
#include "RigidPhysics/RigidGeometryCollection.h"
#include "RigidPhysics/RigidLog.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace UE::Physics
{
	UE_RIGIDPHYSICS_RIGIDTYPED_IMPL(IRigidScene, IRigidLockable);

	FRigidScene::FRigidScene()
	{
		// TODO_CHAOSAPI: registry slack should be a parameter
		BodyContainerRegistry = MakeUnique<FRigidBodyContainerRegistry>(10);
		JointConstraintRegistry = MakeUnique<FJointConstraintRegistry>(10);
	}

	IRigidBodyContainer* FRigidScene::GetBodyContainer(const FRigidObjectId& InBodyContainerId) const
	{
		return BodyContainerRegistry->FindObject(InBodyContainerId);
	}

	IRigidGeometryCollection* FRigidScene::GetGeometryCollection(const FRigidObjectId& InGeometryCollectionId) const
	{
		if (IRigidBodyContainer* BodyContainer = BodyContainerRegistry->FindObject(InGeometryCollectionId))
		{
			return BodyContainer->AsA<IRigidGeometryCollection>();
		}
		return nullptr;
	}

	void FRigidScene::DestructScene()
	{
		BodyContainerRegistry.Reset();
		JointConstraintRegistry.Reset();
	}

	FRigidBodyContainerRegistry* FRigidScene::GetBodyContainerRegistry() const
	{
		return BodyContainerRegistry.Get();
	}

	FJointConstraintRegistry* FRigidScene::GetJointConstraintRegistry() const
	{
		return JointConstraintRegistry.Get();
	}
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED
