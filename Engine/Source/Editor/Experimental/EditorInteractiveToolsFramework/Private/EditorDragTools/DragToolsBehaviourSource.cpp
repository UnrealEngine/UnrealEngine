// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorDragTools/DragToolsBehaviourSource.h"
#include "BaseBehaviors/ClickDragBehavior.h"
#include "BaseBehaviors/KeyAsModifierInputBehavior.h"
#include "EditorDragTools/EditorBoxSelect.h"
#include "EditorDragTools/EditorDragToolBehaviorTarget.h"
#include "EditorDragTools/EditorFrustumSelect.h"
#include "EditorDragTools/EditorMeasureTool.h"
#include "EditorDragTools/EditorViewportChange.h"
#include "EditorModeManager.h"
#include "EditorDragTools/EditorDuplicateDragSelection.h"
#include "EditorDragTools/EditorMoveCameraWithObject.h"
#include "Tools/EdModeInteractiveToolsContext.h"

void UDragToolsBehaviorSource::Initialize(const UEditorInteractiveToolsContext* InInteractiveToolsContext)
{
	if (!InInteractiveToolsContext)
	{
		return;
	}

	TObjectPtr<UInteractiveToolManager> ToolManager = InInteractiveToolsContext->ToolManager;
	if (!ToolManager)
	{
		return;
	}

	IToolsContextQueriesAPI* ContextQueriesAPI = ToolManager->GetContextQueriesAPI();
	if (!ContextQueriesAPI)
	{
		return;
	}

	FEditorViewportClient* EditorViewportClient = nullptr;

	if (const FEditorModeTools* const ModeManager = InInteractiveToolsContext->GetParentEditorModeManager())
	{
		EditorViewportClient = ModeManager->GetFocusedViewportClient();
	}

	if (!EditorViewportClient)
	{
		FViewport* Viewport = ContextQueriesAPI->GetFocusedViewport();
		if (!Viewport)
		{
			return;
		}

		EditorViewportClient = static_cast<FEditorViewportClient*>(Viewport->GetClient());
		if (!EditorViewportClient)
		{
			return;
		}
	}

	BehaviorSet = NewObject<UInputBehaviorSet>();

	// In case New TRS Gizmos are enabled, we need Mouse Drag + Key modifier Drag Tools Behaviors to be processed before
	// the Gizmo ones, otherwise Drag Behaviors will never be triggered. See:
	// * UTransformGizmo::SetupBehaviors()			[DEFAULT_GIZMO_PRIORITY]
	// * UTransformGizmo::SetupIndirectBehaviors()	[DEFAULT_GIZMO_PRIORITY - 1]
	static constexpr int HANDLED_BEFORE_GIZMO_PRIORITY = FInputCapturePriority::DEFAULT_GIZMO_PRIORITY - 3;

	// Conversely, tools which are activated with just mouse buttons input (no key modifiers, mouse drag behavior only) need to be processed after Gizmo Behaviors
	static constexpr int HANDLED_AFTER_GIZMO_PRIORITY = FInputCapturePriority::DEFAULT_GIZMO_PRIORITY + 1;

	static constexpr int FRUSTUM_SELECT_PRIORITY = HANDLED_BEFORE_GIZMO_PRIORITY;
	static constexpr int VIEWPORT_CHANGE_PRIORITY = HANDLED_BEFORE_GIZMO_PRIORITY;
	static constexpr int BOX_SELECT_PRIORITY = HANDLED_AFTER_GIZMO_PRIORITY;
	static constexpr int MEASURE_PRIORITY = VIEWPORT_CHANGE_PRIORITY + 1;

	// Box Select
	{
		TSharedPtr<FEditorDragToolBehaviorTarget> BoxSelectTool = MakeShared<FEditorBoxSelect>(EditorViewportClient);

		DragTools.Add(BoxSelectTool);

		// Add drag input behavior
		UClickDragInputBehavior* MouseBehavior = NewObject<UClickDragInputBehavior>();
		MouseBehavior->Initialize(BoxSelectTool.Get());
		MouseBehavior->SetDefaultPriority(BOX_SELECT_PRIORITY);
		BehaviorSet->Add(MouseBehavior);

		// Register modifier listeners
		UKeyAsModifierInputBehavior* KeyModifierInputBehavior = NewObject<UKeyAsModifierInputBehavior>();
		KeyModifierInputBehavior->Initialize(
			BoxSelectTool.Get(), UE::Editor::DragTools::ShiftKeyMod, FInputDeviceState::IsShiftKeyDown
		);
		KeyModifierInputBehavior->Initialize(
			BoxSelectTool.Get(), UE::Editor::DragTools::CtrlKeyMod, FInputDeviceState::IsCtrlKeyDown
		);
		KeyModifierInputBehavior->Initialize(
			BoxSelectTool.Get(), UE::Editor::DragTools::AltKeyMod, FInputDeviceState::IsAltKeyDown
		);
		KeyModifierInputBehavior->SetDefaultPriority(BOX_SELECT_PRIORITY);
		BehaviorSet->Add(KeyModifierInputBehavior);

		BoxSelectTool->OnActivateTool().AddUObject(this, &UDragToolsBehaviorSource::OnActivateTool, EDragTool::BoxSelect);
		BoxSelectTool->OnDeactivateTool().AddUObject(this, &UDragToolsBehaviorSource::OnDeactivateTool, EDragTool::BoxSelect);
	}

	// Frustum Select
	{
		TSharedPtr<FEditorDragToolBehaviorTarget> FrustumSelectTool =
			MakeShared<FEditorFrustumSelect>(EditorViewportClient);

		DragTools.Add(FrustumSelectTool);

		// Add drag input behavior
		UClickDragInputBehavior* MouseBehavior = NewObject<UClickDragInputBehavior>();
		MouseBehavior->Initialize(FrustumSelectTool.Get());
		MouseBehavior->SetDefaultPriority(FRUSTUM_SELECT_PRIORITY);
		MouseBehavior->SetUseLeftMouseButton();
		BehaviorSet->Add(MouseBehavior);

		// Register modifier listeners
		UKeyAsModifierInputBehavior* KeyModifierInputBehavior = NewObject<UKeyAsModifierInputBehavior>();
		KeyModifierInputBehavior->Initialize(
			FrustumSelectTool.Get(), UE::Editor::DragTools::ShiftKeyMod, FInputDeviceState::IsShiftKeyDown
		);
		KeyModifierInputBehavior->Initialize(
			FrustumSelectTool.Get(), UE::Editor::DragTools::CtrlKeyMod, FInputDeviceState::IsCtrlKeyDown
		);
		KeyModifierInputBehavior->Initialize(
			FrustumSelectTool.Get(), UE::Editor::DragTools::AltKeyMod, FInputDeviceState::IsAltKeyDown
		);
		KeyModifierInputBehavior->SetDefaultPriority(FRUSTUM_SELECT_PRIORITY);
		BehaviorSet->Add(KeyModifierInputBehavior);

		FrustumSelectTool->OnActivateTool().AddUObject(
			this, &UDragToolsBehaviorSource::OnActivateTool, EDragTool::FrustumSelect
		);
		FrustumSelectTool->OnDeactivateTool().AddUObject(
			this, &UDragToolsBehaviorSource::OnDeactivateTool, EDragTool::FrustumSelect
		);
	}

	// Measure
	{
		TSharedPtr<FEditorDragToolBehaviorTarget> MeasureTool = MakeShared<FEditorMeasureTool>(EditorViewportClient);

		DragTools.Add(MeasureTool);

		// Add drag input behavior
		UClickDragInputBehavior* MouseBehavior = NewObject<UClickDragInputBehavior>();
		MouseBehavior->Initialize(MeasureTool.Get());
		MouseBehavior->SetDefaultPriority(MEASURE_PRIORITY);
		MouseBehavior->SetUseMiddleMouseButton();
		BehaviorSet->Add(MouseBehavior);

		MeasureTool->OnActivateTool().AddUObject(this, &UDragToolsBehaviorSource::OnActivateTool, EDragTool::Measure);
		MeasureTool->OnDeactivateTool().AddUObject(this, &UDragToolsBehaviorSource::OnDeactivateTool, EDragTool::Measure);
	}

	// Viewport Change
	{
		// Requires Level Viewport Client specifically.
		// todo: Maybe we could move some code from Level Viewport Client to Editor Viewport Client, to make this more generic?
		if (EditorViewportClient->IsLevelEditorClient())
		{
			TSharedPtr<FEditorDragToolBehaviorTarget> ViewportChangeTool =
				MakeShared<FEditorViewportChange>(EditorViewportClient);

			DragTools.Add(ViewportChangeTool);

			// Add drag input behavior
			UClickDragInputBehavior* MouseBehavior = NewObject<UClickDragInputBehavior>();
			MouseBehavior->Initialize(ViewportChangeTool.Get());
			MouseBehavior->SetDefaultPriority(VIEWPORT_CHANGE_PRIORITY);
			MouseBehavior->SetUseMiddleMouseButton();
			BehaviorSet->Add(MouseBehavior);

			// Register modifier listeners
			UKeyAsModifierInputBehavior* KeyModifierInputBehavior = NewObject<UKeyAsModifierInputBehavior>();
			KeyModifierInputBehavior->Initialize(
				ViewportChangeTool.Get(), UE::Editor::DragTools::CtrlKeyMod, FInputDeviceState::IsCtrlKeyDown
			);
			KeyModifierInputBehavior->SetDefaultPriority(VIEWPORT_CHANGE_PRIORITY);
			BehaviorSet->Add(KeyModifierInputBehavior);

			ViewportChangeTool->OnActivateTool().AddUObject(
				this, &UDragToolsBehaviorSource::OnActivateTool, EDragTool::ViewportChange
			);
			ViewportChangeTool->OnDeactivateTool().AddUObject(
				this, &UDragToolsBehaviorSource::OnDeactivateTool, EDragTool::ViewportChange
			);
		}
	}

	// Duplicate Drag Tool
	{
		DuplicateDragSelection = MakeShared<FEditorDuplicateDragSelection>(ToolManager);
		UKeyAsModifierInputBehavior* KeyModifierInputBehavior = NewObject<UKeyAsModifierInputBehavior>();
		KeyModifierInputBehavior->Initialize(
			DuplicateDragSelection.Get(), UE::Editor::DragTools::AltKeyMod, FInputDeviceState::IsAltKeyDown
		);
		KeyModifierInputBehavior->SetDefaultPriority(HANDLED_BEFORE_GIZMO_PRIORITY);

		BehaviorSet->Add(KeyModifierInputBehavior);
	}

	// Move Camera with selection
	{
		MoveCameraWithObject = MakeShared<FEditorMoveCameraWithObject>(ToolManager);

		UKeyAsModifierInputBehavior* KeyModifierInputBehavior = NewObject<UKeyAsModifierInputBehavior>();
		KeyModifierInputBehavior->Initialize(MoveCameraWithObject.Get(), UE::Editor::DragTools::ShiftKeyMod, FInputDeviceState::IsShiftKeyDown);
		KeyModifierInputBehavior->SetDefaultPriority(HANDLED_BEFORE_GIZMO_PRIORITY);

		BehaviorSet->Add(KeyModifierInputBehavior);
	}
}

