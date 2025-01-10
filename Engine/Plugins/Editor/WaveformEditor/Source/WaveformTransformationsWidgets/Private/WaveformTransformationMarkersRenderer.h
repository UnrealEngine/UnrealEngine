// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "WaveformTransformationMarkers.h"
#include "WaveformTransformationRendererBase.h"
#include "WaveformTransformationsWidgetsSettings.h"

class FWaveformTransformationMarkerRenderer : public FWaveformTransformationRendererBase
{
public:
	FWaveformTransformationMarkerRenderer();

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	virtual void SetPropertyHandles(const TArray<TSharedRef<IPropertyHandle>>& InPropertyHandles) override;

private:
	int32 DrawMarkerHandles(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId) const;

	void OnWidgetSettingsUpdated(const FName& PropertyName, const UWaveformTransformationsWidgetsSettings* Settings);
	void ApplyWidgetSettings(const UWaveformTransformationsWidgetsSettings* Settings);

	void SetLoopColors(const TArray<FLinearColor>& InColors);

	TArray<FSoundWaveCuePoint> CuePoints;
	TArray<FSoundWaveCuePoint> LoopPoints;

	TObjectPtr<UWaveCueArray> MarkersArray;

	double PixelsPerFrame = 0.0;

	FLinearColor MarkerColor = WaveformTransformationWidgetSharedDefaults::DefaultMarkerColor;
	TArray<FLinearColor> LoopColors = WaveformTransformationWidgetSharedDefaults::DefaultLoopColors;
	FLinearColor LabelTextColor = WaveformTransformationWidgetSharedDefaults::DefaultLabelTextColor;
	float LabelFontSize = WaveformTransformationWidgetSharedDefaults::DefaultLabelFontSize;

	TSharedPtr<IPropertyHandle> MarkersHandle;

};
