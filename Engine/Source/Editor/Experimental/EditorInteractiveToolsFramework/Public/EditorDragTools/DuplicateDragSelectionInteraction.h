// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseGizmos/TransformProxy.h"
#include "ViewportInteractions/ViewportInteraction.h"

#include "DuplicateDragSelectionInteraction.generated.h"

class FLevelEditorViewportClient;
class FScopedTransaction;
class UEditorTransformGizmo;
class UInteractiveToolManager;
class UTransformProxy;

/**
 * Listens for key press of a specified modifier key, and if Level Viewport Gizmo is dragging, it duplicates current selection.
 * Currently used with Alt
 */
UCLASS(MinimalAPI, Transient)
class UDuplicateDragSelectionInteraction
	: public UViewportInteraction

{
	GENERATED_BODY()

public:
	UDuplicateDragSelectionInteraction();

	virtual void BeginDestroy() override;

	virtual void Shutdown() override;
	
protected:
	/**
	 * Duplicate the current selection
	 * @param bInSelectNewElements if newly created elements should be selected right after duplication
	 */
	static void DuplicateSelection(bool bInSelectNewElements);

	virtual void OnGizmoMovementBegin(UTransformProxy* InTransformProxy) override;
	virtual void OnGizmoMovementEnd(UTransformProxy* InTransformProxy) override;

	virtual void Initialize(UViewportInteractionsBehaviorSource* const InViewportInteractionsBehaviorSource) override;

private:
	void OnModifierKeyChanged(bool bInIsDown);

	bool ShouldDuplicate() const;

	bool bModifierKeyIsPressed = false;

	/** Keeps the duplicate + transform transaction alive between gizmo movement begin and end */
	TSharedPtr<FScopedTransaction> DuplicateTransaction;
};
