// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RigidPhysics/RigidFwd.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

namespace Chaos
{
	class FPBDRigidsSolver;
	class FSingleParticlePhysicsProxy;
}

namespace Chaos::Rigids::Async::Private
{
	using FRigidAccessor = UE::Physics::Private::FRigidAccessor;
	class FRigidAccessorAsync;
}

namespace Chaos::Rigids::Async
{
	class FRigidSceneSettingsAsync
	{
	public:
		FName SceneName = NAME_None;
		float AsyncDt = (1.0f / 60.0f);
	};

	class FRigidFactoryAsync
	{
	public:
		CHAOSRIGIDPHYSICSASYNC_API UE::Physics::FRigidSceneHandle CreateRigidScene(const FRigidSceneSettingsAsync& InSettings);
		CHAOSRIGIDPHYSICSASYNC_API void DestroyRigidScene(const UE::Physics::FRigidSceneHandle& InSceneHandle);

	private:
		// TODO_CHAOSAPI: Temp until solver is created through new API
		CHAOSRIGIDPHYSICSASYNC_API UE::Physics::FRigidSceneHandle CreateRigidSceneFromSolver(Chaos::FPBDRigidsSolver* InSolver);

		friend class Private::FRigidAccessorAsync;
		TArray<UE::Physics::FRigidSceneSharedPtr> Scenes;
	};
}

// TODO_CHAOSAPI: Temp until solver is created through new API
namespace Chaos::Rigids::Async::Private
{
	// Create a scene for and externally-created solver (simulation proxy)
	UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API UE::Physics::FRigidSceneHandle CreateSceneFromSolver(FRigidFactoryAsync& InFactory, FPBDRigidsSolver* InSolver);

	// Create a body handle for an externally-created single particle proxy
	UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API UE::Physics::FRigidBodyHandle CreateBodyFromProxy(const UE::Physics::FRigidSceneHandle& InSceneHandle, FSingleParticlePhysicsProxy* InProxy);

	// Get the proxy from the body handle
	UE_INTERNAL CHAOSRIGIDPHYSICSASYNC_API FSingleParticlePhysicsProxy* GetProxyFromBody(const UE::Physics::FRigidBodyHandle& InBodyHandle);
}

#endif // UE_RIGIDPHYSICS_API_ENABLED