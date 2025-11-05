// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseGizmos/TransformProxy.h"
#include "EditorGizmos/TransformGizmo.h"
#include "ViewportInteractions/ViewportInteraction.h"

#include "MoveCameraWithObjectInteraction.generated.h"

#define UE_API EDITORINTERACTIVETOOLSFRAMEWORK_API

class FLevelEditorViewportClient;
class UEditorTransformGizmo;
class UInteractiveToolManager;
class UTransformProxy;

/**
 * Listens for key press of a specified modifier key, and if Level Viewport Gizmo is dragging, it will move the viewport camera along.
 * Currently used with Shift
 */
UCLASS(MinimalAPI, Transient)
class UMoveCameraWithObjectInteraction
	: public UViewportInteraction
{
	GENERATED_BODY()

public:
	UE_API UMoveCameraWithObjectInteraction();
	UE_API virtual void BeginDestroy() override;

	virtual void Initialize(UViewportInteractionsBehaviorSource* const InViewportInteractionsBehaviorSource) override;

	virtual void Shutdown() override;

protected:

	UE_API void OnShiftKeyChanged(bool bDown);
	UE_API void OnGizmoMovementBegin(UTransformProxy* InTransformProxy);
	UE_API void OnGizmoMovementEnd(UTransformProxy* InTransformProxy);

	UE_API void RegisterProxyDelegates();
	UE_API void UnregisterProxyDelegates();

	UE_API void OnGizmoCreatedDelegate(UTransformGizmo* InTransformGizmo);
	UE_API void OnUsesNewTRSGizmosChanged(bool bInUseNewTRSGizmos);

private:
	void UpdateCameraFollows() const;

	UPROPERTY(Transient)
	TObjectPtr<UInteractiveToolManager> ToolManager;
	UPROPERTY(Transient)
	TObjectPtr<UEditorTransformGizmo> TransformGizmo;

	bool bGizmoIsDragged = false;
	bool bIsModifierActive = false;

	FDelegateHandle OnBeginPivotEditDelegate;
	FDelegateHandle OnEndPivotEditDelegate;
	FDelegateHandle OnTransformChangedDelegate;
};

#undef UE_API
