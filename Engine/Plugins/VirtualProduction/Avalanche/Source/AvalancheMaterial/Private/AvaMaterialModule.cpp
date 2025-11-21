// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaMaterialModule.h"
#include "MaterialBridge/AvaActorMaterialBridge.h"
#include "MaterialBridge/AvaDecalComponentMaterialBridge.h"
#include "MaterialBridge/AvaLevelMaterialBridge.h"
#include "MaterialBridge/AvaMaterialBridge.h"
#include "MaterialBridge/AvaMaterialBridgeLog.h"
#include "MaterialBridge/AvaMaterialBridgeRegistry.h"
#include "MaterialBridge/AvaPrimitiveComponentMaterialBridge.h"
#include "MaterialBridge/AvaStaticMeshMaterialBridge.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogAvaMaterialBridge);

IMPLEMENT_MODULE(FAvaMaterialModule, AvalancheMaterial)

void FAvaMaterialModule::StartupModule()
{
	UE::Ava::FMaterialBridgeRegistry& MaterialBridgeRegistry = UE::Ava::FMaterialBridgeRegistry::GetMutable();

	// Register built-in material bridges
	MaterialBridgeRegistry.Register<UE::Ava::FLevelMaterialBridge>();
	MaterialBridgeRegistry.Register<UE::Ava::FActorMaterialBridge>();
	MaterialBridgeRegistry.Register<UE::Ava::FPrimitiveComponentMaterialBridge>();
	MaterialBridgeRegistry.Register<UE::Ava::FDecalComponentMaterialBridge>();
	MaterialBridgeRegistry.Register<UE::Ava::FStaticMeshMaterialBridge>();
}
