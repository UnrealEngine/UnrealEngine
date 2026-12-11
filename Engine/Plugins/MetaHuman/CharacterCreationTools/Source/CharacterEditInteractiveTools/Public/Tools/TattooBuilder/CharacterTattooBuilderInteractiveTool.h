// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "Delegates/IDelegateInstance.h"
#include "InputState.h"
#include "InteractiveTool.h"
#include "InteractiveToolBuilder.h"
#include "Internationalization/Text.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "Templates/SharedPointer.h"
#include "Tools/CharacterEditInteractiveTool.h"
#include "Tools/CharacterEditToolPanelProvider.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

#include "CharacterTattooBuilderInteractiveTool.generated.h"

#define UE_API CHARACTEREDITINTERACTIVETOOLS_API

class FCanvas;
class FCharacterTattooBuilderViewModel;
class FCharacterTattooBuilderViewportGestures;
class FUICommandList;
class IToolsContextRenderAPI;
class SWidget;
class UCharacterEditTattooBuilderTool;
class UKeyInputBehavior;

/**
 * Builds a UCharacterTattooBuilderInteractiveTool over the host-owned UCharacterEditTattooBuilderTool published to the
 * context object store's tool registry under ToolName. The mode stamps ToolName and DisplayName before registration.
 */
UCLASS(MinimalAPI)
class UCharacterTattooBuilderInteractiveToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()
public:
	/** Registry key (e.g. "TattooBuilder"). */
	FName ToolName;
	FText DisplayName;
	/** True when registry->Find<UCharacterEditTattooBuilderTool>(ToolName) succeeds. */
	UE_API virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
	UE_API virtual UInteractiveTool* BuildTool(const FToolBuilderState& SceneState) const override;
};

/** Selected-layer details (Name, Opacity, Visible, Aspect lock, UV centre/size/rotation; stamp size/rotation/depth). */
UCLASS()
class UCharacterTattooBuilderLayerProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()
public:
	UPROPERTY(EditAnywhere, Category = "Layer", meta = (ShowOnlyInnerProperties))
	FCharacterTattooBuilderLayer Layer;

	bool bLastEditWasInteractive = false;
	/** Same pattern as the material edit property set. */
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
};

/**
 * Thin ITF shell over the host-owned UCharacterEditTattooBuilderTool. Panel: UV canvas, layer stack, presets and
 * selected-layer details. Viewport behaviours (hover ghost, click place, select/drag, gizmo, W/S, A/D, Esc, Hide outfit) are
 * forwarded to the private FCharacterTattooBuilderViewportGestures. Buttons/modifiers from Config->Input, keys from the commands.
 */
UCLASS(MinimalAPI)
class UCharacterTattooBuilderInteractiveTool
	: public UCharacterEditInteractiveTool
	, public ICharacterEditToolPanelProvider
	, public IClickDragBehaviorTarget
	, public IHoverBehaviorTarget
{
	GENERATED_BODY()
public:
	//~Begin UInteractiveTool interface
	/** Resolves the model, property set and view-model; sets up the viewport behaviours and commands. */
	UE_API virtual void Setup() override;
	/** Commits a pending live edit and unbinds; restores the outfit, overlay and LOD. */
	UE_API virtual void Shutdown(EToolShutdownType ShutdownType) override;
	/** PreviewLayer / Commit. */
	UE_API virtual void OnPropertyModified(UObject* PropertySet, FProperty* Property) override;
	/** Ghost (Patch mode), gizmo, selection points. */
	UE_API virtual void Render(IToolsContextRenderAPI* RenderAPI) override;
	/** Handle discs (pixel sizes). */
	UE_API virtual void DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI) override;
	/** Picker tick, hover sample, ghost slot. */
	UE_API virtual void OnTick(float DeltaTime) override;
	//~End UInteractiveTool interface

	//~Begin IClickDragBehaviorTarget interface
	UE_API virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& PressPos) override;
	UE_API virtual void OnClickPress(const FInputDeviceRay& PressPos) override;
	UE_API virtual void OnClickDrag(const FInputDeviceRay& DragPos) override;
	UE_API virtual void OnClickRelease(const FInputDeviceRay& ReleasePos) override;
	UE_API virtual void OnTerminateDragSequence() override;
	//~End IClickDragBehaviorTarget interface

	//~Begin IHoverBehaviorTarget interface
	UE_API virtual FInputRayHit BeginHoverSequenceHitTest(const FInputDeviceRay& PressPos) override;
	UE_API virtual void OnBeginHover(const FInputDeviceRay& DevicePos) override;
	UE_API virtual bool OnUpdateHover(const FInputDeviceRay& DevicePos) override;
	UE_API virtual void OnEndHover() override;
	//~End IHoverBehaviorTarget interface

	//~Begin IModifierToggleBehaviorTarget interface (via IClickDragBehaviorTarget and IHoverBehaviorTarget)
	UE_API virtual void OnUpdateModifierState(int ModifierID, bool bIsOn) override;
	//~End IModifierToggleBehaviorTarget interface
	//~Begin ICharacterEditToolPanelProvider interface
	/** UE::CharacterEditToolsEditor::Tattoo::UIFactory::MakePanel. */
	UE_API virtual TSharedRef<SWidget> CreateToolPanel() override;
	//~End ICharacterEditToolPanelProvider interface

	UE_API UCharacterEditTattooBuilderTool* GetHostTool() const;
	FText DisplayName;

protected:
	UPROPERTY()
	TObjectPtr<UCharacterEditTattooBuilderTool> HostTool;

	UPROPERTY()
	TObjectPtr<UCharacterTattooBuilderLayerProperties> LayerProperties;

	TSharedPtr<class FCharacterTattooBuilderViewModel> ViewModel;
private:
	/** Mirrors the selected layer into the property set (guarded like the material edit shell). */
	void HandleModelChanged();
	FDelegateHandle ModelChangedHandle;
	bool bApplyingPanelEdit = false;

	/** Viewport gestures, gizmo and hover ghost (CEIT private). */
	TSharedPtr<FCharacterTattooBuilderViewportGestures> Gestures;
	/** Grow/Shrink/RotateLeft/RotateRight, CancelGesture, ToggleHideOutfit, Delete/Duplicate for the viewport keys. */
	TSharedPtr<FUICommandList> ViewportCommands;
	/** Keys = the active chords of FCharacterTattooBuilderCommands::GetViewportCommands(). */
	UPROPERTY()
	TObjectPtr<UKeyInputBehavior> KeyBehavior;

	/** FInputBindingManager::OnUserDefinedChordChanged (rebuilds KeyBehavior's key set). */
	FDelegateHandle ChordChangedHandle;
	/**
	 * The model's own hide request when the tool started (UCharacterEditTattooBuilderTool::IsWardrobeHiddenByTool), restored on Shutdown and
	 * mode exit. Only the tool's own request: another requester's hide is never added or released by this tool.
	 */
	bool bWardrobeHiddenByToolAtStart = false;
};

#undef UE_API
