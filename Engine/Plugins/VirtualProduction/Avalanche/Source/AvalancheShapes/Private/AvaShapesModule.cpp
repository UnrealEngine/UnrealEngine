// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaShapesModule.h"
#include "AvaShapeMaterialBridge.h"
#include "MaterialBridge/AvaMaterialBridgeRegistry.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FAvaShapesModule, AvalancheShapes)

void FAvaShapesModule::StartupModule()
{
	constexpr uint32 DefaultPriority = 0;

	UE::Ava::FMaterialBridgeRegistry& MaterialBridgeRegistry = UE::Ava::FMaterialBridgeRegistry::GetMutable();
	MaterialBridgeRegistry.Register<UE::Ava::FShapeMaterialBridge>(DefaultPriority);
}
