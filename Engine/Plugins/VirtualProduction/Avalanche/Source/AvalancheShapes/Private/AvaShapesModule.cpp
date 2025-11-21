// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaShapesModule.h"
#include "AvaShapeComponentMaterialBridge.h"
#include "MaterialBridge/AvaMaterialBridgeRegistry.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FAvaShapesModule, AvalancheShapes)

void FAvaShapesModule::StartupModule()
{
	UE::Ava::FMaterialBridgeRegistry& MaterialBridgeRegistry = UE::Ava::FMaterialBridgeRegistry::GetMutable();
	MaterialBridgeRegistry.Register<UE::Ava::FShapeComponentMaterialBridge>();
}
