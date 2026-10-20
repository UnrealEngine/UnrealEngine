// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/CharacterMaterialOverridesInteractiveTool.h"

#include "Algo/Find.h"
#include "CharacterEditToolsLog.h"
#include "ContextObjectStore.h"
#include "InteractiveToolManager.h"
#include "Templates/Tuple.h"
#include "Templates/UnrealTemplate.h"
#include "Tools/CharacterEditToolRegistry.h"
#include "Tools/PreviewMaterial/CharacterPreviewMaterialTool.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterMaterialOverridesInteractiveTool)

#define LOCTEXT_NAMESPACE "CharacterMaterialOverridesInteractiveTool"

bool UCharacterMaterialOverridesInteractiveToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	const UCharacterEditToolRegistry* Registry = SceneState.ToolManager->GetContextObjectStore()->FindContext<UCharacterEditToolRegistry>();
	const UCharacterPreviewMaterialTool* PreviewTool = Registry ? Registry->Find<UCharacterPreviewMaterialTool>(ToolName) : nullptr;
	return PreviewTool && !PreviewTool->GetMaterialOverrideSlots().IsEmpty();
}

UInteractiveTool* UCharacterMaterialOverridesInteractiveToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UCharacterMaterialOverridesInteractiveTool* Tool = NewObject<UCharacterMaterialOverridesInteractiveTool>(SceneState.ToolManager);
	Tool->ToolName = ToolName;
	return Tool;
}

void UCharacterMaterialOverridesInteractiveToolProperties::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	bLastEditWasInteractive = (PropertyChangedEvent.ChangeType & EPropertyChangeType::Interactive) != 0;
	Super::PostEditChangeProperty(PropertyChangedEvent);
}

void UCharacterMaterialOverridesInteractiveTool::Setup()
{
	Super::Setup();
	SetToolDisplayName(LOCTEXT("ToolDisplayName", "Material Overrides"));

	if (const UCharacterEditToolRegistry* Registry = GetToolManager()->GetContextObjectStore()->FindContext<UCharacterEditToolRegistry>())
	{
		HostTool = Registry->Find<UCharacterPreviewMaterialTool>(ToolName);
	}

	if (!IsValid(HostTool))
	{
		UE_LOGF(LogCharacterEditTools, Warning, "Material Overrides could not resolve preview tool '%ls'.", *ToolName.ToString());
		return;
	}

	ToolProperties = NewObject<UCharacterMaterialOverridesInteractiveToolProperties>(this);
	RefreshProperties();
	AddToolPropertySource(ToolProperties);
	HostOnChangedHandle = HostTool->OnChanged.AddUObject(this, &UCharacterMaterialOverridesInteractiveTool::SynchronizeHostState);
}

void UCharacterMaterialOverridesInteractiveTool::Shutdown(EToolShutdownType ShutdownType)
{
	if (IsValid(HostTool))
	{
		HostTool->OnChanged.Remove(HostOnChangedHandle);
		HostTool->CommitMaterialOverrides();
	}
	HostOnChangedHandle.Reset();
	Super::Shutdown(ShutdownType);
}

void UCharacterMaterialOverridesInteractiveTool::OnPropertyModified(UObject* PropertySet, FProperty* Property)
{
	if (PropertySet != ToolProperties || !IsValid(HostTool) || !IsValid(ToolProperties))
	{
		return;
	}

	TGuardValue<bool> ApplyingPanelEditGuard(bApplyingPanelEdit, true);
	FCharacterMaterialOverrideState EditedState = ToolProperties->State;
	// Keep rows with any non-default setting, so flags tweaked before assigning a material survive.
	EditedState.Overrides.RemoveAll([](const FCharacterMaterialOverride& Override)
	{
		return Override.Material.IsNull() && Override.bEnabled && !Override.bInheritParameters;
	});
	HostTool->PreviewMaterialOverrides(EditedState);
	if (!ToolProperties->bLastEditWasInteractive)
	{
		HostTool->CommitMaterialOverrides();
	}
}

void UCharacterMaterialOverridesInteractiveTool::RefreshProperties()
{
	ToolProperties->State = HostTool->GetMaterialOverrideState();
	ToolProperties->AvailableSlots = HostTool->GetMaterialOverrideSlots();
	for (const FCharacterMaterialOverrideSlotInfo& SlotInfo : ToolProperties->AvailableSlots)
	{
		const FCharacterMaterialMeshSlot& Slot = SlotInfo.Slot;
		const FCharacterMaterialOverride* ExistingOverride = Algo::FindBy(ToolProperties->State.Overrides, MakeTuple(Slot.MeshName, Slot.MaterialSlotName),
			[](const FCharacterMaterialOverride& Override)
			{
				return MakeTuple(Override.Slot.MeshName, Override.Slot.MaterialSlotName);
			});
		if (!ExistingOverride)
		{
			FCharacterMaterialOverride& Override = ToolProperties->State.Overrides.AddDefaulted_GetRef();
			Override.Slot = Slot;
		}
	}
}

void UCharacterMaterialOverridesInteractiveTool::SynchronizeHostState()
{
	if (bApplyingPanelEdit || !IsValid(HostTool) || !IsValid(ToolProperties))
	{
		return;
	}

	RefreshProperties();
	OnPropertyModifiedDirectlyByTool.Broadcast(ToolProperties);
}

#undef LOCTEXT_NAMESPACE
