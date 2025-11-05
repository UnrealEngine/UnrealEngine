// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseGizmos/TransformProxy.h"
#include "EditorGizmos/TransformGizmo.h"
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

	void OnGizmoMovementBegin(UTransformProxy* InTransformProxy);
	void OnGizmoMovementEnd(UTransformProxy* InTransformProxy);

	void RegisterProxyDelegates();
	void Reset();

	void OnGizmoCreatedDelegate(UTransformGizmo* InTransformGizmo);
	void OnUsesNewTRSGizmosChanged(bool bInUseNewTRSGizmos);

	virtual void Initialize(UViewportInteractionsBehaviorSource* const InViewportInteractionsBehaviorSource) override;

private:
	void OnModifierKeyChanged(bool bInIsDown);

	UPROPERTY(Transient)
	TObjectPtr<UInteractiveToolManager> ToolManager;

	UPROPERTY(Transient)
	TObjectPtr<UEditorTransformGizmo> TransformGizmo;

	bool bGizmoIsDragged = false;
	bool bModifierKeyIsPressed = false;

	/** Keeps the duplicate + transform transaction alive between gizmo movement begin and end */
	TSharedPtr<FScopedTransaction> DuplicateTransaction;
};
