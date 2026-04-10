// Copyright Epic Games, Inc. All Rights Reserved.

#include "DirectMeshControlModule.h"

#include "DirectMeshControlCommands.h"
#include "DirectMeshControlStyle.h"
#include "ModelingModeToolExtensions.h"
#include "Features/IModularFeatures.h"
#include "Tools/DirectMeshControlTool.h"
#include "Tools/DirectMeshPolygroupTool.h"

#include "InteractiveToolManager.h"
#include "ToolMenus.h"
#include "ViewportToolbar/UnrealEdViewportToolbarContext.h"
#include "Tools/EdModeInteractiveToolsContext.h"

#define LOCTEXT_NAMESPACE "FDirectMeshControlModule"

void FDirectMeshControlModule::StartupModule()
{
	FDirectMeshControlStyle::Initialize();
	FDirectMeshControlCommands::Register();

	IModularFeatures::Get().RegisterModularFeature(GetModularFeatureName(), this);
}

void FDirectMeshControlModule::ShutdownModule()
{
	IModularFeatures::Get().UnregisterModularFeature(GetModularFeatureName(), this);

	FDirectMeshControlCommands::Unregister();
	FDirectMeshControlStyle::Shutdown();
}

FText FDirectMeshControlModule::GetExtensionName()
{
	return LOCTEXT("ExtensionName", "DMCTools");
}

FText FDirectMeshControlModule::GetToolSectionName()
{
	return LOCTEXT("SectionName", "DMC");
}

void FDirectMeshControlModule::GetExtensionTools(const FExtensionToolQueryInfo& InQueryInfo, TArray<FExtensionToolDescription>& OutTools)
{
	{
		FExtensionToolDescription DirectMeshPolygroupToolInfo;
		DirectMeshPolygroupToolInfo.ToolName = LOCTEXT("DirectMeshPolygroupTool", "Direct Mesh Polygroup");
		DirectMeshPolygroupToolInfo.ToolCommand = FDirectMeshControlCommands::Get().BeginDirectMeshPolygroupTool;
		DirectMeshPolygroupToolInfo.ToolBuilder = NewObject<UDirectMeshPolygroupToolBuilder>();
		OutTools.Add(DirectMeshPolygroupToolInfo);
	}
	
	{
		FExtensionToolDescription DirectMeshControlToolInfo;
		DirectMeshControlToolInfo.ToolName = LOCTEXT("DirectMeshControlTool", "Direct Mesh Control");
		DirectMeshControlToolInfo.ToolCommand = FDirectMeshControlCommands::Get().BeginDirectMeshControlTool;
		UDirectMeshControlToolBuilder* Builder = NewObject<UDirectMeshControlToolBuilder>();
		DirectMeshControlToolInfo.ToolBuilder = Builder;
		OutTools.Add(DirectMeshControlToolInfo);
	}
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FDirectMeshControlModule, DirectMeshControl)