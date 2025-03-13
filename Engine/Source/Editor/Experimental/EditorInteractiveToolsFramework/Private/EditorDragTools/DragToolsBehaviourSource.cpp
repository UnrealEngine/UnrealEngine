// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorDragTools/DragToolsBehaviourSource.h"
#include "BaseBehaviors/ClickDragBehavior.h"
#include "BaseBehaviors/KeyAsModifierInputBehavior.h"
#include "EditorDragTools/EditorDragToolBehaviorTarget.h"
#include "EditorDragTools/EditorFrustumSelect.h"
#include "EditorModeManager.h"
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

	// In case New TRS Gizmos are enabled, we need Drag Tools to be processed before the Gizmo ones, otherwise Drag Behaviors will never be triggered.
	// See:
	// * UTransformGizmo::SetupBehaviors()			[DEFAULT_GIZMO_PRIORITY]
	// * UTransformGizmo::SetupIndirectBehaviors()	[DEFAULT_GIZMO_PRIORITY-1]
	static constexpr int DEFAULT_DRAG_TOOLS_PRIORITY = FInputCapturePriority::DEFAULT_GIZMO_PRIORITY-2;

	// Frustum Select
	{
		TSharedPtr<FEditorDragToolBehaviorTarget> FrustumSelectTool;

		// Some Drag Tools require or can make use specifically of Level Viewport Client.
		if (EditorViewportClient->IsLevelEditorClient())
		{
			// Initialize using Level Viewport Client if available
			FLevelEditorViewportClient* LevelViewportClient = static_cast<FLevelEditorViewportClient*>(EditorViewportClient);
			FrustumSelectTool = MakeShared<FEditorFrustumSelect>(LevelViewportClient);
		}
		else
		{
			FrustumSelectTool = MakeShared<FEditorFrustumSelect>(EditorViewportClient);
		}

		DragTools.Add(FrustumSelectTool);

		// Add drag input behavior
		UClickDragInputBehavior* MouseBehavior = NewObject<UClickDragInputBehavior>();
		MouseBehavior->Initialize(FrustumSelectTool.Get());
		MouseBehavior->SetDefaultPriority(DEFAULT_DRAG_TOOLS_PRIORITY);
		BehaviorSet->Add(MouseBehavior);

		constexpr int ShiftKeyMod = 1;
		constexpr int AltKeyMod = 2;
		constexpr int CtrlKeyMod = 3;

		// Register modifier listeners
		UKeyAsModifierInputBehavior* KeyModifierInputBehavior = NewObject<UKeyAsModifierInputBehavior>();
		KeyModifierInputBehavior->Initialize(FrustumSelectTool.Get(), ShiftKeyMod, FInputDeviceState::IsShiftKeyDown);
		KeyModifierInputBehavior->Initialize(FrustumSelectTool.Get(), CtrlKeyMod, FInputDeviceState::IsCtrlKeyDown);
		KeyModifierInputBehavior->Initialize(FrustumSelectTool.Get(), AltKeyMod, FInputDeviceState::IsAltKeyDown);
		KeyModifierInputBehavior->SetDefaultPriority(DEFAULT_DRAG_TOOLS_PRIORITY);
		BehaviorSet->Add(KeyModifierInputBehavior);

		FrustumSelectTool->OnActivateTool().AddUObject(
			this, &UDragToolsBehaviorSource::OnActivateTool, EDragTool::FrustumSelect
		);
		FrustumSelectTool->OnDeactivateTool().AddUObject(
			this, &UDragToolsBehaviorSource::OnDeactivateTool, EDragTool::FrustumSelect
		);
	}

	// Add other drag tools
}

FEditorDragToolBehaviorTarget* UDragToolsBehaviorSource::GetActiveTool() const
{
	if (ActiveToolType > 0)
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
	static TArray<int32> ToolIndexes = { EDragTool::FrustumSelect };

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
