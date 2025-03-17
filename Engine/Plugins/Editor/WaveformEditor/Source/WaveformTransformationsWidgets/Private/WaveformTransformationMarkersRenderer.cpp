// Copyright Epic Games, Inc. All Rights Reserved.

#include "WaveformTransformationMarkersRenderer.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Layout/Geometry.h"
#include "PropertyHandle.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SWidget.h"

FWaveformTransformationMarkerRenderer::FWaveformTransformationMarkerRenderer()
{
	const UWaveformTransformationsWidgetsSettings* Settings = GetDefault<UWaveformTransformationsWidgetsSettings>();
	check(Settings);
	Settings->OnSettingChanged().AddRaw(this, &FWaveformTransformationMarkerRenderer::OnWidgetSettingsUpdated);
	ApplyWidgetSettings(Settings);
}

int32 FWaveformTransformationMarkerRenderer::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	LayerId = DrawMarkerHandles(AllottedGeometry, OutDrawElements, LayerId);

	return LayerId;
}

int32 FWaveformTransformationMarkerRenderer::DrawMarkerHandles(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId) const
{
	TArray<FVector2D> LinePoints;
	LinePoints.SetNumUninitialized(2);

	check(TransformationWaveInfo.NumChannels > 0);
	check(TransformationWaveInfo.StartFrameOffset % TransformationWaveInfo.NumChannels == 0);
	const uint32 StartFrameOffset = TransformationWaveInfo.StartFrameOffset / TransformationWaveInfo.NumChannels;
	const float MarkerHeight = AllottedGeometry.Size.Y * InteractionRatioYDelta;
	constexpr float MarkerWidth = InteractionPixelXDelta * 0.8;
	FSlateRoundedBoxBrush RoundedBoxBrush(FLinearColor::Red, 2);
	FSlateFontInfo Font = FAppStyle::GetFontStyle("Regular");
	Font.Size = LabelFontSize;
	
	uint32 ColorIndex = 0;

	if (LoopPoints.Num() > 0)
	{
		check(LoopColors.Num() > 0);
	}
	for (const FSoundWaveCuePoint& LoopRegion : LoopPoints)
	{
		//Positions that become negative after StartFrameOffset subtraction are not rendered
		const float LoopRegionPosition = (LoopRegion.FramePosition - StartFrameOffset) * PixelsPerFrame;
		LinePoints[0] = FVector2D(LoopRegionPosition, 0.f);
		LinePoints[1] = FVector2D(LoopRegionPosition, AllottedGeometry.Size.Y);

		ColorIndex = (ColorIndex + 1) % LoopColors.Num();

		FSlateDrawElement::MakeLines(
			OutDrawElements,
			++LayerId,
			AllottedGeometry.ToPaintGeometry(),
			LinePoints,
			ESlateDrawEffect::None,
			LoopColors[ColorIndex],
			false
		);


		const float MarkerCenter = LoopRegionPosition;
		const float	HandleStart = MarkerCenter - MarkerWidth / 2;
		const float LoopRegionPixelLength = LoopRegion.FrameLength * PixelsPerFrame;
		FSlateBrush Brush;
		FPaintGeometry HandleGeometry = AllottedGeometry.ToPaintGeometry(FVector2f(MarkerWidth, MarkerHeight), FSlateLayoutTransform(FVector2f(HandleStart, 0)));
		FPaintGeometry LoopBoxGeometry = AllottedGeometry.ToPaintGeometry(FVector2f(LoopRegionPixelLength, AllottedGeometry.GetLocalSize().Y), FSlateLayoutTransform(FVector2f(MarkerCenter, 0)));
		LinePoints[0] = FVector2D(LoopRegionPosition + LoopRegionPixelLength, 0.f);
		LinePoints[1] = FVector2D(LoopRegionPosition + LoopRegionPixelLength, AllottedGeometry.Size.Y);

		FSlateDrawElement::MakeLines(
			OutDrawElements,
			++LayerId,
			AllottedGeometry.ToPaintGeometry(),
			LinePoints,
			ESlateDrawEffect::None,
			LoopColors[ColorIndex],
			false
		);
		
		//Make LoopBox always half as opaque as the Marker
		FLinearColor LoopBoxColor = LoopColors[ColorIndex];
		LoopBoxColor.A *= 0.5;
		FSlateDrawElement::MakeBox(
			OutDrawElements,
			++LayerId,
			LoopBoxGeometry,
			&Brush,
			ESlateDrawEffect::None,
			LoopBoxColor
		);

		FSlateDrawElement::MakeBox(
			OutDrawElements,
			++LayerId,
			HandleGeometry,
			&RoundedBoxBrush,
			ESlateDrawEffect::None,
			LoopColors[ColorIndex]
		);

		FVector2D TextOffset(MarkerCenter + MarkerWidth, 0);
		FSlateDrawElement::MakeText(
			OutDrawElements,
			++LayerId,
			AllottedGeometry.ToPaintGeometry(AllottedGeometry.Size, FSlateLayoutTransform(TextOffset)),
			LoopRegion.Label,
			Font,
			ESlateDrawEffect::None,
			LabelTextColor
		);
	}

	for (const FSoundWaveCuePoint& Marker : CuePoints)
	{
		//Positions that become negative after StartFrameOffset subtraction are not rendered
		const float MarkerPosition = (Marker.FramePosition - StartFrameOffset) * PixelsPerFrame;
		LinePoints[0] = FVector2D(MarkerPosition, 0.f);
		LinePoints[1] = FVector2D(MarkerPosition, AllottedGeometry.Size.Y);

		FSlateDrawElement::MakeLines(
			OutDrawElements,
			++LayerId,
			AllottedGeometry.ToPaintGeometry(),
			LinePoints,
			ESlateDrawEffect::None,
			MarkerColor,
			false
		);

		const float	HandleStart = MarkerPosition - MarkerWidth / 2;
		FPaintGeometry HandleGeometry = AllottedGeometry.ToPaintGeometry(FVector2f(MarkerWidth, MarkerHeight), FSlateLayoutTransform(FVector2f(HandleStart, 0)));

		FSlateDrawElement::MakeBox(
			OutDrawElements,
			++LayerId,
			HandleGeometry,
			&RoundedBoxBrush,
			ESlateDrawEffect::None,
			MarkerColor
		);

		FVector2D TextOffset(MarkerPosition + MarkerWidth, 0);
		FSlateDrawElement::MakeText(
			OutDrawElements,
			++LayerId,
			AllottedGeometry.ToPaintGeometry(AllottedGeometry.Size, FSlateLayoutTransform(TextOffset)),
			Marker.Label,
			Font,
			ESlateDrawEffect::None,
			LabelTextColor
		);
	}

	return LayerId;
}

