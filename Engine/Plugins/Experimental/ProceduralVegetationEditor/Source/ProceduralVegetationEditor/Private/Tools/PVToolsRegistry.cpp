// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVToolsRegistry.h"

#include "ContextObjectStore.h"
#include "PVBaseInteractiveTool.h"

#include "Contexts/PVToolContext.h"

#include "Nodes/PVSkeletonEditSettings.h"
#include "Nodes/PVTexture2DImporterSettings.h"

#include "NodeTools/PVColliderTransformTool.h"
#include "NodeTools/PVSkeletonEditTool.h"
#include "NodeTools/PVTexture2DImporterTool.h"

#include "Tools/EdModeInteractiveToolsContext.h"

FPVToolsRegistry::FPVToolsRegistry(const TObjectPtr<UEditorInteractiveToolsContext>& InToolsContext)
	: ToolsContext(InToolsContext)
{
	check(ToolsContext);

	ToolManager = ToolsContext->ToolManager;
}

void FPVToolsRegistry::RegisterTools()
{
	check(ToolsContext);

	RegisterNodeTool(UPVColliderTransformTool::StaticClass(), UPVObjectInteractionSettings::StaticClass());
	RegisterNodeTool(UPVSkeletonEditTool::StaticClass(), UPVSkeletonEditSettings::StaticClass());
	RegisterNodeTool(UPVTexture2DImporterTool::StaticClass(), UPVTexture2DImporterSettings::StaticClass());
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

void FPVToolsRegistry::RegisterNodeTool(TSubclassOf<UPVBaseInteractiveTool> ToolClass, TSubclassOf<UPVBaseSettings> NodeClass)
{
	if (!ensure(ToolClass && NodeClass))
	{
		return;
	}

	if (!ensure(!NodeSettingsToToolMapping.Contains(NodeClass)))
	{
		return;
	}

	UPVToolBuilder* const ToolBuilder = NewObject<UPVToolBuilder>(ToolsContext);
	ToolBuilder->ToolClass = ToolClass;
	ToolManager->RegisterToolType(ToolClass->GetName(), ToolBuilder);
	NodeSettingsToToolMapping.Add(NodeClass, ToolClass->GetName());
}
