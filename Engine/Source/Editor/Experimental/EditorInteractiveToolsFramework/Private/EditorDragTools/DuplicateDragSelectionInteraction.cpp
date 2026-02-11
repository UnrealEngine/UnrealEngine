// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorDragTools/DuplicateDragSelectionInteraction.h"
#include "Editor/UnrealEdEngine.h"
#include "EditorDragTools/DragToolInteraction.h"
#include "EditorGizmos/EditorTransformGizmo.h"
#include "EditorInteractiveGizmoManager.h"
#include "LevelEditorViewport.h"
#include "ScopedTransaction.h"
#include "TransformGizmoEditorSettings.h"
#include "UnrealEdGlobals.h"
#include "EditorGizmos/TransformGizmoAccessor.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"

#define LOCTEXT_NAMESPACE "EditorDuplicateDragSelection"

UDuplicateDragSelectionInteraction::UDuplicateDragSelectionInteraction()
{
	InteractionName = UE::Editor::ViewportInteractions::DuplicateDrag;
}

void UDuplicateDragSelectionInteraction::Initialize(UViewportInteractionsBehaviorSource* const InViewportInteractionsBehaviorSource)
{
	Super::Initialize(InViewportInteractionsBehaviorSource);

	// Map to modifier key state change
	GetViewportInteractionsBehaviorSource()->OnAltKeyStateChanged().AddUObject(this, &UDuplicateDragSelectionInteraction::OnModifierKeyChanged);
}

void UDuplicateDragSelectionInteraction::BeginDestroy()
{
	Super::BeginDestroy();

	Shutdown();
}

void UDuplicateDragSelectionInteraction::Shutdown()
{
	if (UViewportInteractionsBehaviorSource* BehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		BehaviorSource->OnAltKeyStateChanged().RemoveAll(this);
	}
	DuplicateTransaction.Reset();
}

void UDuplicateDragSelectionInteraction::OnGizmoMovementBegin(UTransformProxy* InTransformProxy)
{
	const UEditorTransformGizmo* const TransformGizmo = GetViewportInteractionsBehaviorSource()->GetEditorTransformGizmo();
	if (!TransformGizmo)
	{
		return;
	}

	if (!ShouldDuplicate())
	{
		return;
	}

	if (bModifierKeyIsPressed && !TransformGizmo->IsIndirectManipulation())
	{
		DuplicateTransaction = MakeShared<FScopedTransaction>(LOCTEXT("DuplicateAndTransformTransactionName", "Duplicate and Transform"));

		// Duplicate selection and select the newly created objects
		constexpr bool bSelectNewElements = true;
		DuplicateSelection(bSelectNewElements);
	}
}

void UDuplicateDragSelectionInteraction::OnGizmoMovementEnd(UTransformProxy* InTransformProxy)
{
	DuplicateTransaction.Reset();
}

void UDuplicateDragSelectionInteraction::DuplicateSelection(bool bInSelectNewElements)
{
	// "Active" Component visualizers process inputs, so they might want to handle Alt + Drag differently (e.g. spline points editing)
	if (GUnrealEd->ComponentVisManager.IsActive())
	{
		return;
	}

	if (GCurrentLevelEditingViewportClient)
	{
		GCurrentLevelEditingViewportClient->DuplicateSelection(bInSelectNewElements);
	}
}

void UDuplicateDragSelectionInteraction::OnModifierKeyChanged(bool bInIsDown)
{
	// Nothing to do
	if (bModifierKeyIsPressed == bInIsDown)
	{
		return;
	}

	bModifierKeyIsPressed = bInIsDown;

	if (!ShouldDuplicate())
	{
		return;
	}


	// If already dragging, let's duplicate without selecting new objects
	// This will "drop" a copy of selection matching current drag transform
	if (GetViewportInteractionsBehaviorSource()->IsGizmoDragging() && bModifierKeyIsPressed)
	{
		constexpr bool bSelectNewElements = false;
		DuplicateSelection(bSelectNewElements);
	}
}

bool UDuplicateDragSelectionInteraction::ShouldDuplicate() const
{
	if (!IsEnabled())
	{
		return false;
	}

	const UEditorTransformGizmo* const TransformGizmo = GetViewportInteractionsBehaviorSource()->GetEditorTransformGizmo();
	if (!TransformGizmo)
	{
		return false;
	}

	// Always duplicate on Translate. Duplicate on Rotate only if appropriate flag is enabled. Never duplicate on Scale.
	EGizmoTransformMode TransformMode = UE::Editor::InteractiveToolsFramework::FTransformGizmoAccessor().GetCurrentMode(*TransformGizmo);
	if ((TransformMode == EGizmoTransformMode::Rotate && !GetDefault<UTransformGizmoEditorSettings>()->GizmosParameters.bDragDuplicateOnRotation) ||
		TransformMode == EGizmoTransformMode::Scale)
	{
		return false;
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
