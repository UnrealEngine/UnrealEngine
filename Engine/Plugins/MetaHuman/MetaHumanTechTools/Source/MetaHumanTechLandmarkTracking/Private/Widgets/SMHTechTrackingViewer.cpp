// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SMHTechTrackingViewer.h"

void SMHTechTrackingViewer::Construct(const FArguments& InArgs)
{
	SMHTechContourViewer::Construct(InArgs);
	// Zoomed and panned contours must stay inside the image viewer.
	SetClipping(EWidgetClipping::ClipToBounds);
	SetCanTick(true);
	TrackerImageRect = FBox2D(ForceInit);
	TrackerImageSize = FVector2D(1, 1);
}

void SMHTechTrackingViewer::Tick(const FGeometry& AllottedGeometry, const double CurrentTime, const float DeltaTime)
{
	SMHTechContourViewer::Tick(AllottedGeometry, CurrentTime, DeltaTime);
	const FVector2D Size(AllottedGeometry.GetLocalSize());
	if (Size.X > 0 && Size.Y > 0 && (!TrackerImageRect.bIsValid || TrackerImageRect.GetSize() != Size))
	{
		// TrackerImageSize is in capture pixels; this rectangle must be in the viewer's local space.
		ResetTrackerImageScreenRect(FBox2D(FVector2D::ZeroVector, Size));
	}
}

FReply SMHTechTrackingViewer::OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& Event)
{
	FReply Reply = SMHTechContourViewer::OnMouseButtonUp(InGeometry, Event);
	OnEditCompleted.ExecuteIfBound();
	return Reply;
}

void SMHTechTrackingViewer::CancelEditing()
{
	DragOperation.Reset();
}

void SMHTechTrackingViewer::SetControlSize(float Size)
{
	SetPointsSize(Size);
	// Control circles are cached in widget space; changing the radius alone does not redraw them.
	UpdateDisplayedDataForWidget();
	Invalidate(EInvalidateWidgetReason::Paint);
}
