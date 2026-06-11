// Copyright Epic Games, Inc. All Rights Reserved.

#include "NetworkPhysicsSettingsEntityComponent.h"

#include "MeshEntityComponent.h"
#include "RigidPhysicsCore/RigidBody/VerseRigidBody.h"

#include "SceneGraph.network_physics_settings_component.gen.ipp"

namespace verse {

	NETWORK_PHYSICS_SETTINGS_COMPONENT_IMPL()

	network_physics_settings_component::network_physics_settings_component(){}

	void network_physics_settings_component::OnBeginSimulationInternal()
	{
		Super::OnBeginSimulationInternal();

		if (!IsValid(Entity.Get()))
		{
			return;
		}

		// Check if our Entity has a valid mesh_component
		const mesh_component* MeshComponent = nullptr;
		MeshComponent = Entity->GetComponentByType<mesh_component>();
		if (!MeshComponent)
		{
			return;
		}

		// Get the Verse Rigid Body from the mesh_component
		const FVerseRigidBody* VerseBody = nullptr;
		VerseBody = MeshComponent->GetVerseRigidBody();
		if (!VerseBody)
		{
			return;
		}

		//Get the Physics Object from the Verse Rigid
		const TArray<Chaos::FPhysicsObjectHandle> PhysicsObjects = VerseBody->GetAllPhysicsObjects();
		if (PhysicsObjects.IsEmpty())
		{
			return;
		}

		//Check our data to make sure it's non-null
		network_physics_settings_data* SettingsPtr = NetworkedPhysicsSettingsData.Get().Get();
		if (!SettingsPtr)
		{
			return;
		}

		//Grab the actual Asset from our Verse asset
		const UNetworkPhysicsSettingsDataAsset* SettingsAssetPtr = SettingsPtr->Get<UNetworkPhysicsSettingsDataAsset>();
		if (!SettingsAssetPtr)
		{
			return;
		}

		//Grab our settings from the Data Asset
		const FNetworkPhysicsSettingsData& Settings = SettingsAssetPtr->GetSettings_External();

		//Apply the settings on the GT
		Settings.ResimulationSettings.ResimulationErrorCorrectionSettings.ApplySettings_External(PhysicsObjects[0]);
	}
}
// namespace verse