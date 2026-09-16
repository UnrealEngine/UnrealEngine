// Copyright Epic Games, Inc. All Rights Reserved.

#include "Input/DoodleSlateStylusStrokeSource.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"

namespace UE::Doodle
{

void FStylusStrokeSource::EnsureRegistered(TSharedRef<const SWidget> InWidget)
{
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}

	const TSharedPtr<SWindow> Window = FSlateApplication::Get().FindWidgetWindow(InWidget);
	if (!Window.IsValid())
	{
		return;
	}

	const TSharedPtr<SWindow> PreviousWindow = EventHandler.GetWindow();

	EventHandler.Register(Window.ToSharedRef());

	if (PreviousWindow != EventHandler.GetWindow())
	{
		ResetStroke();
	}
}

void FStylusStrokeSource::ResetStroke()
{
	StrokePoints.Reset();
	bTouchingSurface = false;
	bStrokeActive = false;
}

void FStylusStrokeSource::ProcessPackets(const FGeometry& InPaintGeometry, TFunctionRef<void(EStylusStrokePhase, FVector2f)> InCallable)
{
	const TSharedPtr<SWindow> Window = EventHandler.GetWindow();
	if (!Window.IsValid())
	{
		return;
	}

	const FVector2f WindowOrigin = FVector2f(Window->GetPaintSpaceGeometry().GetAbsolutePosition());

	EventHandler.ProcessPackets(
		[this, &InCallable, &InPaintGeometry, &WindowOrigin](const FStylusPacket& InPacket)
		{
			const FVector2f LocalPosition = FVector2f(InPaintGeometry.AbsoluteToLocal(FVector2d(WindowOrigin + InPacket.Position)));

			const bool bTouching = InPacket.bTouchingSurface;
			const bool bPrevTouching = bTouchingSurface;

			bTouchingSurface = bTouching;

			if (!bTouching)
			{
				if (bPrevTouching && bStrokeActive)
				{
					StrokePoints.Add(LocalPosition);
					bStrokeActive = false;
					InCallable(EStylusStrokePhase::Ended, LocalPosition);
				}
				return;
			}

			if (!bPrevTouching)
			{
				StrokePoints.Reset();
				InCallable(EStylusStrokePhase::Began, LocalPosition);
				return;
			}

			if (bStrokeActive)
			{
				StrokePoints.Add(LocalPosition);
			}

			InCallable(EStylusStrokePhase::Moved, LocalPosition);
		});
}

void FStylusStrokeSource::BeginStroke()
{
	bStrokeActive = true;
}

TArray<FVector2f> FStylusStrokeSource::TakePoints(const FViewTransform& InViewTransform)
{
	TArray<FVector2f> Points = MoveTemp(StrokePoints);
	for (FVector2f& Point : Points)
	{
		Point = InViewTransform.InverseTransformPoint(Point);
	}
	return Points;
}

void FStylusStrokeSource::ClearPoints()
{
	StrokePoints.Reset();
}

bool FStylusStrokeSource::IsRegistered() const
{
	return EventHandler.IsRegistered();
}

} // UE::Doodle
