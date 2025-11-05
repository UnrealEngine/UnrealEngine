// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InputBehavior.h"
#include "Tools/EdModeInteractiveToolsContext.h"

#include "ViewportInteraction.generated.h"

#define UE_API EDITORINTERACTIVETOOLSFRAMEWORK_API

class FEditorViewportClient;
class FUICommandInfo;
class FViewportCameraMover;
class FViewportClickHandler;
class FViewportCommandsHandler;
class UInputBehavior;
class UViewportInteractionsBehaviorSource;

namespace UE::Editor::ViewportInteractions
{
constexpr int ShiftKeyMod = 1;
constexpr int AltKeyMod = 2;
constexpr int CtrlKeyMod = 3;

constexpr int LeftMouseButtonMod = 4;
constexpr int RightMouseButtonMod = 5;
constexpr int MiddleMouseButtonMod = 6;

static constexpr int VIEWPORT_INTERACTIONS_DEFAULT_PRIORITY = FInputCapturePriority::DEFAULT_TOOL_PRIORITY - 1;
static constexpr int DRAG_TOOLS_DEFAULT_PRIORITY = FInputCapturePriority::DEFAULT_GIZMO_PRIORITY - 1;
static constexpr int DRAG_CONFIRMED_PRIORITY = FInputCapturePriority::DEFAULT_TOOL_PRIORITY + 5;
static constexpr int CLICK_PRIORITY = FInputCapturePriority::DEFAULT_TOOL_PRIORITY + 6;
static constexpr int DRAG_PRIORITY = FInputCapturePriority::DEFAULT_TOOL_PRIORITY + 7;

// Higher priority for behaviors needing multiple buttons, so that capture stealing can handle those
static constexpr int MULTIBUTTON_DRAG_CONFIRMED_PRIORITY = FInputCapturePriority::DEFAULT_GIZMO_PRIORITY + 1;
static constexpr int MULTIBUTTON_DRAG_PRIORITY = FInputCapturePriority::DEFAULT_GIZMO_PRIORITY + 2;

/**
 * Possible types of Viewport Interactions.
 * Use by FEditorViewportClient to check whether a specific interaction is handled by an ITF-based interaction, or if it
 * should be handled by legacy logic
 */

// Camera Movement
static FName Zoom = TEXT("Zoom");
static FName Orbit = TEXT("Orbit");
static FName CameraDrag= TEXT("CameraDrag");
static FName CameraTranslate = TEXT("CameraTranslate");
static FName CameraRotate = TEXT("CameraRotate");
static FName FOV = TEXT("FOV");
static FName Commands = TEXT("Commands");

// Clicking
static FName SingleClick = TEXT("SingleClick");
static FName DoubleClick = TEXT("DoubleClick");
static FName ContextMenu = TEXT("ContextMenu");

// Drag Tools
static FName BoxSelect = TEXT("BoxSelect");
static FName FrustumSelect = TEXT("FrustumSelect");
static FName Measure = TEXT("Measure");
static FName ViewportChange = TEXT("ViewportChange");
static FName DuplicateDrag = TEXT("DuplicateDrag");
static FName DragMovesCamera = TEXT("DragMovesCamera");

// We use these strings to group Behavior Inputs so that we can selectively remove them if needed, without touching other inputs we might add (e.g. the ones added by Initialize)
static const FName DefaultGroupName = TEXT("ViewportInteractions");
static const FName CameraAndSelectionGroupName = TEXT("CameraAndSelection");
static const FName DragToolsGroupName = TEXT("DragTools");

} // namespace UE::Editor::ViewportInteractions

/**
 * Base class used to implement viewport interactions.
 * Has some helper functions to check if Shift, Alt, Ctrl modifier keys and Mouse Button keys are down.
 * Tick can be used for code which needs to affect things like camera movements in Editor Viewport Client
 */
UCLASS(MinimalAPI, Transient, Abstract)
class UViewportInteraction : public UObject
{
	GENERATED_BODY()

public:
	UE_API UViewportInteraction();

	UE_API bool IsShiftDown() const;
	UE_API bool IsAltDown() const;
	UE_API bool IsCtrlDown() const;

	UE_API bool IsLeftMouseButtonDown() const;
	UE_API bool IsMiddleMouseButtonDown() const;
	UE_API bool IsRightMouseButtonDown() const;

	UE_API bool IsAnyMouseButtonDown() const;

	UE_API bool IsMouseLooking() const;

	UE_API void SetEnabled(bool bInEnabled);
	UE_API bool IsEnabled() const;

	/** Called when the interaction is removed from its behavior source. Override to make sure the interaction is properly cleaned up */
	virtual void Shutdown() {}

	/** Called every frame. */
	virtual void Tick(float InDeltaTime) const {}
	
	/** Called every frame to render tools to a 2D canvas */
	virtual void Render(const FSceneView* InView, FCanvas* InCanvas, EViewInteractionState InteractionState) {}

	TArray<TObjectPtr<UInputBehavior>> GetInputBehaviors()
	{
		return InputBehaviors;
	}

	UE_API FName GetInteractionName() const;

	/**
	 * The Group this interaction belongs to.
	 */
	UE_API FName GetInteractionGroup() const;

	/**
	 * Initialization code which can be expanded by derived classes
	 */
	UE_API virtual void Initialize(UViewportInteractionsBehaviorSource* const InViewportInteractionsBehaviorSource);

	UE_API UViewportInteractionsBehaviorSource* GetViewportInteractionsBehaviorSource() const;

	//~ Begin UObject
	UE_API virtual void BeginDestroy() override;
	//~ End UObject

	/**
	 * Checks if the provided Mode is supported by this interaction.
	 * Used to know whether this interaction should be added or not to the current Mode.
	 * Should be called on the class CDO to avoid instantiating interactions which might not be used.
	 */
	bool IsCurrentModeSupported(const FEditorModeTools* InModeTools) const;

protected:
	UE_API FEditorModeTools* GetModeTools() const;
	UE_API FEditorViewportClient* GetEditorViewportClient() const;

	/**
	 * Define what should happen to UInputBehavior(s) when an "observed" command chord changes
	 */
	virtual void OnCommandChordChanged()
	{
	}

	/**
	 * Return a list of commands used by a key-based UInputBehavior.
	 * Used for its initialization, or its refresh, whenever a command chord changes
	 */
	virtual TArray<TSharedPtr<FUICommandInfo>> GetCommands() const
	{
		return {};
	}

	UE_API void RegisterInputBehavior(UInputBehavior* InBehavior);
	UE_API void RegisterInputBehaviors(TArray<UInputBehavior*> InBehaviors);

	virtual TArray<FEditorModeID> GetUnsupportedModes() const { return {}; }

	UPROPERTY()
	TWeakObjectPtr<UViewportInteractionsBehaviorSource> ViewportInteractionsBehaviorSource;

	bool bEnabled = true;

	FName ToolType;

	/**
	 * Name for this interaction, used by Viewport Interactions Behavior Source to identify it.
	 * If NAME_None, static class name will be used.
	 */
	FName InteractionName = NAME_None;

	/**
	 * The Group this interaction belongs to. It can be specified to allow the selective removal/unregistering of interactions.
	 * If NAME_None, a default group will be used.
	 */
	FName GroupName = NAME_None;

private:
	UE_API void OnUserDefinedChordChanged(const FUICommandInfo& InCommandInfo);

	UPROPERTY()
	TArray<TObjectPtr<UInputBehavior>> InputBehaviors;

	FDelegateHandle OnChordChangedDelegateHandle;
};

#undef UE_API
