// Copyright Epic Games, Inc. All Rights Reserved.

#include "LevelViewportClickSelection.h"
#include "BaseBehaviors/DoubleClickBehavior.h"
#include "Editor/UnrealEdEngine.h"
#include "EditorModeManager.h"
#include "EngineUtils.h"
#include "HModel.h"
#include "SceneView.h"
#include "Subsystems/BrushEditingSubsystem.h"
#include "UnrealEdGlobals.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"
#include "ViewportSelectionUtilities.h"

namespace UE::Editor::LevelViewportInteractions
{

// See FLevelEditorViewportClient::ProcessClick for reference.
// This might look simplified, since ViewportSelectionUtilities::ClickElement is likely handling some cases which are never hit in the original code
void ProcessClick(FEditorViewportClient* InEditorViewportClient, const FViewportClick& InViewportClick, HHitProxy* InHitProxy)
{
	if (!InEditorViewportClient)
	{
		return;
	}

	if (!InEditorViewportClient->IsLevelEditorClient())
	{
		return;
	}

	FEditorModeTools* ModeTools = InEditorViewportClient->GetModeTools();
	if (!ModeTools)
	{
		return;
	}

	UBrushEditingSubsystem* BrushSubsystem = GEditor->GetEditorSubsystem<UBrushEditingSubsystem>();

	if (ModeTools->HandleClick(InEditorViewportClient, InHitProxy, InViewportClick))
	{
		return;
	}

	const FTypedElementHandle HitElement = InHitProxy ? InHitProxy->GetElementHandle() : FTypedElementHandle();

	if (InHitProxy == nullptr)
	{
		UE::Editor::ViewportSelectionUtilities::ClickBackdrop(InEditorViewportClient,InViewportClick);
	}
	else if (GUnrealEd->ComponentVisManager.HandleClick(InEditorViewportClient, InHitProxy, InViewportClick))
	{
		// Component vis manager handled the click
	}
	else if (HitElement && UE::Editor::ViewportSelectionUtilities::ClickElement(InEditorViewportClient, HitElement, InViewportClick))
	{
		// Element handled the click
	}
	else if (InHitProxy->IsA(HBSPBrushVert::StaticGetType()) && static_cast<HBSPBrushVert*>(InHitProxy)->Brush.IsValid())
	{
		FVector Vertex = FVector(*static_cast<HBSPBrushVert*>(InHitProxy)->Vertex);
		UE::Editor::ViewportSelectionUtilities::ClickBrushVertex(InEditorViewportClient, static_cast<HBSPBrushVert*>(InHitProxy)->Brush.Get(),&Vertex,InViewportClick);
	}
	else if (InHitProxy->IsA(HStaticMeshVert::StaticGetType()))
	{
		UE::Editor::ViewportSelectionUtilities::ClickStaticMeshVertex(InEditorViewportClient,
			static_cast<HStaticMeshVert*>(InHitProxy)->Actor,
			static_cast<HStaticMeshVert*>(InHitProxy)->Vertex,InViewportClick);
	}
	else if (BrushSubsystem && BrushSubsystem->ProcessClickOnBrushGeometry(InEditorViewportClient, InHitProxy, InViewportClick))
	{
		// Handled by the brush subsystem
	}
	else if (InHitProxy->IsA(HModel::StaticGetType()))
	{
		HModel* ModelHit = static_cast<HModel*>(InHitProxy);

		// Compute the viewport's current view family.
		FSceneViewFamilyContext ViewFamily(FSceneViewFamily::ConstructionValues( InEditorViewportClient->Viewport, InEditorViewportClient->GetScene(), InEditorViewportClient->EngineShowFlags ));
		FSceneView* SceneView = InEditorViewportClient->CalcSceneView( &ViewFamily );

		uint32 SurfaceIndex = INDEX_NONE;
		if(ModelHit->ResolveSurface(SceneView,InViewportClick.GetClickPos().X,InViewportClick.GetClickPos().Y,SurfaceIndex))
		{
			UE::Editor::ViewportSelectionUtilities::ClickSurface(InEditorViewportClient, ModelHit->GetModel(),SurfaceIndex,InViewportClick);
		}
	}
	else if (InHitProxy->IsA(HLevelSocketProxy::StaticGetType()))
	{
		UE::Editor::ViewportSelectionUtilities::ClickLevelSocket(InEditorViewportClient, InHitProxy, InViewportClick);
	}
}
}

ULevelViewportClickSelection::ULevelViewportClickSelection()
{
	InteractionName = TEXT("Level Viewport Click Selection");
	Groups = { UE::Editor::ViewportInteractions::ViewportClick };
}

void ULevelViewportClickSelection::ProcessClick_Internal(const FViewportClick& InViewportClick, HHitProxy* InHitProxy, FSceneView& View)
{
	UE::Editor::ViewportInteractions::LOG(*InteractionName.ToString());
	UE::Editor::LevelViewportInteractions::ProcessClick(GetEditorViewportClient(), InViewportClick, InHitProxy);
}

ULevelViewportClickContextMenu::ULevelViewportClickContextMenu()
{
	InteractionName = TEXT("Level Viewport Context Menu");
	Groups = { UE::Editor::ViewportInteractions::ViewportClick };

	MouseButton = EKeys::RightMouseButton;

	if (TStrongObjectPtr<USingleClickInputBehavior> SingleClickInputBehavior = SingleClickInputBehaviorWeak.Pin())
	{
		SingleClickInputBehavior->SetUseRightMouseButton();
	}
}

ULevelViewportSetPivot::ULevelViewportSetPivot()
{
	InteractionName = TEXT("Level Viewport Middle Click");
	Groups = { UE::Editor::ViewportInteractions::ViewportClick };

	MouseButton = EKeys::MiddleMouseButton;

	if (TStrongObjectPtr<USingleClickInputBehavior> SingleClickInputBehavior = SingleClickInputBehaviorWeak.Pin())
	{
		SingleClickInputBehavior->SetUseMiddleMouseButton();
		SingleClickInputBehavior->ModifierCheckFunc = [](const FInputDeviceState& InputDeviceState)
		{
			return InputDeviceState.bAltKeyDown;
		};
	}
}

void ULevelViewportSetPivot::ProcessClick_Internal(const FViewportClick& InViewportClick, HHitProxy* InHitProxy, FSceneView& View)
{
	if (GEditor)
	{
		// This only sets the pivot for the _next_ transform interaction.
		// The position of the pivot will be reset as soon as the next transform interaction completes.
		// This is consistent with legacy behavior
		GEditor->SetPivot(GEditor->ClickLocation, true, false, true);
	}
}

ULevelViewportDoubleClick::ULevelViewportDoubleClick()
{
	UDoubleClickInputBehavior* DoubleClickInputBehavior = NewObject<UDoubleClickInputBehavior>();
	DoubleClickInputBehavior->Initialize(this);
	DoubleClickInputBehavior->SetDefaultPriority(FInputCapturePriority::DEFAULT_GIZMO_PRIORITY - 1);

	InteractionName = TEXT("Level Viewport Double Click");
	Groups = { UE::Editor::ViewportInteractions::ViewportClick };

	RegisterInputBehavior(DoubleClickInputBehavior);
}
