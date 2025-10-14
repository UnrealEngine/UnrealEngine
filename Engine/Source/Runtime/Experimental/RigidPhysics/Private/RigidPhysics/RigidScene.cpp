// Copyright Epic Games, Inc. All Rights Reserved.
#include "RigidPhysics/RigidScene.h"
#include "RigidPhysics/RigidBody.h"
#include "RigidPhysics/RigidBodyContainer.h"
#include "RigidPhysics/RigidLog.h"

#if UE_RIGIDPHYSICS_API_ENABLED

DEFINE_LOG_CATEGORY(LogChaosRB);

namespace UE::Physics
{
	template class TGameContext<EContextLockType::None>;
	template class TGameContext<EContextLockType::ReadOnly>;
	template class TGameContext<EContextLockType::ReadWrite>;

	IRigidScene::IRigidScene()
	{
	}

	IRigidScene::~IRigidScene()
	{
	}


	IRigidBodyContainer::IRigidBodyContainer(const FRigidBodyContainerTypeId& InTypeId)
		: TypeId(InTypeId)
	{
	}

	IRigidBodyContainer::~IRigidBodyContainer()
	{
	}

	const FRigidBodyContainerTypeId& IRigidBodyContainer::GetTypeId() const
	{
		return TypeId;
	}

	bool IRigidBodyContainer::IsCastableTo(const FRigidBodyContainerTypeId& InTypeId) const
	{
		return GetTypeId() == InTypeId;
	}


	IRigidBody::IRigidBody()
	{
	}

	IRigidBody::~IRigidBody()
	{
	}
}

#endif // UE_RIGIDPHYSICS_API_ENABLED