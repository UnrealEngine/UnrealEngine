// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InputState.h"
#include "Math/Vector2D.h"
#include "Templates/PimplPtr.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"

class FCanvas;
class IToolsContextRenderAPI;
class UCharacterTattooBuilderInteractiveTool;
class UTexture2D;

/**
 * Viewport gestures of the tattoo ITF tool: hover ghost, click to place, select and drag on body, gizmo
 * handles, Esc. States: Idle -> Hover(armed) -> PressPlace -> Placed; Idle -> PressStamp -> Dragging(Move|Rotate|Resize) ->
 * Committed|Cancelled. Every sample is computed from the press snapshot (no drift). Owns the gizmo and the hover ghost; the tool
 * forwards its behaviour targets here. Game thread.
 */
class FCharacterTattooBuilderViewportGestures : public TSharedFromThis<FCharacterTattooBuilderViewportGestures>
{
public:
	/** Modifier ids registered on the click-drag behaviour (UClickDragInputBehavior::Modifiers). */
	static constexpr int32 RotateSnapModifierId = 1;
	static constexpr int32 AspectLockInvertModifierId = 2;

	explicit FCharacterTattooBuilderViewportGestures(TNotNull<UCharacterTattooBuilderInteractiveTool*> InTool);
	~FCharacterTattooBuilderViewportGestures();

	/** Click-drag (select button from Config->Input.SelectButton). */
	FInputRayHit CanBeginClickDrag(const FInputDeviceRay& InPressPos);
	void OnPress(const FInputDeviceRay& InPressPos);
	void OnDrag(const FInputDeviceRay& InDragPos);
	void OnRelease(const FInputDeviceRay& InReleasePos);
	void OnTerminate();

	/** Hover (ghost of the armed artwork, handle highlight). */
	FInputRayHit BeginHoverHitTest(const FInputDeviceRay& InPos);
	void OnBeginHover(const FInputDeviceRay& InPos);
	bool OnUpdateHover(const FInputDeviceRay& InPos);
	void OnEndHover();

	/** RotateSnapModifierId / AspectLockInvertModifierId changed. */
	void OnModifier(int32 InModifierId, bool bInIsOn);

	/** Picker tick, hover sample, ghost slot. */
	void Tick(float InDeltaTime);
	/** Ghost (Patch mode), gizmo lines, selection points. */
	void Render(IToolsContextRenderAPI* InRenderAPI);
	/** Handle discs at pixel sizes x DPI. */
	void DrawHUD(FCanvas* InCanvas, IToolsContextRenderAPI* InRenderAPI);

	/** True while a press/drag gesture is live. */
	bool IsGestureActive() const;
	/**
	 * Esc (CancelGesture): a live gesture is cancelled (start restored, no undo entry); else the armed artwork is disarmed
	 * (placement mode back to UV); else the selection is cleared. True when something was cancelled.
	 */
	bool Cancel();

	/**
	 * The view-model's ViewportDropHandler: places InArtwork at a screen position (bInCommit) or shows its ghost there (hover
	 * feedback). False when the position is not over visible skin.
	 */
	bool HandleViewportDrop(const FVector2D& InScreenPosition, UTexture2D* InArtwork, FName InPresetId, bool bInCommit);

	/** Restores everything the gestures changed on the host (overlay materials, forced LOD), cancels a live gesture, clears the ghost. */
	void Shutdown();

private:
	/** Gesture state, press snapshot, gizmo, ghost, visibility gate cache. */
	struct FImpl;
	TPimplPtr<FImpl> Impl;
};
