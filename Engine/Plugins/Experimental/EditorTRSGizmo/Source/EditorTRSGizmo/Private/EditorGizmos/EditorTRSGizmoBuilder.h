// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "EditorInteractiveGizmoSelectionBuilder.h"
#include "InteractiveGizmoBuilder.h"
#include "EditorGizmos/EditorTransformGizmoBuilder.h"

#include "EditorTRSGizmoBuilder.generated.h"

class UEditorTRSGizmo;
class UEditorTransformGizmoContextObject;
struct FGizmoCustomization;

/**
 * Gizmo builder for the TRS Gizmos
 */
UCLASS(MinimalAPI)
class UEditorTRSGizmoBuilder : public UEditorTransformGizmoBuilder
{
	GENERATED_BODY()

public:
	// UEditorInteractiveGizmoSelectionBuilder interface 
	virtual UInteractiveGizmo* BuildGizmo(const FToolBuilderState& SceneState) const override;
	virtual void UpdateGizmoForSelection(UInteractiveGizmo* Gizmo, const FToolBuilderState& SceneState) override;
};
