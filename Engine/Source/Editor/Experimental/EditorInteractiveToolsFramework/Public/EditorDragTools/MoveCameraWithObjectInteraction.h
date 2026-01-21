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
	UE_API virtual void OnGizmoMovementBegin(UTransformProxy* InTransformProxy) override;
	UE_API virtual void OnGizmoMovementEnd(UTransformProxy* InTransformProxy) override;

private:
	void UpdateCameraFollows() const;

	bool bIsModifierActive = false;
};

#undef UE_API
