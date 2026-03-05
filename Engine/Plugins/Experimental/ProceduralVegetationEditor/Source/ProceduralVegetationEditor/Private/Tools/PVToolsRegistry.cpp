// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVToolsRegistry.h"

#include "ContextObjectStore.h"
#include "PVBaseInteractiveTool.h"

#include "Contexts/PVToolContext.h"

#include "Nodes/PVSkeletonEditSettings.h"

#include "NodeTools/PVColliderTransformTool.h"
#include "NodeTools/PVSkeletonEditTool.h"

#include "Tools/EdModeInteractiveToolsContext.h"

#define REGISTER_PVE_TOOL(Tool, Node)																								\
	{																																\
		UPVToolBuilder* const ToolBuilder = NewObject<UPVToolBuilder>(ToolsContext);												\
		ToolBuilder->ToolClass = Tool::StaticClass();																				\
		ToolManager->RegisterToolType(Tool::StaticClass()->GetName(), ToolBuilder);													\
		NodeSettingsToToolMapping.Add(Node::StaticClass(), Tool::StaticClass()->GetName());											\
	}

FPVToolsRegistry::FPVToolsRegistry(const TObjectPtr<UEditorInteractiveToolsContext>& InToolsContext)
	: ToolsContext(InToolsContext)
{
	check(ToolsContext);

	ToolManager = ToolsContext->ToolManager;
}

void FPVToolsRegistry::RegisterTools()
{
	check(ToolsContext);

	REGISTER_PVE_TOOL(UPVColliderTransformTool, UPVObjectInteractionSettings);
	REGISTER_PVE_TOOL(UPVSkeletonEditTool, UPVSkeletonEditSettings);
}

void FPVToolsRegistry::UnregisterTools()
{
	check(ToolsContext);

	for (const auto& [_, ToolID] : NodeSettingsToToolMapping)
	{
		ToolManager->UnregisterToolType(ToolID);
	}

	NodeSettingsToToolMapping.Empty();
}

bool FPVToolsRegistry::StartToolForNode(const TObjectPtr<UPVBaseSettings>& NodeSettings, const TObjectPtr<const UPVData>& InData)
{
	if (!NodeSettings)
	{
		return false;
	}
	
	if (const TObjectPtr<UPVBaseInteractiveTool> ToolInstance = Cast<UPVBaseInteractiveTool>(ToolManager->ActiveLeftTool))
	{
		if (ToolInstance->GetNodeSettings() == NodeSettings)
		{
			return true;
		}
	}

	if (const FString* ToolIdentifier = NodeSettingsToToolMapping.Find(NodeSettings->GetClass()))
	{
		if (UPVToolContextObject* const ToolContext = ToolsContext->ContextObjectStore->FindContext<UPVToolContextObject>())
		{
			ToolContext->NodeSettings = NodeSettings;
			ToolContext->NodeInputData = InData;
		}
		
		ToolManager->SelectActiveToolType(EToolSide::Left, *ToolIdentifier);
		if (ToolManager->ActivateTool(EToolSide::Left))
		{
			return true;
		}
	}
	return false;
}

bool FPVToolsRegistry::ShutdownCurrentTool(const EToolShutdownType ShutdownType)
{
	if (ToolManager->HasActiveTool(EToolSide::Left))
	{
		ToolManager->DeactivateTool(EToolSide::Left, ShutdownType);
		return true;
	}
	return false;
}

bool FPVToolsRegistry::HasActiveTool()
{
	return ToolManager->HasActiveTool(EToolSide::Left);
}
