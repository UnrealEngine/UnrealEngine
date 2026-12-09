// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Assets/AssetTypes.h"
#include "Component.h"
#include "Components/ComponentInterfaces.h"
#include "Physics/NetworkPhysicsSettingsComponent.h"

#include "Assets.client_asset.gen.h"
#include "SceneGraph.network_physics_settings_component.gen.h"

#define UE_API COMPONENT_API

namespace verse {

	class network_physics_settings_component : public component
	{
		NETWORK_PHYSICS_SETTINGS_COMPONENT_DEF();
	
	public:
		UE_API network_physics_settings_component();

		// component interface
		// We may need to use OnInitialized if this function call is too late.
		UE_API virtual void OnBeginSimulationInternal() override;

		// Our Verse Asset pointing to our data asset
		TPtr<TNonNullPtr<network_physics_settings_data>> NetworkedPhysicsSettingsData{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	};
}
// namespace verse

#undef UE_API

