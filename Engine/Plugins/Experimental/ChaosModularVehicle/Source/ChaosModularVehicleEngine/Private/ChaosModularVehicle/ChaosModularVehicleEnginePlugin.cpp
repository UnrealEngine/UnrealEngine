// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosModularVehicle/ChaosModularVehicleEnginePlugin.h"

#include "Modules/ModuleManager.h"
#include "ChaosModularVehicle/ChaosSimModuleManager.h"
#include "ChaosModularVehicle/ChaosSimModuleManagerAsyncCallback.h"
#include "ChaosModularVehicle/ModularVehicleBaseComponent.h"
#include "Physics/NetworkPhysicsComponent.h"
#include "Physics/NetworkPhysicsSnapshot.h"
#include "PhysicsPublic.h"

class FChaosModularVehicleEnginePlugin : public IChaosModularVehicleEnginePlugin
{
  public:
	/** IModuleInterface implementation */

	virtual void StartupModule() override
	{
		check(GConfig);
		OnPhysSceneInitHandle = FPhysicsDelegates::OnPhysSceneInit.AddRaw(this, &FChaosModularVehicleEnginePlugin::PhysSceneInit);
		OnPhysSceneTermHandle = FPhysicsDelegates::OnPhysSceneTerm.AddRaw(this, &FChaosModularVehicleEnginePlugin::PhysSceneTerm);

		// Every process registers the type before networking starts, so that a client can decode a snapshot record
		// before the vehicle's component exists. The names are the StaticStruct()->GetName() of the states and inputs types.
		UE::NetworkPhysics::RegisterSnapshotDataType(TEXT("NetworkModularVehicleStates"), TEXT("NetworkModularVehicleInputs")
			, MakeUnique<TNetworkPhysicsDataHelper<FNetworkModularVehicleStates, /*bLegacyData*/ true>>()
			, MakeUnique<TNetworkPhysicsDataHelper<FNetworkModularVehicleInputs, /*bLegacyData*/ true>>()
			, [](const UActorComponent* Component) -> uint8
			{
				const UModularVehicleBaseComponent* VehicleComponent = Cast<UModularVehicleBaseComponent>(Component);
				return VehicleComponent ? static_cast<uint8>(VehicleComponent->InputQuantizationType) : 0;
			}
			, /*bReplicateMovement*/ true
			, &FNetworkModularVehicleInputs::GetRelayLayoutHash);
	}

	virtual void ShutdownModule() override
	{
		UE::NetworkPhysics::UnregisterSnapshotDataType(TEXT("NetworkModularVehicleStates"), TEXT("NetworkModularVehicleInputs"));
		FPhysicsDelegates::OnPhysSceneInit.Remove(OnPhysSceneInitHandle);
		FPhysicsDelegates::OnPhysSceneTerm.Remove(OnPhysSceneTermHandle);
	}

	void PhysSceneInit(FPhysScene* PhysScene)
	{
		new FChaosSimModuleManager(PhysScene);
	}

	void PhysSceneTerm(FPhysScene* PhysScene)
	{
		FChaosSimModuleManager* VehicleManager = FChaosSimModuleManager::GetManagerFromScene(PhysScene);
		if (VehicleManager != nullptr)
		{
			VehicleManager->DetachFromPhysScene(PhysScene);
			delete VehicleManager;
			VehicleManager = nullptr;
		}
	}

	FDelegateHandle OnPhysSceneInitHandle;
	FDelegateHandle OnPhysSceneTermHandle;

};

IMPLEMENT_MODULE(FChaosModularVehicleEnginePlugin, ChaosModularVehicleEngine)
