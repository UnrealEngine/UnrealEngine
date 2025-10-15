// Copyright Epic Games, Inc. All Rights Reserved.
#include "ChaosRigidPhysicsAsync/RigidFactoryAsync.h"

#include "ChaosRigidPhysicsAsync/RigidBodyAsync.h"
#include "ChaosRigidPhysicsAsync/RigidBodyContainerAsync.h"
#include "ChaosRigidPhysicsAsync/RigidSceneAsync.h"
#include "RigidPhysics/RigidAccessor.h"
#include "RigidPhysics/RigidBody.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace Chaos::Rigids::Async
{
	UE::Physics::FRigidSceneHandle FRigidFactoryAsync::CreateRigidScene(const FRigidSceneSettingsAsync& InSettings)
	{
		// Create a scene and store a hard reference to prevent its destruction
		TSharedPtr<FRigidSceneAsyncGT, ESPMode::ThreadSafe> Scene = MakeShared<FRigidSceneAsyncGT>(InSettings);
		Scenes.Add(Scene);

		Scene->Startup();

		// Return a weak/unlocked reference to the scene
		return UE::Physics::FRigidSceneHandle(Scene);
	}

	UE::Physics::FRigidSceneHandle FRigidFactoryAsync::CreateRigidSceneFromSolver(FPBDRigidsSolver* InSolver)
	{
		// Create a scene and store a hard reference to prevent its destruction
		TSharedPtr<FRigidSceneAsyncGT, ESPMode::ThreadSafe> Scene = MakeShared<FRigidSceneAsyncGT>(InSolver);
		Scenes.Add(Scene);

		Scene->Startup();

		// Return a weak/unlocked reference to the scene
		return UE::Physics::FRigidSceneHandle(Scene);
	}

	void FRigidFactoryAsync::DestroyRigidScene(const UE::Physics::FRigidSceneHandle& InSceneHandle)
	{
		FRigidSceneAsyncGT* Scene = static_cast<FRigidSceneAsyncGT*>(Private::FRigidAccessor::GetIRigidScene(InSceneHandle.LockRW()));

		Scene->Shutdown();

		Scenes.RemoveAll([Scene](const UE::Physics::FRigidSceneSharedPtr& Item) { return !Item.IsValid() || (Item.Get() == Scene); });
	}
}

namespace Chaos::Rigids::Async::Private
{
	class FRigidAccessorAsync
	{
	public:
		static UE::Physics::FRigidSceneHandle CreateSceneFromSolver(FRigidFactoryAsync& InFactory, FPBDRigidsSolver* InSolver)
		{
			return InFactory.CreateRigidSceneFromSolver(InSolver);
		}
	};

	FRigidSceneAsyncGT* GetAsyncScene(const UE::Physics::TRigidScenePtr<UE::Physics::FGameContextRW>& InScenePtr)
	{
		return static_cast<FRigidSceneAsyncGT*>(Private::FRigidAccessor::GetIRigidScene(InScenePtr));
	}

	FRigidBodyContainerAsyncGT* GetAsyncBodyContainer(const UE::Physics::TRigidScenePtr<UE::Physics::FGameContextRW>& InScenePtr)
	{
		if (FRigidSceneAsyncGT* AsyncScene = GetAsyncScene(InScenePtr))
		{
			return static_cast<FRigidBodyContainerAsyncGT*>(AsyncScene->GetRigidBodyContainer(UE::Physics::FRigidBodyContainerId(0)));
		}
		return nullptr;
	}

	FRigidBodyAsyncGT* GetAsyncBody(const UE::Physics::TRigidBodyPtr<UE::Physics::FGameContextRO>& InBodyPtr)
	{
		return static_cast<FRigidBodyAsyncGT*>(Private::FRigidAccessor::GetIRigidBody(InBodyPtr));
	}

	UE::Physics::FRigidSceneHandle CreateSceneFromSolver(FRigidFactoryAsync& InFactory, FPBDRigidsSolver* InSolver)
	{
		check(InSolver != nullptr);
		return FRigidAccessorAsync::CreateSceneFromSolver(InFactory, InSolver);
	}

	UE::Physics::FRigidBodyHandle CreateBodyFromProxy(const UE::Physics::FRigidSceneHandle& InSceneHandle, FSingleParticlePhysicsProxy* InProxy)
	{
		using namespace UE::Physics;
		check(InProxy != nullptr);

		if (TRigidScenePtr<FGameContextRW> ScenePtr = InSceneHandle.LockRW())
		{
			if (FRigidBodyContainerAsyncGT* BodyContainer = GetAsyncBodyContainer(ScenePtr))
			{
				if (FRigidBodyAsyncGT* Body = BodyContainer->CreateRigidBodyForProxy(InProxy))
				{
					return FRigidBodyHandle(FRigidBodyContainerHandle(InSceneHandle, BodyContainer->GetContainerId()), Body->GetBodyId());
				}
			}
		}
		return FRigidBodyHandle();
	}

	FSingleParticlePhysicsProxy* GetProxyFromBody(const UE::Physics::FRigidBodyHandle& InBodyHandle)
	{
		using namespace UE::Physics;

		if (TRigidBodyPtr<FGameContextRO> BodyPtr = InBodyHandle.LockRO())
		{
			if (FRigidBodyAsyncGT* Body = GetAsyncBody(BodyPtr))
			{
				return Body->GetProxy();
			}
		}
		return nullptr;
	}
}

#endif // UE_RIGIDPHYSICS_API_ENABLED