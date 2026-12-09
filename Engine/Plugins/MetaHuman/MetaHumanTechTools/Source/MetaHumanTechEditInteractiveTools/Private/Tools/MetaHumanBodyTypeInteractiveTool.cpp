// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/MetaHumanBodyTypeInteractiveTool.h"

#include "ContextObjectStore.h"
#include "InteractiveToolManager.h"

#include "Tools/CharacterEditToolRegistry.h"

#include "MetaHumanSkeletalMeshEditTool.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MetaHumanBodyTypeInteractiveTool)

bool UMetaHumanBodyTypeInteractiveToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	if (const UCharacterEditToolRegistry* Registry =
			SceneState.ToolManager->GetContextObjectStore()->FindContext<UCharacterEditToolRegistry>())
	{
		return Registry->Contains(ToolName);
	}

	return false;
}

UInteractiveTool* UMetaHumanBodyTypeInteractiveToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UMetaHumanBodyTypeInteractiveTool* Tool = NewObject<UMetaHumanBodyTypeInteractiveTool>(SceneState.ToolManager);
	Tool->ToolName = ToolName;
	return Tool;
}

UMetaHumanSkeletalMeshEditTool* UMetaHumanBodyTypeInteractiveTool::GetEditTool() const
{
	return EditTool.Get();
}

void UMetaHumanBodyTypeInteractiveTool::Setup()
{
	Super::Setup();

	if (const UCharacterEditToolRegistry* Registry =
			GetToolManager()->GetContextObjectStore()->FindContext<UCharacterEditToolRegistry>())
	{
		EditTool = Registry->Find<UMetaHumanSkeletalMeshEditTool>(ToolName);
	}

}
