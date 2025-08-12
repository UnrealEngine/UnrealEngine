// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorMode/Tools/PCGInteractiveToolBuilder.h"

#include "InteractiveToolManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGInteractiveToolBuilder)

bool UPCGInteractiveToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	return Super::CanBuildTool(SceneState);
}

UInteractiveTool* UPCGInteractiveToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	return Super::BuildTool(SceneState);
}

void UPCGInteractiveToolBuilder::PostBuildTool(UInteractiveTool* Tool, const FToolBuilderState& SceneState) const
{
	Super::PostBuildTool(Tool, SceneState);
	SceneState.ToolManager->DisplayMessage(Tool->GetToolInfo().ToolDisplayMessage, EToolMessageLevel::UserNotification);
}
