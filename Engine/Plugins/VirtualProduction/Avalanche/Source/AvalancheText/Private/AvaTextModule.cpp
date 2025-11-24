// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaTextModule.h"
#include "MaterialBridge/AvaMaterialBridgeRegistry.h"
#include "MaterialBridge/AvaText3DComponentMaterialBridge.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FAvaTextModule, AvalancheText)

void FAvaTextModule::StartupModule()
{
	constexpr uint32 DefaultPriority = 0;

	UE::Ava::FMaterialBridgeRegistry& MaterialBridgeRegistry = UE::Ava::FMaterialBridgeRegistry::GetMutable();
	MaterialBridgeRegistry.Register<UE::Ava::FText3DComponentMaterialBridge>(DefaultPriority);
}
