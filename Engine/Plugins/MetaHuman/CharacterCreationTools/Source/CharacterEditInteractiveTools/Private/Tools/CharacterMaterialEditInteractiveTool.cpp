// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/CharacterMaterialEditInteractiveTool.h"

#include "CharacterEditToolsLog.h"
#include "ContextObjectStore.h"
#include "InteractiveToolManager.h"
#include "StructUtils/PropertyBag.h"
#include "StructUtils/StructView.h"
#include "Templates/UnrealTemplate.h"
#include "Tools/CharacterEditToolRegistry.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/CharacterMaterialEditTool.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterMaterialEditInteractiveTool)

bool UCharacterMaterialEditInteractiveToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	// Buildable only once the host has published the named tool to the registry with parameters for ConfigName.
	const UCharacterEditToolRegistry* Registry = SceneState.ToolManager->GetContextObjectStore()->FindContext<UCharacterEditToolRegistry>();
	const UCharacterMaterialEditTool* HostTool = Registry ? Registry->Find<UCharacterMaterialEditTool>(ToolName) : nullptr;
	return HostTool && HostTool->HasParameterState(ConfigName);
}

UInteractiveTool* UCharacterMaterialEditInteractiveToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UCharacterMaterialEditInteractiveTool* Tool = NewObject<UCharacterMaterialEditInteractiveTool>(SceneState.ToolManager);
	Tool->ToolName = ToolName;
	Tool->ConfigName = ConfigName;
	Tool->DisplayName = DisplayName;
	return Tool;
}

void UCharacterMaterialEditInteractiveToolProperties::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	// Capture the edit kind before the base broadcasts OnModified (which carries no change type), so the tool's
	// OnPropertyModified can preview interactive drags and commit finished edits.
	bLastEditWasInteractive = (PropertyChangedEvent.ChangeType == EPropertyChangeType::Interactive);

	Super::PostEditChangeProperty(PropertyChangedEvent);
}

void UCharacterMaterialEditInteractiveTool::Setup()
{
	Super::Setup();

	SetToolDisplayName(DisplayName);

	// Resolve the host-owned data-driven tool from the context object store's tool registry by ToolName.
	if (const UCharacterEditToolRegistry* Registry =
			GetToolManager()->GetContextObjectStore()->FindContext<UCharacterEditToolRegistry>())
	{
		HostTool = Registry->Find<UCharacterMaterialEditTool>(ToolName);
	}

	if (IsValid(HostTool) && HostTool->HasParameterState(ConfigName))
	{
		// Expose the host's working state as a tool property set. AddToolPropertySource publishes it to the
		// toolkit's details view and routes the set's OnModified (interactive edits included) to
		// OnPropertyModified, where it is previewed and (on finished edits) committed.
		ToolProperties = NewObject<UCharacterMaterialEditInteractiveToolProperties>(this);
		ToolProperties->State = HostTool->GetState(ConfigName);

		// Hand the host's config to the property set so the details customization can drive material-specific
		// widgets (e.g. UV color pickers) from it.
		ToolProperties->MaterialEditConfig = HostTool->GetConfig(ConfigName);

		AddToolPropertySource(ToolProperties);

		// The host owns the transacted working state; the displayed property set is a copy the transaction
		// buffer does not rewind. Listen to the host's OnChanged (broadcast from its PostEditUndo on undo/redo)
		// to re-sync the property set from the host and refresh the panel (see HandleHostStateChanged).
		HostOnChangedHandle = HostTool->OnChanged.AddUObject(this, &UCharacterMaterialEditInteractiveTool::HandleHostStateChanged);

		// The details panel resolves defaults (reset-to-default arrows and values) from this instance's
		// archetype — the class CDO. Left alone, the CDO's State is an EMPTY FInstancedStruct, so every row
		// under State compares against zeroed memory: reset restores 0/black and the arrows never clear. Seed
		// the CDO's State so the panel's defaults are the edited type's real defaults. The class is transient +
		// editor-only and the panel rebuilds per tool, so retyping the CDO per tool is safe.
		UCharacterMaterialEditInteractiveToolProperties* PropertiesCDO = GetMutableDefault<UCharacterMaterialEditInteractiveToolProperties>();
		if (ToolProperties->MaterialEditConfig && ToolProperties->MaterialEditConfig->IsPropertyBagBacked())
		{
			// A generated UPropertyBag's CPP defaults are zero; the authored default VALUES live in the config
			// bag, so seed the CDO from it (e.g. a 0.5 hue resets to 0.5, not 0).
			const FInstancedPropertyBag& DefaultBag = ToolProperties->MaterialEditConfig->CustomPropertiesStruct;
			PropertiesCDO->State.InitializeAs(DefaultBag.GetPropertyBagStruct(), DefaultBag.GetValue().GetMemory());
		}
		else if (const UScriptStruct* StateStruct = ToolProperties->State.GetScriptStruct())
		{
			// Compiled struct: default-construct it so the defaults are the struct's C++ initializers.
			PropertiesCDO->State.InitializeAs(StateStruct);
		}
	}
	else
	{
		UE_LOGF(LogCharacterEditTools, Warning, "Material edit tool '%ls' could not resolve config '%ls' on its host tool; it will have no editable properties.",
			*ToolName.ToString(), *ConfigName.ToString());
		HostTool = nullptr;
	}
}