FEditorDragToolBehaviorTarget* UDragToolsBehaviorSource::GetActiveTool() const
{
	if (ActiveToolType >= 0)
	{
		int32 ToolIndex = GetToolIndex(static_cast<EDragTool::Type>(ActiveToolType));
		if (DragTools.IsValidIndex(ToolIndex))
		{
			if (const TSharedPtr<FEditorDragToolBehaviorTarget>& ActiveTool = DragTools[ToolIndex])
			{
				return ActiveTool.Get();
			}
		}
	}

	return nullptr;
}

int32 UDragToolsBehaviorSource::GetToolIndex(EDragTool::Type InDragToolType)
{
	// Please add tools in the same order as they appear in EDragTool declaration
	static TArray<int32> ToolIndexes = {
		EDragTool::BoxSelect, EDragTool::FrustumSelect, EDragTool::Measure, EDragTool::ViewportChange
	};

	int32 ToolIndex = ToolIndexes.Find(InDragToolType);
	if (ToolIndex != INDEX_NONE)
	{
		return ToolIndex;
	}

	return -1;
}

void UDragToolsBehaviorSource::OnActivateTool(EDragTool::Type InDragToolType)
{
	ActiveToolType = InDragToolType;
}

void UDragToolsBehaviorSource::OnDeactivateTool(EDragTool::Type InDragToolType)
{
	if (ActiveToolType == InDragToolType)
	{
		ActiveToolType = -1;
	}
}

void UDragToolsBehaviorSource::RenderTools(const FSceneView* InSceneView, FCanvas* InCanvas) const
{
	if (FEditorDragToolBehaviorTarget* ActiveDragTool = GetActiveTool())
	{
		ActiveDragTool->Render(InSceneView, InCanvas);
	}
}
