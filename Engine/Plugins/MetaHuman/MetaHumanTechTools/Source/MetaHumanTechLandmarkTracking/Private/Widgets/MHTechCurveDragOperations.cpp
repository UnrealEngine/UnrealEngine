// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/MHTechCurveDragOperations.h"

#include "MHTechCurveController.h"

#define LOCTEXT_NAMESPACE "MetaHumanCurveDataOperations"

// Point Drag Operations

void FMHTechPointDragOperation::Initialize(TSharedPtr<class FMHTechCurveController> InCurveDataController, const TSet<int32>& InSelectedIds)
{
	CurveDataController = InCurveDataController;
	SelectedPointIds = InSelectedIds;
}

void FMHTechPointDragOperation::OnBeginDrag(const FVector2D& InGeometry, const FPointerEvent& InMouseEvent)
{

	PreviousFramePosition = InGeometry;
}

void FMHTechPointDragOperation::OnDrag(const FVector2D& InGeometry, const FPointerEvent& InMouseEvent)
{
	double MouseMoveStartTime = FPlatformTime::Seconds();
	if ((MouseMoveStartTime - DragLastTime) >= DragElapsed * 2)
	{
		ApplyDragPosition(InGeometry);
	}

	double Now = FPlatformTime::Seconds();
	DragLastTime = Now;
	DragElapsed = Now - MouseMoveStartTime;
}

void FMHTechPointDragOperation::ApplyDragPosition(const FVector2D& InGeometry)
{
	const bool bUseImageUV = true;
	const FVector2D ImagePosition = OnGetPositionOnImageDelegate.Execute(InGeometry, bUseImageUV);
	if (SelectedPointIds.Num() > 1)
	{
		const FVector2D StartPosition = OnGetPositionOnImageDelegate.Execute(PreviousFramePosition, bUseImageUV);
		FVector2D Offset = StartPosition - ImagePosition;
		CurveDataController->OffsetSelectedPoints(SelectedPointIds, Offset);
	}
	else if (SelectedPointIds.Num() == 1)
	{
		CurveDataController->MoveSelectedPoint(ImagePosition, *SelectedPointIds.begin());
	}

	PreviousFramePosition = InGeometry;
	if (CurveDataController->TriggerContourUpdate().IsBound())
	{
		CurveDataController->TriggerContourUpdate().Broadcast();
	}
}

void FMHTechPointDragOperation::OnEndDrag(const FVector2D& InGeometry, const FPointerEvent& InMouseEvent)
{
	// Mouse-up must apply the release position even when the last move was throttled.
	ApplyDragPosition(InGeometry);
	CurveDataController->UpdateDensePointsAfterDragging(SelectedPointIds);
}

void FMHTechPointDragOperation::OnDragOperationPaint(const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 InPaintOnLayerId)
{
}

// Marque Selection

void FMHTechMarqueSelectOperation::Initialize(TSharedPtr<class FMHTechCurveController> InCurveDataController)
{
	CurveDataController = InCurveDataController;
}

void FMHTechMarqueSelectOperation::OnBeginDrag(const FVector2D& InCurrentPosition, const FPointerEvent& InMouseEvent)
{
	RealInitialPosition = InCurrentPosition;

	Marquee = FSlateRect(FMath::Min(RealInitialPosition.X, InCurrentPosition.X), FMath::Min(RealInitialPosition.Y, InCurrentPosition.Y),
		FMath::Max(RealInitialPosition.X, InCurrentPosition.X), FMath::Max(RealInitialPosition.Y, InCurrentPosition.Y));
}

void FMHTechMarqueSelectOperation::OnDrag(const FVector2D& InCurrentPosition, const FPointerEvent& InMouseEvent)
{
	Marquee = FSlateRect(FMath::Min(RealInitialPosition.X, InCurrentPosition.X), FMath::Min(RealInitialPosition.Y, InCurrentPosition.Y),
		FMath::Max(RealInitialPosition.X, InCurrentPosition.X), FMath::Max(RealInitialPosition.Y, InCurrentPosition.Y));
}

void FMHTechMarqueSelectOperation::OnEndDrag(const FVector2D& InGeometry, const FPointerEvent& InMouseEvent)
{
	OnDrag(InGeometry, InMouseEvent);
	ResolveMarqueeSelectionDelegate.Execute(Marquee);
}

void FMHTechMarqueSelectOperation::OnDragOperationPaint(const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 InPaintOnLayerId)
{
	FSlateDrawElement::MakeBox(OutDrawElements, InPaintOnLayerId,
		InAllottedGeometry.ToPaintGeometry(Marquee.GetBottomRight() - Marquee.GetTopLeft(), FSlateLayoutTransform(Marquee.GetTopLeft())),
		FAppStyle::GetBrush(TEXT("MarqueeSelection")));
}

#undef LOCTEXT_NAMESPACE