void FWaveformTransformationMarkerRenderer::SetPropertyHandles(const TArray<TSharedRef<IPropertyHandle>>& InPropertyHandles)
{
	FWaveformTransformationRendererBase::SetPropertyHandles(InPropertyHandles);

	MarkersHandle = GetPropertyHandle(GET_MEMBER_NAME_CHECKED(UWaveformTransformationMarkers, Markers));
}

void FWaveformTransformationMarkerRenderer::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{ 
	check(TransformationWaveInfo.NumChannels > 0);
	const float NumFrames = TransformationWaveInfo.NumAvilableSamples / TransformationWaveInfo.NumChannels;
	check(NumFrames > 0);
	PixelsPerFrame = FMath::Max(AllottedGeometry.GetLocalSize().X / NumFrames, 0.0);
	ensure(PixelsPerFrame >= 0);

	MarkersArray = CastChecked<UWaveCueArray>(GetPropertyValue<UObject*>(MarkersHandle));
	
	TMap<uint32, FSoundWaveCuePoint> CuePointMap;
	CuePointMap.Reserve(MarkersArray->WaveCues.Num());

	bool IsMarkerInInteractionRangeValid = false;
	for (const FSoundWaveCuePoint& Marker : MarkersArray->WaveCues)
	{
		//Fix duplicate loop region markers for SoundWaves that have not been reimported 
		//after import fix
		ensure(Marker.CuePointID != INDEX_NONE);
		if (!CuePointMap.Contains(Marker.CuePointID))
		{
			CuePointMap.Emplace(Marker.CuePointID, Marker);
		}
		else if (Marker.FrameLength > 0)
		{
			CuePointMap[Marker.CuePointID].FrameLength = Marker.FrameLength;
		}

		if (&Marker == MarkerInInteractionRange.GetMarker())
		{
			IsMarkerInInteractionRangeValid = true;
		}
	}

	//Invalidate Marker pointer if it has been removed from the array
	if (!IsMarkerInInteractionRangeValid)
	{
		MarkerInInteractionRange.SetMarkerInInteractionRange(nullptr);
	}

	CuePoints.Empty();
	LoopPoints.Empty();
	for (TPair<uint32, FSoundWaveCuePoint>& Pair : CuePointMap)
	{
		if (Pair.Value.IsLoopRegion())
		{
			LoopPoints.Add(MoveTemp(Pair.Value));
		}
		else
		{
			CuePoints.Add(MoveTemp(Pair.Value));
		}
	}
	CuePointMap.Empty();
}

