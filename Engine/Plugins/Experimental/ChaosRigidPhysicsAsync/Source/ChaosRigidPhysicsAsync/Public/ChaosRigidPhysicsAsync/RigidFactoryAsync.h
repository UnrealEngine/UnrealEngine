// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "RigidPhysics/RigidScene.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

namespace Chaos
{
	class FPBDRigidsSolver;
	class FSingleParticlePhysicsProxy;
}

namespace Chaos::Rigids::Async
{
	class FRigidSceneSettingsAsync
	{
	public:
		float AsyncDt = (1.0f / 60.0f);
	};

	class FRigidFactoryAsync : public UE::Physics::IRigidSceneFactory
	{
	public:
		FRigidFactoryAsync();
		virtual ~FRigidFactoryAsync();

		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API virtual UE::Physics::FRigidSceneHandle CreateScene(const UE::Physics::FRigidDebugName& InName) override final;
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API virtual void DestroyScene(const UE::Physics::FRigidSceneHandle& InSceneHandle) override final;

		// TODO_CHAOSAPI: Temp until solver is created through new API
		UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API UE::Physics::IRigidScene* CreateSceneFromSolver(Chaos::FPBDRigidsSolver* InSolver);

	private:
		TArray<UE::Physics::IRigidScene*> Scenes;
	};
}

#endif // UE_RIGIDPHYSICS_API_ENABLED