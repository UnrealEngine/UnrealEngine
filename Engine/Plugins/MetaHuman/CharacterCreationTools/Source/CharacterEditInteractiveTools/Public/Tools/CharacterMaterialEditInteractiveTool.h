// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InteractiveTool.h"
#include "InteractiveToolBuilder.h"
#include "Internationalization/Text.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"
#include "Tools/CharacterEditInteractiveTool.h"
#include "UObject/NameTypes.h"

#include "CharacterMaterialEditInteractiveTool.generated.h"

#define UE_API CHARACTEREDITINTERACTIVETOOLS_API

class UCharacterMaterialEditTool;
class UCharacterMaterialEditConfig;

/**
 * Builds a UCharacterMaterialEditInteractiveTool for one config of a host UCharacterMaterialEditTool. The mode
 * registers a separate instance per palette command, each configured with the registry ToolName of the host tool,
 * the ConfigName it edits and the DisplayName it shows. Buildable only once the host has published that tool to
 * the context object store's registry with parameters for ConfigName.
 */
UCLASS(MinimalAPI)
class UCharacterMaterialEditInteractiveToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	/** Registry key of the host material-edit tool the built tool resolves. Set by the mode before registration. */
	FName ToolName;

	/** Config (e.g. "Eyes") whose parameters the built tool edits. Set by the mode before registration. */
	FName ConfigName;

	/** Display name stamped onto the built tool. Set by the mode before registration. */
	FText DisplayName;

	//~Begin UInteractiveToolBuilder interface
	UE_API virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	UE_API virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
	//~End UInteractiveToolBuilder interface
};

/**
 * Property set for a Character editor tool, shown in the mode panel's details view.
 *
 * It is a UObject so the toolkit's IDetailsView writes interactive edits (e.g. the color picker) live
 * rather than only on OK. The override here captures whether the latest edit was
 * interactive in bLastEditWasInteractive before the base broadcasts OnModified, letting the tool preview
 * drags and commit finished edits. The struct type is supplied at runtime, so it rides an FInstancedStruct.
 */
UCLASS()
class UCharacterMaterialEditInteractiveToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:
	/** The working edit-state, edited live by the mode panel's details view (picker hidden, fields inlined). */
	UPROPERTY(EditAnywhere, Category = "Parameters", meta = (HideStructType, ShowOnlyInnerProperties))
	FInstancedStruct State;

	/**
	 * The material-edit config (field-to-parameter schema) for this tool, when it edits a material. Set from
	 * the host tool at Setup; consumed by the details customization (e.g. to drive the UV color pickers from
	 * the config's UVMappings). Null for tools that do not edit a material.
	 */
	UPROPERTY()
	TObjectPtr<const UCharacterMaterialEditConfig> MaterialEditConfig;

	/**
	 * Whether the most recent edit was interactive (e.g. a mid-drag color-picker / slider change). Set in
	 * PostEditChangeProperty before the base broadcasts OnModified, so the tool's OnPropertyModified (which
	 * has no change type of its own) can preview interactive edits and commit finished ones.
	 */
	bool bLastEditWasInteractive = false;

	//~Begin UObject interface
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	//~End UObject interface
};

/**
 * A MetaHuman Character editor interactive tool: a thin shell over one config's parameters of a host-owned
 * UCharacterMaterialEditTool. The shell resolves its host tool from the context object store's tool registry by
 * ToolName, snapshots ConfigName's state, exposes it as a tool property set (rendered by the toolkit), and forwards
 * interactive edits (preview) and finished edits (commit) to it.
 *
 * A single concrete class drives every config (eyes, makeup, skin, ...): the only per-tool data is the registry
 * ToolName, the ConfigName and the DisplayName, all stamped by UCharacterMaterialEditInteractiveToolBuilder before Setup.
 */
UCLASS(MinimalAPI)
class UCharacterMaterialEditInteractiveTool : public UCharacterEditInteractiveTool
{
	GENERATED_BODY()

public:
	//~Begin UInteractiveTool interface
	UE_API virtual void Setup() override;
	UE_API virtual void Shutdown(EToolShutdownType ShutdownType) override;
	/** Routed from the property set's OnModified: previews every edit and commits finished (non-interactive) ones. */
	UE_API virtual void OnPropertyModified(UObject* PropertySet, FProperty* Property) override;
	//~End UInteractiveTool interface

	/** Display name shown for this tool in the mode panel. Set by the builder before Setup. */
	FText DisplayName;

	/** Config of the host tool whose parameters this tool edits. Set by the builder before Setup. */
	FName ConfigName;

protected:
	/** The host-owned data-driven tool resolved at Setup. */
	UPROPERTY()
	TObjectPtr<UCharacterMaterialEditTool> HostTool;

	/** The property set seeded from the host at Setup and rendered by the mode toolkit. */
	UPROPERTY()
	TObjectPtr<UCharacterMaterialEditInteractiveToolProperties> ToolProperties;

private:
	/**
	 * Re-syncs the displayed property set from the host's working state and asks the details panel to refresh.
	 * Bound to UCharacterMaterialEditTool::OnChanged so it fires on undo/redo (via the host's PostEditUndo) and
	 * any other host-driven state change, without conflating with this tool's own panel-driven edits. The
	 * panel's property-set is not part of the host's transaction, so without this it keeps showing the
	 * pre-undo value.
	 */
	void HandleHostStateChanged(FConstStructView Payload);

	/** Handle for the host's OnChanged binding, removed on Shutdown. */
	FDelegateHandle HostOnChangedHandle;

	/**
	 * True while applying a panel-driven edit (OnPropertyModified -> PreviewState/Commit). The host broadcasts
	 * OnChanged from those calls too, so HandleHostStateChanged ignores them — the panel is already current and
	 * a refresh mid-edit would tear down the active color picker. Only host-driven changes (undo/redo) refresh.
	 */
	bool bApplyingPanelEdit = false;
};

#undef UE_API