FReply FWaveformTransformationMarkerRenderer::OnMouseButtonDown(SWidget& OwnerWidget, const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	const FVector2D LocalCursorPosition = GetLocalCursorPosition(MouseEvent, MyGeometry);

	const bool bIsLeftMouseButton = MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton);

	if (bIsLeftMouseButton)
	{
		MarkerInteractionType = GetInteractionTypeFromCursorPosition(LocalCursorPosition, MyGeometry);

		if (MarkerInteractionType != EMarkerInteractionType::None)
		{
			MarkersHandle->NotifyPreChange();
			BeginTransaction(TEXT("PropertyEditor"), FText::Format(NSLOCTEXT("PropertyEditor", "SetNumericPropertyTransaction", "Edit {0}"), FText::FromName(GET_MEMBER_NAME_CHECKED(UWaveformTransformationMarkers, Markers))), nullptr);

			return FReply::Handled().CaptureMouse(OwnerWidget.AsShared()).PreventThrottling();
		}

	}

	return FReply::Unhandled();
}

FReply FWaveformTransformationMarkerRenderer::OnMouseButtonUp(SWidget& OwnerWidget, const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MarkerInteractionType != EMarkerInteractionType::None)
	{
		MarkersArray->Modify();
		SetPropertyValueDependingOnInteractionType(MouseEvent, MyGeometry);
		EndTransaction();
		MarkerInteractionType = EMarkerInteractionType::None;
		
		MarkersHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
		
		return FReply::Handled().ReleaseMouseCapture();
	}

	return FReply::Unhandled();
}

FReply FWaveformTransformationMarkerRenderer::OnMouseMove(SWidget& OwnerWidget, const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton) && MarkerInteractionType != EMarkerInteractionType::None)
	{
		SetPropertyValueDependingOnInteractionType(MouseEvent, MyGeometry);

		return FReply::Handled().CaptureMouse(OwnerWidget.AsShared());
	}

	return FReply::Unhandled();
}

FCursorReply FWaveformTransformationMarkerRenderer::OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const
{
	if (MarkerInteractionType == EMarkerInteractionType::ScrubbingMarkerHandle)
	{
		return FCursorReply::Cursor(EMouseCursor::GrabHandClosed);
	}

	const FVector2D LocalCursorPosition = GetLocalCursorPosition(CursorEvent, MyGeometry);

	// Set grab hand on mouse hover
	for (const FSoundWaveCuePoint& CuePoint : MarkersArray->WaveCues)
	{
		if (IsPositionInInteractionRange(CuePoint.FramePosition, LocalCursorPosition, MyGeometry) ||
			(CuePoint.IsLoopRegion() && IsPositionInInteractionRange(CuePoint.FramePosition + CuePoint.FrameLength, LocalCursorPosition, MyGeometry)))
		{
			return FCursorReply::Cursor(EMouseCursor::GrabHand);
		}
	}

	return FCursorReply::Unhandled();
}

void FWaveformTransformationMarkerRenderer::OnWidgetSettingsUpdated(const FName& PropertyName, const UWaveformTransformationsWidgetsSettings* Settings)
{
	check(Settings)

	if (PropertyName == GET_MEMBER_NAME_CHECKED(UWaveformTransformationsWidgetsSettings, MarkerColor))
	{
		MarkerColor = Settings->MarkerColor;
	}
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UWaveformTransformationsWidgetsSettings, LoopColors))
	{
		SetLoopColors(Settings->LoopColors);
	}
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UWaveformTransformationsWidgetsSettings, LabelTextColor))
	{
		LabelTextColor = Settings->LabelTextColor;
	}
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UWaveformTransformationsWidgetsSettings, LabelFontSize))
	{
		LabelFontSize = Settings->LabelFontSize;
	}
}

void FWaveformTransformationMarkerRenderer::ApplyWidgetSettings(const UWaveformTransformationsWidgetsSettings* Settings)
{
	check(Settings)

	MarkerColor = Settings->MarkerColor;
	SetLoopColors(Settings->LoopColors);
	LabelTextColor = Settings->LabelTextColor;
	LabelFontSize = Settings->LabelFontSize;
}

void FWaveformTransformationMarkerRenderer::SetLoopColors(const TArray<FLinearColor>& InColors)
{
	LoopColors = InColors;
	if (LoopColors.Num() < 1)
	{
		LoopColors = WaveformTransformationWidgetSharedDefaults::DefaultLoopColors;
	}
}

