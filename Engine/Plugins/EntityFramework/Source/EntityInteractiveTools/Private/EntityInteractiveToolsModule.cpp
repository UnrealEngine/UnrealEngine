// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityInteractiveToolsModule.h"

#include "Features/IModularFeatures.h"
#include "Modules/ModuleManager.h"
#include "EntityStaticMeshToolTarget.h"
#include "ToolContextInterfaces.h"

#define LOCTEXT_NAMESPACE "FEntityInteractiveToolsModule"

void FEntityInteractiveToolsModule::StartupModule()
{
	IModularFeatures::Get().RegisterModularFeature(IModelingModeToolExtension::GetModularFeatureName(), this);
}

void FEntityInteractiveToolsModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(IModelingModeToolExtension::GetModularFeatureName(), this);
}

FText FEntityInteractiveToolsModule::GetExtensionName()
{
	return LOCTEXT("EntityModelingTools_ExtensionName", "EntityModelingTools");
}

FText FEntityInteractiveToolsModule::GetToolSectionName()
{
	return LOCTEXT("EntityModelingTools_SectionName", "Scene Graph");
}

bool FEntityInteractiveToolsModule::GetExtensionToolTargets(TArray<TSubclassOf<UToolTargetFactory>>& OutToolTargetFactories)
{
	OutToolTargetFactories.Add(UE::SceneGraph::UEntityStaticMeshToolTargetFactory::StaticClass());
	return true;
}

void FEntityInteractiveToolsModule::GetExtensionTools(const FExtensionToolQueryInfo& QueryInfo, TArray<FExtensionToolDescription>& OutTools) 
{
	// We don't yet have any scenegraph-specific tools, so this function is intentionally empty so this ModelingModeToolExtension does not produce an empty tab.
	// For now we're just adding a tool target factory to make some existing tools work.
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FEntityInteractiveToolsModule, EntityInteractiveTools)
