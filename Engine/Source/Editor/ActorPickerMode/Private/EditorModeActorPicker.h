// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Elements/Framework/TypedElementHandle.h"
#include "InputCoreTypes.h"
#include "EdMode.h"
#include "ActorPickerMode.h"

class UActorPickerViewportInteraction;
class FEditorViewportClient;
class FViewport;
class SWindow;
class UViewportInteractionsBehaviorSource;

namespace EPickState
{
	enum Type
	{
		NotOverViewport,
		OverViewport,
		OverIncompatibleActor,
		OverActor,
	};
}

/**
 * Editor mode used to interactively pick actors in the level editor viewports.
 */
class FEdModeActorPicker : public FEdMode
{
public:
	FEdModeActorPicker();

	/** Begin FEdMode interface */
	virtual void Tick(FEditorViewportClient* ViewportClient, float DeltaTime) override;
	virtual bool MouseEnter(FEditorViewportClient* ViewportClient, FViewport* Viewport,int32 x, int32 y) override;
	virtual bool MouseLeave(FEditorViewportClient* ViewportClient, FViewport* Viewport) override;
	virtual bool MouseMove(FEditorViewportClient* ViewportClient, FViewport* Viewport, int32 x, int32 y) override;
	virtual bool LostFocus(FEditorViewportClient* ViewportClient, FViewport* Viewport) override;
	virtual bool InputKey(FEditorViewportClient* ViewportClient, FViewport* Viewport, FKey Key, EInputEvent Event) override;
	virtual bool GetCursor(EMouseCursor::Type& OutCursor) const override;
	virtual bool UsesToolkits() const override;
	virtual bool IsCompatibleWith(FEditorModeID OtherModeID) const override;
	virtual void Enter() override;
	virtual void Exit() override;
	virtual bool RequiresLegacyViewportInteractions() const override { return false; }
	/** End FEdMode interface */

	/** Delegate used to display information about picking near the cursor */
	FText GetCursorDecoratorText() const;

	void UpdateHoveredActor(const HHitProxy* HitProxy);
	void OnTrySelectActor(const HHitProxy* HitProxy);
	
	bool IsActorValid(const AActor *const Actor) const;
	bool IsElementValid(const FTypedElementHandle& InElementHandle) const;

	/** Unbinds every picking delegate, so a new picking session cannot route through the previous session's callbacks. */
	void ResetPickingDelegates();

	/**
	 * Ends the element picking session without a pick, reporting that to its callback with an unset handle.
	 * Called when the mode is deactivated, which happens before its deferred Exit, when another session takes over the
	 * active mode, which never deactivates it, and again from Exit as a backstop that finds nothing left to report.
	 */
	void NotifyPickingCancelled();

	/** Flag for display state */
	TWeakObjectPtr<AActor> HoveredActor;

	/** The hovered element in element picking mode, where actors and components are hovered as elements too */
	FTypedElementHandle HoveredElementHandle;

	/** The object the hovered element resolved to, which can change without the element changing, as when the editing scope does */
	TWeakObjectPtr<UObject> HoveredPickedObject;

	/** Display name of the object the hovered element stands for, in element picking mode */
	FText HoveredElementDisplayName;

	/** Flag for display state */
	EPickState::Type PickState;

	/** The window that owns the decorator widget */
	TSharedPtr<SWindow> CursorDecoratorWindow;

	/** Delegates used to pick actors */
	FOnActorSelected OnActorSelected;
	FOnGetAllowedClasses OnGetAllowedClasses;
	FOnShouldFilterActor OnShouldFilterActor;

	/** Delegates used to pick typed elements (actors or entities) */
	FOnShouldFilterElement OnShouldFilterElement;
	FOnElementSelected OnElementSelected;

private:

	void OnEditorModeIDChanged(const FEditorModeID& InModeID, bool bIsEnteringMode);

	void OnBuildViewportInteractions(UViewportInteractionsBehaviorSource* Source);
	TWeakObjectPtr<UActorPickerViewportInteraction> ViewportInteraction;

	/** Enable/Disable viewport widget. */

	enum class WidgetVisibilityState : uint8
	{
		StoreAndHide,
		Restore
	};

	void UpdateWidgetVisibility(const WidgetVisibilityState InState, FEditorViewportClient* InViewportClient = nullptr);
	TFunction<void()> WidgetVisibilityFunction = TFunction<void()>();
};