bool FWaveformTransformationMarkerRenderer::IsPositionInInteractionRange(const int32 InFramePosition, const FVector2D& InLocalCursorPosition, const FGeometry& WidgetGeometry) const
{
	TRange InteractionRange(TRange<float>::Inclusive(InFramePosition * PixelsPerFrame - InteractionPixelXDelta, InFramePosition * PixelsPerFrame + InteractionPixelXDelta));
	if (InteractionRange.Contains(InLocalCursorPosition.X) &&
		InLocalCursorPosition.Y < WidgetGeometry.GetLocalSize().Y * InteractionRatioYDelta)
	{
		return true;
	}
	
	return false;
}

//Returns true if there is a marker in interaction range
bool FWaveformTransformationMarkerRenderer::SetMarkerInInteractionRange(const FVector2D& InLocalCursorPosition, const FGeometry& WidgetGeometry)
{
	InteractionRanges.Reset(MarkersArray->WaveCues.Num());
	
	for (FSoundWaveCuePoint& CuePoint : MarkersArray->WaveCues)
	{
		if (IsPositionInInteractionRange(CuePoint.FramePosition, InLocalCursorPosition, WidgetGeometry))
		{
			MarkerInInteractionRange.SetMarkerInInteractionRange(&CuePoint);
			
			return true;
		}

		if (CuePoint.FrameLength == 0)
		{
			continue;
		}

		const int32 LoopRegionEndHandlePosition = CuePoint.FramePosition + CuePoint.FrameLength;
		
		if (IsPositionInInteractionRange(LoopRegionEndHandlePosition, InLocalCursorPosition, WidgetGeometry))
		{
			MarkerInInteractionRange.SetMarkerInInteractionRange(&CuePoint, true);
			
			return true;
		}
	}
	MarkerInInteractionRange.SetMarkerInInteractionRange(nullptr);
	
	return false;
}

FVector2D FWaveformTransformationMarkerRenderer::GetLocalCursorPosition(const FPointerEvent& MouseEvent, const FGeometry& EventGeometry)
{
	const FVector2D ScreenSpacePosition = MouseEvent.GetScreenSpacePosition();
	
	return  EventGeometry.AbsoluteToLocal(ScreenSpacePosition);
}

FWaveformTransformationMarkerRenderer::EMarkerInteractionType FWaveformTransformationMarkerRenderer::GetInteractionTypeFromCursorPosition(const FVector2D& InLocalCursorPosition, const FGeometry& WidgetGeometry)
{
	if (SetMarkerInInteractionRange(InLocalCursorPosition, WidgetGeometry))
	{
		return EMarkerInteractionType::ScrubbingMarkerHandle;
	}

	return EMarkerInteractionType::None;
}

void FWaveformTransformationMarkerRenderer::SetPropertyValueDependingOnInteractionType(const FPointerEvent& MouseEvent, const FGeometry& WidgetGeometry)
{
	const FVector2D LocalCursorPosition = GetLocalCursorPosition(MouseEvent, WidgetGeometry);
	const float LocalCursorXClamped = FMath::Clamp(LocalCursorPosition.X, 0.f, WidgetGeometry.GetLocalSize().X);

	if (MarkerInteractionType == EMarkerInteractionType::ScrubbingMarkerHandle)
	{
		if (MarkerInInteractionRange.GetMarker())
		{
			check(PixelsPerFrame > 0);
			MarkerInInteractionRange.SetMarkerPosition(LocalCursorXClamped / PixelsPerFrame);
		}
	}
}

void FWaveformTransformationMarkerRenderer::FMarkerInInteractionRange::SetMarkerInInteractionRange(FSoundWaveCuePoint* InMarkerPtr, const bool InIsLoopRegionEndMarker)
{
	MarkerPtr = InMarkerPtr;
	IsLoopRegionEndMarker = InIsLoopRegionEndMarker;
}

void FWaveformTransformationMarkerRenderer::FMarkerInInteractionRange::SetMarkerPosition(const float InPosition)
{
	check(MarkerPtr);

	if (IsLoopRegionEndMarker)
	{
		constexpr int32 MinLoopSize = 10;
		
		//FMath::Max prevents the user from collapsing the loop
		MarkerPtr->FrameLength = FMath::Max(InPosition, MarkerPtr->FramePosition + MinLoopSize) - MarkerPtr->FramePosition;
	}
	else
	{
		MarkerPtr->FramePosition = InPosition;
	}
}
