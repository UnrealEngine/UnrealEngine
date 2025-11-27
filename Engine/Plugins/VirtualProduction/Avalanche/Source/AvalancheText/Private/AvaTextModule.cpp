// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaTextModule.h"
#include "MaterialBridge/AvaMaterialBridgeRegistry.h"
#include "MaterialBridge/AvaText3DComponentMaterialBridge.h"
#include "MaterialBridge/AvaText3DDefaultExtensionMaterialBridge.h"
#include "MaterialBridge/AvaText3DExtensionMaterialBridge.h"
#include "MaterialBridge/AvaText3DManagedComponentMaterialBridge.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FAvaTextModule, AvalancheText)

void FAvaTextModule::StartupModule()
{
	constexpr uint32 DefaultPriority = 0;

	UE::Ava::FMaterialBridgeRegistry& MaterialBridgeRegistry = UE::Ava::FMaterialBridgeRegistry::GetMutable();
	MaterialBridgeRegistry.Register<UE::Ava::FText3DComponentMaterialBridge>(DefaultPriority);
	MaterialBridgeRegistry.Register<UE::Ava::FText3DExtensionMaterialBridge>(DefaultPriority);
	MaterialBridgeRegistry.Register<UE::Ava::FText3DDefaultExtensionMaterialBridge>(DefaultPriority);

	// Higher than default to be prioritized over registered default material bridges of the same bridged type.
	constexpr uint32 HigherPriority = 100;

	MaterialBridgeRegistry.Register<UE::Ava::FText3DManagedComponentMaterialBridge>(HigherPriority);
}
