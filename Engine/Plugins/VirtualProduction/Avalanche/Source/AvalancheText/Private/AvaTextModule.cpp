// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaTextModule.h"
#include "AvaText3DComponentMaterialBridge.h"
#include "MaterialBridge/AvaMaterialBridgeRegistry.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FAvaTextModule, AvalancheText)

void FAvaTextModule::StartupModule()
{
	constexpr uint32 MaterialBridgePriority = 0;

	UE::Ava::FMaterialBridgeRegistry& MaterialBridgeRegistry = UE::Ava::FMaterialBridgeRegistry::GetMutable();
	MaterialBridgeRegistry.Register<UE::Ava::FText3DComponentMaterialBridge>(MaterialBridgePriority);
}
