// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/Wardrobe/CharacterWardrobeInteractiveTool.h"

// InteractiveToolsFramework
#include "ContextObjectStore.h"
#include "InteractiveToolManager.h"

// CharacterEditTools
#include "Tools/CharacterEditToolRegistry.h"
#include "Wardrobe/CharacterWardrobeTool.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterWardrobeInteractiveTool)

bool UCharacterWardrobeInteractiveToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	if (!IsValid(SceneState.ToolManager))
	{
		return false;
	}

	// Buildable only once the host has published the named wardrobe tool to the registry.
	UContextObjectStore* ContextObjectStore = SceneState.ToolManager->GetContextObjectStore();

	if (!IsValid(ContextObjectStore))
	{
		return false;
	}

	if (const UCharacterEditToolRegistry* Registry = ContextObjectStore->FindContext<UCharacterEditToolRegistry>())
	{
		return Registry->Contains(ToolName);
	}

	return false;
}

UInteractiveTool* UCharacterWardrobeInteractiveToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UCharacterWardrobeInteractiveTool* Tool = NewObject<UCharacterWardrobeInteractiveTool>(SceneState.ToolManager);
	Tool->ToolName = ToolName;
	Tool->DisplayName = DisplayName;
	return Tool;
}

UInteractiveTool* UCharacterWardrobeDetailsInteractiveToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	// Same host as the wardrobe tool (resolved from ToolName at Setup); only the type differs so the toolkit
	// can tell the two shells apart and show the details view for this one.
	UCharacterWardrobeDetailsInteractiveTool* Tool = NewObject<UCharacterWardrobeDetailsInteractiveTool>(SceneState.ToolManager);
	Tool->ToolName = ToolName;
	Tool->DisplayName = DisplayName;
	return Tool;
}

void UCharacterWardrobeInteractiveTool::Setup()
{
	Super::Setup();

	SetToolDisplayName(DisplayName);

	if (!IsValid(GetToolManager()))
	{
		return;
	}

	UContextObjectStore* ContextObjectStore = GetToolManager()->GetContextObjectStore();

	if (!IsValid(ContextObjectStore))
	{
		return;
	}

	// Resolve the host-owned wardrobe model from the context object store's tool registry by ToolName.
	if (const UCharacterEditToolRegistry* Registry = ContextObjectStore->FindContext<UCharacterEditToolRegistry>())
	{
		HostTool = Registry->Find<UCharacterWardrobeTool>(ToolName);
	}

	// No property set needed: the toolkit detects this tool by type and builds the wardrobe widget directly,
	// bypassing the details view entirely. See FMetaHumanFortCharacterEditorModeToolkit::OnToolStarted.
}

void UCharacterWardrobeInteractiveTool::Shutdown(EToolShutdownType ShutdownType)
{
	HostTool = nullptr;

	Super::Shutdown(ShutdownType);
}
