// Copyright Epic Games, Inc. All Rights Reserved.
#include "RigidPhysics/RigidScene.h"
#include "RigidPhysics/RigidBody.h"
#include "RigidPhysics/RigidBodyContainer.h"
#include "RigidPhysics/RigidContext.h"
#include "RigidPhysics/RigidGeometryCollection.h"
#include "RigidPhysics/RigidLog.h"
#include "RigidPhysics/RigidSceneSettings.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace UE::Physics
{
	UE_RIGIDPHYSICS_RIGIDTYPED_IMPL(IRigidScene, IRigidLockable);
	UE_RIGIDPHYSICS_RIGIDTYPED_IMPL(IRigidSceneSettings, IRigidTyped);

	FRigidSceneHandle::FRigidSceneHandle()
		: SceneRaw(nullptr)
	{
	}

	FRigidSceneHandle::FRigidSceneHandle(FRigidScene* InScene)
		: SceneRaw(InScene)
#if UE_RIGIDPHYSICS_SCENEHANDLE_SAFTEY_ENABLED
		, SceneWeak(InScene)
#endif
	{
	}

	void FRigidSceneHandle::Reset()
	{
		SceneRaw = nullptr;
#if UE_RIGIDPHYSICS_SCENEHANDLE_SAFTEY_ENABLED
		SceneWeak.Reset();
#endif
	}

	IRigidScene* FRigidSceneHandle::Get() const
	{
		return SceneRaw;
	}

	FRigidContextGameRO FRigidSceneHandle::LockRO() const
	{
		return Lock<FRigidContextGameRO>();
	}

	FRigidContextGameRW FRigidSceneHandle::LockRW() const
	{
		return Lock<FRigidContextGameRW>();
	}

	FRigidScene::FRigidScene()
	{
		// TODO_CHAOSAPI: registry slack should be a parameter
		BodyContainerRegistry = MakeUnique<FRigidBodyContainerRegistry>(10);
	}

	FRigidScene::~FRigidScene()
	{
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

}

#endif // UE_RIGIDPHYSICS_API_ENABLED