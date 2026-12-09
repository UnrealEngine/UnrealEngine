// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SLiveLinkHubTimeSlider.h"

void SLiveLinkHubTimeSlider::Construct(const FArguments& InArgs)
{
	BufferRanges = (InArgs._BufferRange);

	SSimpleTimeSlider::Construct(InArgs._BaseArgs);
}

int32 SLiveLinkHubTimeSlider::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	int32 Result = SSimpleTimeSlider::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
	OnPaintExtendedSlider(MirrorLabels.Get(), AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
	return Result;
}

FReply SLiveLinkHubTimeSlider::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	FReply Reply = SSimpleTimeSlider::OnMouseButtonUp(MyGeometry, MouseEvent);

	if (!bDraggingScrubber)
	{
		bRelativeScrub = false;
		bSnapToFrames = false;
	}

	return Reply;
}

FReply SLiveLinkHubTimeSlider::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (!HasMouseCapture() || MouseEvent.IsMouseButtonDown(EKeys::RightMouseButton) || !MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		return SSimpleTimeSlider::OnMouseMove(MyGeometry, MouseEvent);
	}

	const FModifierKeysState& ModifierKeys = MouseEvent.GetModifierKeys();
	const bool bSlowScrub = ModifierKeys.IsShiftDown();

	if (!bDraggingScrubber)
	{
		// The base class begins the drag on the first move without committing a position.
		FReply Reply = SSimpleTimeSlider::OnMouseMove(MyGeometry, MouseEvent);
		if (bDraggingScrubber)
		{
			// Starting with Shift held nudges the existing playhead rather than jumping it to the cursor.
			bRelativeScrub = bSlowScrub;
			bSnapToFrames = ModifierKeys.IsControlDown();
			ScrubTime = bRelativeScrub ? ScrubPosition.Get() : GetTimeAtCursorPosition(MyGeometry, MouseEvent);
		}
		return Reply;
	}

	bRelativeScrub |= bSlowScrub;
	bSnapToFrames = ModifierKeys.IsControlDown();

	if (bRelativeScrub)
	{
		const FScrubRangeToScreen RangeToScreen(ViewRange.Get(), MyGeometry.GetLocalSize());
		if (RangeToScreen.PixelsPerInput > 0.f && MyGeometry.Scale > 0.f)
		{
			const double LocalDeltaX = MouseEvent.GetCursorDelta().X / MyGeometry.Scale;
			const double SpeedMultiplier = bSlowScrub ? SlowScrubMultiplier : 1.0;
			ScrubTime += (LocalDeltaX / RangeToScreen.PixelsPerInput) * SpeedMultiplier;
		}

		const TRange<double> LocalClampRange = ClampRange.Get();
		ScrubTime = FMath::Clamp(ScrubTime, LocalClampRange.GetLowerBoundValue(), LocalClampRange.GetUpperBoundValue());
	}
	else
	{
		ScrubTime = GetTimeAtCursorPosition(MyGeometry, MouseEvent);
	}

	CommitScrubPosition(ScrubTime, /*bIsScrubbing=*/true);
	return FReply::Handled();
}

void SLiveLinkHubTimeSlider::OnPaintExtendedSlider(bool bMirrorLabels, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const bool bEnabled = bParentEnabled;
	const ESlateDrawEffect DrawEffects = bEnabled ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;

	TRange<double> LocalViewRange = ViewRange.Get();
	const float LocalViewRangeMin = LocalViewRange.GetLowerBoundValue();
	const float LocalViewRangeMax = LocalViewRange.GetUpperBoundValue();
	const float LocalSequenceLength = LocalViewRangeMax-LocalViewRangeMin;
	
	if (LocalSequenceLength > 0)
	{
		FScrubRangeToScreen RangeToScreen(LocalViewRange, AllottedGeometry.GetLocalSize());

		for (const TRange<double>& BufferRange : BufferRanges.Get())
		{
			float LeftBuffer = RangeToScreen.InputToLocalX(BufferRange.GetLowerBoundValue());
			float RightBuffer = RangeToScreen.InputToLocalX(BufferRange.GetUpperBoundValue());
			float Height = AllottedGeometry.GetLocalSize().Y * ClampRangeHighlightSize.Get();
	
			FPaintGeometry RangeGeometry;
			if (bMirrorLabels)
			{
				RangeGeometry = AllottedGeometry.ToPaintGeometry(FVector2f(RightBuffer-LeftBuffer, Height), FSlateLayoutTransform(FVector2f(LeftBuffer, 0)));
			}
			else
			{
				RangeGeometry = AllottedGeometry.ToPaintGeometry(FVector2f(RightBuffer-LeftBuffer, AllottedGeometry.GetLocalSize().Y), FSlateLayoutTransform(FVector2f(LeftBuffer, AllottedGeometry.GetLocalSize().Y - Height / 3.f)));
			}

			FSlateDrawElement::MakeBox(
				OutDrawElements,
				++LayerId,
				RangeGeometry,
				CursorBackground,
				DrawEffects,
				FLinearColor::White
				);
		}
	}
}
