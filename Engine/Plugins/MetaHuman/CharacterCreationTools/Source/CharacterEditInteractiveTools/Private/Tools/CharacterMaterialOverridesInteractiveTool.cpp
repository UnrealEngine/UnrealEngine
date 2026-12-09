// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/CharacterMaterialOverridesInteractiveTool.h"

#include "Algo/Compare.h"
#include "Algo/Find.h"
#include "Algo/StableSort.h"
#include "CharacterEditToolsLog.h"
#include "ContextObjectStore.h"
#include "InteractiveToolManager.h"
#include "Templates/UnrealTemplate.h"
#include "Tools/CharacterEditToolRegistry.h"
#include "Tools/MaterialEditing/CharacterMaterialEditTool.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterMaterialOverridesInteractiveTool)

#define LOCTEXT_NAMESPACE "CharacterMaterialOverridesInteractiveTool"

bool UCharacterMaterialOverridesInteractiveToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	const UCharacterEditToolRegistry* Registry = SceneState.ToolManager->GetContextObjectStore()->FindContext<UCharacterEditToolRegistry>();
	const UCharacterMaterialEditTool* MaterialTool = Registry ? Registry->Find<UCharacterMaterialEditTool>(ToolName) : nullptr;
	return MaterialTool && !MaterialTool->GetMaterialOverrideSlots().IsEmpty();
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
		HostTool = Registry->Find<UCharacterMaterialEditTool>(ToolName);
	}

	if (!IsValid(HostTool))
	{
		UE_LOGF(LogCharacterEditTools, Warning, "Material Overrides could not resolve material edit tool '%ls'.", *ToolName.ToString());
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
		if (!Algo::FindBy(ToolProperties->State.Overrides, SlotInfo.Slot, &FCharacterMaterialOverride::Slot))
		{
			FCharacterMaterialOverride& Override = ToolProperties->State.Overrides.AddDefaulted_GetRef();
			Override.Slot = SlotInfo.Slot;
		}
	}

	// Catalog order, so the same overrides always produce the same rows. SynchronizeHostState compares rows in order,
	// and the host stores only the assigned overrides: without this, editing a later slot reorders the rows on the
	// next refresh and reads as a change. Rows for slots the catalog lacks stay last, in their stored order.
	const TArray<FCharacterMaterialOverrideSlotInfo>& Slots = ToolProperties->AvailableSlots;
	Algo::StableSortBy(ToolProperties->State.Overrides,
		[&Slots](const FCharacterMaterialOverride& InOverride)
		{
			const int32 SlotIndex = Slots.IndexOfByPredicate(
				[&InOverride](const FCharacterMaterialOverrideSlotInfo& InSlotInfo)
				{
					return InSlotInfo.Slot == InOverride.Slot;
				});
			return SlotIndex == INDEX_NONE ? MAX_int32 : SlotIndex;
		});
}

void UCharacterMaterialOverridesInteractiveTool::SynchronizeHostState(FConstStructView Payload)
{
	if (bApplyingPanelEdit || !IsValid(HostTool) || !IsValid(ToolProperties))
	{
		return;
	}

	// The host broadcasts OnChanged for parameter edits too; leave the panel alone when its contents are unchanged,
	// so an open picker survives.
	const FCharacterMaterialOverrideState PreviousState = ToolProperties->State;
	const TArray<FCharacterMaterialOverrideSlotInfo> PreviousSlots = ToolProperties->AvailableSlots;
	RefreshProperties();

	const bool bSlotsUnchanged = Algo::Compare(PreviousSlots, ToolProperties->AvailableSlots,
		[](const FCharacterMaterialOverrideSlotInfo& InA, const FCharacterMaterialOverrideSlotInfo& InB)
		{
			return InA.Slot == InB.Slot && InA.Label.EqualTo(InB.Label);
		});
	if (bSlotsUnchanged && PreviousState == ToolProperties->State)
	{
		return;
	}

	OnPropertyModifiedDirectlyByTool.Broadcast(ToolProperties);
}

#undef LOCTEXT_NAMESPACE
