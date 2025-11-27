// Copyright Epic Games, Inc. All Rights Reserved.
#include "ChaosRigidPhysicsAsync/RigidFactoryAsync.h"

#include "ChaosRigidPhysicsAsync/RigidBodyAsync.h"
#include "ChaosRigidPhysicsAsync/RigidBodyContainerAsync.h"
#include "ChaosRigidPhysicsAsync/RigidSceneAsync.h"
#include "RigidPhysics/RigidBody.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace Chaos::Rigids::Async
{
	FRigidFactoryAsync::FRigidFactoryAsync()
	{

	}

	FRigidFactoryAsync::~FRigidFactoryAsync()
	{
		// Make sure all scenes were destroyed
		UE_RIGIDPHYSICS_CHECK(Scenes.IsEmpty());
	}

	UE::Physics::FRigidSceneHandle FRigidFactoryAsync::CreateScene(const UE::Physics::FRigidDebugName& InName)
	{
		using namespace UE::Physics;

		FRigidSceneSettingsAsync Settings;

		// Create a scene and store a hard reference to prevent its destruction
		FRigidSceneAsyncGT* Scene = new FRigidSceneAsyncGT(InName, Settings);
		Scenes.Add(Scene);

		Scene->Startup();

		return FRigidSceneHandle(Scene);
	}

	UE::Physics::IRigidScene* FRigidFactoryAsync::CreateSceneFromSolver(FPBDRigidsSolver* InSolver)
	{
		using namespace UE::Physics;

		FRigidSceneAsyncGT* Scene = new FRigidSceneAsyncGT(FRigidDebugName::Make(*InSolver->GetDebugName().ToString()), InSolver);
		Scenes.Add(Scene);

		Scene->Startup();

		return Scene;
	}

	void FRigidFactoryAsync::DestroyScene(const UE::Physics::FRigidSceneHandle& InSceneHandle)
	{
		using namespace UE::Physics;

		if (IRigidScene* Scene = InSceneHandle.Get())
		{
			if (FRigidSceneAsyncGT* SceneGT = Scene->AsA<FRigidSceneAsyncGT>())
			{
				check(Scenes.Contains(SceneGT));
			
				SceneGT->Shutdown();

				Scenes.Remove(SceneGT);

				delete SceneGT;
			}
		}
	}
}

#endif // UE_RIGIDPHYSICS_API_ENABLED