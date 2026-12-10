// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Delegates/IDelegateInstance.h"
#include "HAL/Platform.h"
#include "Math/Axis.h"
#include "Math/MathFwd.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Tools/Modes.h"
#include "UnrealWidgetFwd.h"

class AActor;
class FEditorViewportClientBase;
class FViewport;
class IGizmoStateTarget;
class UInteractiveToolsContext;
class UObject;
class UTypedElementSelectionSet;
struct FConvexVolume;
struct FGizmoState;

/**
 * Numeric mirror of UnrealEd's EEditAction::Type, so mode-manager edit-action queries can cross the
 * module boundary without the UnrealEd header (the enum stays UnrealEd-owned).
 */
namespace ModeInteractionEditAction
{
	inline constexpr int32 Skip = 0;
	inline constexpr int32 Process = 1;
	inline constexpr int32 Halt = 2;
}

/**
 * Module-clean interaction surface of an editor mode manager (FEditorModeTools implements this).
 * Lets viewport-interaction code (EditorInteractiveToolsFramework) drive widget mode, selection,
 * mode activation and gizmo transform state on a mode manager instance without linking UnrealEd.
 */
class IEditorModeInteractionContext
{
public:
	virtual ~IEditorModeInteractionContext() = default;

	/** The mode manager's interactive tools context, as the InteractiveToolsFramework base type. */
	virtual UInteractiveToolsContext* GetModeManagerToolsContext() const = 0;

	// --- Widget ---

	virtual UE::Widget::EWidgetMode GetWidgetMode() const = 0;
	virtual void SetWidgetMode(UE::Widget::EWidgetMode InWidgetMode) = 0;
	virtual float GetWidgetScale() const = 0;
	virtual EAxisList::Type GetWidgetAxisToDraw(UE::Widget::EWidgetMode InWidgetMode) const = 0;
	virtual bool GetShowWidget() const = 0;
	virtual bool UsesTransformWidget() const = 0;
	virtual bool UsesViewportITF() const = 0;
	virtual bool SupportsViewportITF() const = 0;

	/**
	 * Registers a widget-mode-changed handler bound to BoundObject (weak: it will not fire once
	 * BoundObject is invalid), unless one is already bound to BoundObject. Returns the new binding's
	 * handle, or an invalid handle when BoundObject already had one.
	 */
	virtual FDelegateHandle AddUniqueWidgetModeChangedHandler(UObject* BoundObject, TFunction<void(UE::Widget::EWidgetMode)> Callback) = 0;

	/** Removes all widget-mode-changed handlers bound to BoundObject. */
	virtual void RemoveWidgetModeChangedHandlers(const UObject* BoundObject) = 0;

	// --- Coordinate system ---

	virtual ECoordSystem GetCoordSystem(bool bGetRawValue = false) const = 0;
	virtual void SetCoordSystem(ECoordSystem NewCoordSystem) = 0;

	// --- Selection ---

	virtual UTypedElementSelectionSet* GetEditorSelectionSet() const = 0;
	virtual void SelectNone() = 0;
	virtual bool BoxSelect(FBox& InBox, bool InSelect) = 0;
	virtual bool FrustumSelect(const FConvexVolume& InFrustum, FEditorViewportClientBase* InViewportClient, bool InSelect) = 0;

	/**
	 * Commits a marquee frustum selection to any interactive tool the mode manager hosts (e.g. visualizer tools).
	 * Called by the drag tools after the modes (FrustumSelect) declined the marquee and before the component visualizers.
	 * Returns true if a consumer handled the selection.
	 */
	virtual bool HandleToolFrustumSelect(const FConvexVolume& InFrustum, bool bAdd) { return false; }

	/** Ortho-viewport equivalent of HandleToolFrustumSelect, taking the marquee's world-space box. */
	virtual bool HandleToolBoxSelect(const FBox& InBox, bool bAdd) { return false; }

	/** True if something wants per-frame frustum-select previews */
	virtual bool WantsFrustumSelectPreview() const { return false; }

	/** Previews the pending frustum selection each frame during a marquee drag. */
	virtual void PreviewFrustumSelect(const FConvexVolume& InFrustum) {}

	/** Ortho-viewport equivalent of PreviewFrustumSelect, taking the marquee's world-space box. */
	virtual void PreviewBoxSelect(const FBox& InBox) {}

	/** Clears any preview state created by PreviewFrustumSelect/PreviewBoxSelect when the marquee drag ends or is cancelled. */
	virtual void ClearFrustumSelectPreview() {}

	// --- Gizmo transform state ---

	virtual bool BeginTransform(const FGizmoState& InState) = 0;
	virtual bool EndTransform(const FGizmoState& InState) const = 0;
	virtual bool OnTransformCanceled(const FGizmoState& InState) const = 0;
	virtual IGizmoStateTarget* GetGizmoStateTarget() = 0;

	// --- Modes ---

	virtual void AddDefaultMode(const FEditorModeID DefaultModeID) = 0;
	virtual void RemoveDefaultMode(const FEditorModeID DefaultModeID) = 0;
	virtual void ActivateMode(FEditorModeID InID, bool bToggle = false) = 0;
	virtual void DeactivateMode(FEditorModeID InID) = 0;
	virtual bool IsModeActive(FEditorModeID InID) const = 0;

	// --- Viewport clients ---

	virtual bool ReceivedFocus(FEditorViewportClientBase* InViewportClient, FViewport* Viewport) = 0;
	virtual FEditorViewportClientBase* GetFocusedViewportClient() const = 0;
	virtual FEditorViewportClientBase* GetHoveredViewportClient() const = 0;

	// --- Editing actions ---

	/** The active modes' drag-duplicate edit action, as a ModeInteractionEditAction value. */
	virtual int32 GetDragDuplicateAction() = 0;
	virtual void ActorsDuplicatedNotify(TArray<AActor*>& InPreDuplicateSelection, TArray<AActor*>& InPostDuplicateSelection, const bool bOffsetLocations) = 0;

	// --- Lifetime ---

	/** Weak handle to this context, backed by the mode manager's shared-pointer lifetime. */
	virtual TWeakPtr<IEditorModeInteractionContext> GetWeakContext() = 0;
};
