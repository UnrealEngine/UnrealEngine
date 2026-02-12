// Copyright Epic Games, Inc. All Rights Reserved.
#include "RigidPhysics/Internal/IRigidBodyContainer.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace UE::Physics
{
	UE_RIGIDPHYSICS_RIGIDTYPED_IMPL(IRigidBodyContainer, IRigidTyped);

	FRigidBodyContainer::FRigidBodyContainer()
	{
		// TODO_CHAOSAPI: Make slack a parameter
		BodyRegistry = MakeUnique<FRigidBodyRegistry>(10);
	}

	IRigidBody* FRigidBodyContainer::GetBody(const FRigidObjectId& InBodyId) const
	{
		return BodyRegistry->FindObject(InBodyId);
	}

	FRigidBodyRegistry* FRigidBodyContainer::GetBodyRegistry() const
	{
		return BodyRegistry.Get();
	}
} // namespace UE::Physics

#endif // UE_RIGIDPHYSICS_API_ENABLED
