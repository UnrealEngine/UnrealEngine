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
	// Low priority for built-in handlers
	constexpr uint32 MaterialBridgePriority = 0;

	// Register built-in material bridges
	UE::Ava::FMaterialBridgeRegistry& MaterialBridgeRegistry = UE::Ava::FMaterialBridgeRegistry::GetMutable();
	MaterialBridgeRegistry.Register<UE::Ava::FLevelMaterialBridge>(MaterialBridgePriority);
	MaterialBridgeRegistry.Register<UE::Ava::FActorMaterialBridge>(MaterialBridgePriority);
	MaterialBridgeRegistry.Register<UE::Ava::FPrimitiveComponentMaterialBridge>(MaterialBridgePriority);
	MaterialBridgeRegistry.Register<UE::Ava::FDecalComponentMaterialBridge>(MaterialBridgePriority);
	MaterialBridgeRegistry.Register<UE::Ava::FStaticMeshMaterialBridge>(MaterialBridgePriority);
}
