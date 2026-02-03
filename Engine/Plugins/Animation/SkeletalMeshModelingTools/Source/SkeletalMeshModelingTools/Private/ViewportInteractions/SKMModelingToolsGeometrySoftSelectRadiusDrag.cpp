// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportInteractions/SKMModelingToolsGeometrySoftSelectRadiusDrag.h"

#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "EditorViewportClient.h"
#include "MeshAdapterTransforms.h"
#include "SceneView.h"
#include "EditorDragTools/EditorViewportClientProxy.h"
#include "Selection/GeometrySelectionManager.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"


USkeletalMeshModelingToolsGeometrySoftSelectRadiusDragInteraction::USkeletalMeshModelingToolsGeometrySoftSelectRadiusDragInteraction()
{
	InteractionName = TEXT("Skeletal Mesh Modeling Tools Geometry Soft Select Radius Drag Interaction");
	
	UViewportClickDragBehavior* MouseBehavior = NewObject<UViewportClickDragBehavior>();
	MouseBehavior->Initialize(this);
	MouseBehavior->SetBindings({
		UE::Editor::ViewportInteractions::FButtonBinding(EKeys::LeftMouseButton).TriggersStart(),
		UE::Editor::ViewportInteractions::FButtonBinding(EKeys::B),
	});

	RegisterInputBehavior(MouseBehavior);
}

void USkeletalMeshModelingToolsGeometrySoftSelectRadiusDragInteraction::BindSelectionManager(UGeometrySelectionManager* InSelectionManager)
{
	SelectionManager = InSelectionManager;
}

void USkeletalMeshModelingToolsGeometrySoftSelectRadiusDragInteraction::Render(
	const FSceneView* View,
	FCanvas* Canvas,
    EViewInteractionState InteractionState
    )
{
	if (!IsDragging() || InteractionState != EViewInteractionState::Focused)
	{
		return;
	}

	if (!Canvas || !View)
	{
		return;
	}

	if (!SelectionManager->HasSelection())
	{
		return;
	}
	
	UE::Geometry::FFrame3d SelectionFrame; 
	SelectionManager->GetSelectionWorldFrame(SelectionFrame);

	double Radius = SelectionManager->GetSoftSelectionRadius();
	
	FVector2D OriginPixel; 
	View->WorldToPixel(SelectionFrame.Origin, OriginPixel);
	OriginPixel /= Canvas->GetDPIScale();

	FVector RadiusSamplePoint = SelectionFrame.Origin + View->GetViewUp() * Radius;
	FVector2D RadiusSamplePointPixel;
	View->WorldToPixel(RadiusSamplePoint, RadiusSamplePointPixel);
	RadiusSamplePointPixel /= Canvas->GetDPIScale();
	
	double PixelRadius = FMath::Abs(RadiusSamplePointPixel.Y - OriginPixel.Y);


	const int32 NumSides = FMath::Max(20, (int)PixelRadius / 25);
	const double AngleDelta = 2.0 * UE_PI / NumSides;
	const FVector2D AxisX(1., 0.);
	const FVector2D AxisY(0., -1.);
	FVector2D LastVertex = OriginPixel + AxisX * PixelRadius;

	for (int32 SideIndex = 0; SideIndex < NumSides; SideIndex++)
	{
		const double CurAngle = AngleDelta * (SideIndex + 1);
		const FVector2D Vertex = OriginPixel + (AxisX * FMath::Cos(CurAngle) + AxisY * FMath::Sin(CurAngle)) * PixelRadius;

		FCanvasLineItem LineItem{ FVector2D(LastVertex), FVector2D(Vertex) };
		LineItem.SetColor(FLinearColor::Green);
		Canvas->DrawItem(LineItem);

		LastVertex = Vertex;
	}

}

FInputRayHit USkeletalMeshModelingToolsGeometrySoftSelectRadiusDragInteraction::CanBeginClickDragSequence(const FInputDeviceRay& PressPos)
{
	if (IsEnabled())
	{
		if (SelectionManager->HasSelection())
		{
			return FInputRayHit(TNumericLimits<float>::Max()); // bHit is true.
		}
	}

	return FInputRayHit();
}

void USkeletalMeshModelingToolsGeometrySoftSelectRadiusDragInteraction::OnDragStart(const FInputDeviceRay& InPressPos)
{
	if (UViewportInteractionsBehaviorSource* BehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		BehaviorSource->SetMouseCursorOverride(EMouseCursor::Default);
	}

	Start = FVector(InPressPos.ScreenPosition.X, InPressPos.ScreenPosition.Y, 0);
	End = Start;
	
	SelectionManager->SetSoftSelectionEnabled(true);
	StartingRadius = SelectionManager->GetSoftSelectionRadius();

	bIsDragging = true;
	
	// Signal that this tool is now active
	OnActivateTool().Broadcast();

}

void USkeletalMeshModelingToolsGeometrySoftSelectRadiusDragInteraction::OnDrag(const FInputDeviceRay& InDragPos)
{
	End = FVector(InDragPos.ScreenPosition.X, InDragPos.ScreenPosition.Y, 0);
	static double Multiplier = 1;
	FEditorViewportClient* EditorViewportClient = GetEditorViewportClient();

	FSceneViewFamilyContext ViewFamily(
		FSceneViewFamily::ConstructionValues(EditorViewportClient->Viewport, EditorViewportClient->GetScene(), EditorViewportClient->EngineShowFlags)
		.SetRealtimeUpdate(EditorViewportClient->IsRealtime()));

	FSceneView* View = EditorViewportClient->CalcSceneView(&ViewFamily);

	UE::Geometry::FFrame3d SelectionFrame; 
	SelectionManager->GetSelectionWorldFrame(SelectionFrame);

	double SampleRadius = 10;
	
	FVector2D OriginPixel; 
	View->WorldToPixel(SelectionFrame.Origin, OriginPixel);

	FVector RadiusSamplePoint = SelectionFrame.Origin + View->GetViewUp() * SampleRadius;
	FVector2D RadiusSamplePointPixel;
	View->WorldToPixel(RadiusSamplePoint, RadiusSamplePointPixel);
	
	const double PixelRadius = FMath::Abs(RadiusSamplePointPixel.Y - OriginPixel.Y);

	double CentimeterPerPixel = SampleRadius / PixelRadius;
	
	SelectionManager->SetSoftSelectionRadius(StartingRadius + (End.X - Start.X) * CentimeterPerPixel );
}

void USkeletalMeshModelingToolsGeometrySoftSelectRadiusDragInteraction::OnDragEnd(const FInputDeviceRay& InReleasePos)
{
	if (SelectionManager->GetSoftSelectionRadius() == 0)
	{
		SelectionManager->SetSoftSelectionEnabled(false);
	}
	
	Super::OnDragEnd(InReleasePos);
}

void USkeletalMeshModelingToolsGeometrySoftSelectRadiusDragInteraction::OnTerminateDragSequence()
{
	Super::OnTerminateDragSequence();
}
