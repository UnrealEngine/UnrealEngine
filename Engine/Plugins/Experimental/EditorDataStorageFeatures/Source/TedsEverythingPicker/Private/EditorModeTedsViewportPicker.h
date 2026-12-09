// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InputCoreTypes.h"
#include "EdMode.h"
#include "DataStorage/Handles.h"

class UTedsViewportPickerInteraction;
class FEditorViewportClient;
class FViewport;
class SWindow;
class UViewportInteractionsBehaviorSource;
class HHitProxy;

/** Editor mode id for the viewport element picker. */
extern const FEditorModeID EM_TedsViewportPicker;

namespace UE::Editor::DataStorage::Picker
{
	/**
	 * Begin picking a TEDS row by clicking on its object in a viewport (eyedropper).
	 *
	 * @param ModeTools		The mode manager whose viewports the pick runs in.
	 * @param Filter		Decides which hovered rows are selectable. Unset accepts any row reachable via the TEDS bridge.
	 * @param OnSelected	Called with the row when a valid object is clicked.
	 */
	void BeginTedsViewportPickingMode(
		FEditorModeTools* ModeTools,
		TFunction<bool(RowHandle)> Filter,
		TFunction<void(RowHandle)> OnSelected);

	enum class ETedsViewportPickState : uint8
	{
		NotOverViewport,
		OverViewport,
		OverIncompatibleObject,
		OverObject,
	};
}

/**
 * Editor mode used to pick a TEDS row by clicking its object in the viewport.
 * Resolves the hovered viewport hit-proxy to a typed-element handle, bridges that to a TEDS row, and reports
 * the row through callbacks. Mostly mirrors FEdModeActorPicker.
 */
class FEdModeTedsViewportPicker : public FEdMode
{
public:
	using RowHandle = UE::Editor::DataStorage::RowHandle;

	FEdModeTedsViewportPicker();

	//~ Begin FEdMode interface
	virtual void Tick(FEditorViewportClient* ViewportClient, float DeltaTime) override;
	virtual bool MouseEnter(FEditorViewportClient* ViewportClient, FViewport* Viewport, int32 x, int32 y) override;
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
	//~ End FEdMode interface

	/** Text shown near the cursor describing the current pick state. */
	FText GetCursorDecoratorText() const;

	void UpdateHovered(const HHitProxy* HitProxy);

	/** Forget the hovered object, e.g. once the cursor moves off it onto empty space in the viewport. */
	void ClearHovered();

	void OnTrySelect(const HHitProxy* HitProxy);
	bool IsRowValid(UE::Editor::DataStorage::RowHandle Row) const;

	bool IsPickingViewport(FEditorViewportClient* ViewportClient) const;

	/** Current pick state. */
	UE::Editor::DataStorage::Picker::ETedsViewportPickState PickState = UE::Editor::DataStorage::Picker::ETedsViewportPickState::NotOverViewport;

	/** Callbacks used to pick rows. */
	TFunction<void(RowHandle)> OnRowSelectedWithPicker = TFunction<void(RowHandle)>();
	TFunction<bool(RowHandle)> RowFilterPredicate = TFunction<bool(RowHandle)>();

private:
	/** The window that owns the cursor decorator widget. */
	TSharedPtr<SWindow> CursorDecoratorWindow;

	/** The TEDS row of the object currently under the cursor in the viewport.*/
	UE::Editor::DataStorage::RowHandle HoveredRow = UE::Editor::DataStorage::InvalidRowHandle;

	FText GetRowDisplayLabel(UE::Editor::DataStorage::RowHandle Row) const;

	void OnBuildViewportInteractions(UViewportInteractionsBehaviorSource* Source);
	TWeakObjectPtr<UTedsViewportPickerInteraction> ViewportInteraction;

	/**
	* Hide/restore gizmo in InViewportClient
	* @param bSuppress			If bSuppress is true and a valid InViewportClient is passed in, the gizmo will be hidden. If bSuppress is false, the gizmo will be restored.
	* @param InViewportClient	Viewport client to hide/restore gizmo in
	*/
	void SuppressGizmoVisibility(const bool bSuppress, FEditorViewportClient* InViewportClient = nullptr);
	TFunction<void()> RestoreGizmoVisibilityFunc = TFunction<void()>();

	void OnApplicationDeactivated(const bool bIsActive);
	FDelegateHandle OnApplicationDeactivatedHandle;

	/**
	 * Cancels the pick on Escape wherever keyboard focus is. The pick is usually started from a menu that is dismissed right away, so focus
	 * is rarely in the viewport and InputKey wouldn't see the key.
	 */
	class FEscapeKeyProcessor;
	TSharedPtr<FEscapeKeyProcessor> EscapeKeyProcessor;
};