void UCharacterMaterialEditInteractiveTool::Shutdown(EToolShutdownType ShutdownType)
{
	if (IsValid(HostTool))
	{
		HostTool->Commit(ConfigName);

		HostTool->OnChanged.Remove(HostOnChangedHandle);
	}
	HostOnChangedHandle.Reset();

	Super::Shutdown(ShutdownType);
}

void UCharacterMaterialEditInteractiveTool::OnPropertyModified(UObject* PropertySet, FProperty* Property)
{
	if (!IsValid(HostTool) || !IsValid(ToolProperties))
	{
		return;
	}

	// Guard so the host's OnChanged/OnCommitted broadcasts from the calls below don't bounce back into
	// HandleHostStateChanged and refresh the panel mid-edit.
	TGuardValue<bool> ApplyingPanelEditGuard(bApplyingPanelEdit, true);

	// Live preview for every edit (interactive drags included): updates the host's working value and repaints,
	// without touching the committed state or the undo buffer.
	HostTool->PreviewState(ConfigName, ToolProperties->State);

	// A finished (non-interactive) edit persists immediately, mirroring the lighting environment tool's
	// Preview-vs-Commit split. Commit opens a transaction, snapshots the old state for undo, publishes the
	// working value, and broadcasts OnChanged + OnCommitted.
	if (!ToolProperties->bLastEditWasInteractive)
	{
		HostTool->Commit(ConfigName);
	}
}

void UCharacterMaterialEditInteractiveTool::HandleHostStateChanged(FConstStructView Payload)
{
	// Ignore OnChanged broadcasts caused by this tool's own panel-driven edits (the panel is already current,
	// and refreshing mid-edit would tear down the active color picker). Only react to host-driven changes such
	// as undo/redo, whose restored state the panel does not otherwise see.
	if (bApplyingPanelEdit || !IsValid(HostTool) || !IsValid(ToolProperties))
	{
		return;
	}

	// The host broadcasts OnChanged for appearance and override changes too; leave the panel alone when this
	// config's state is unchanged, so an open picker survives.
	FInstancedStruct HostState = HostTool->GetState(ConfigName);
	if (HostState == ToolProperties->State)
	{
		return;
	}

	// Mirror the host's (restored) working state onto the displayed property set and ask the details panel to
	// refresh — the panel's copy is not part of the host's transaction, so without this it keeps showing the
	// pre-undo value.
	ToolProperties->State = MoveTemp(HostState);
	OnPropertyModifiedDirectlyByTool.Broadcast(ToolProperties);
}
