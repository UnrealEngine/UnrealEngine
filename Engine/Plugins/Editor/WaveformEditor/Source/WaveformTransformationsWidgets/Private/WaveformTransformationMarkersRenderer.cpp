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
	const float WindowWidth = AllottedGeometry.Size.X;
	const float MarkerHeight = 30.f;
	const float MarkerWidth = 8.f;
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
		const float	HandleEnd = HandleStart + MarkerWidth;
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
		const float	HandleEnd = HandleStart + MarkerWidth;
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

	TMap<uint32, FSoundWaveCuePoint> CuePointMap;

	MarkersArray = Cast<UWaveCueArray>(GetPropertyValue<UObject*>(MarkersHandle));
	if (MarkersArray == nullptr)
	{
		return;
	}
	CuePointMap.Reserve(MarkersArray->WaveCues.Num());

	for (const FSoundWaveCuePoint& Marker : MarkersArray->WaveCues)
	{
		if (!CuePointMap.Contains(Marker.CuePointID))
		{
			CuePointMap.Emplace(Marker.CuePointID, Marker);
		}
		else if (Marker.FrameLength > 0)
		{
			CuePointMap[Marker.CuePointID].FrameLength = Marker.FrameLength;
		}
	}

	CuePoints.Empty();
	LoopPoints.Empty();
	for (TPair<uint32, FSoundWaveCuePoint>& Pair : CuePointMap)
	{
		if (Pair.Value.FrameLength > 0)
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

