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
	virtual FReply OnMouseButtonDown(SWidget& OwnerWidget, const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(SWidget& OwnerWidget, const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(SWidget& OwnerWidget, const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FCursorReply OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const override;

	virtual void SetPropertyHandles(const TArray<TSharedRef<IPropertyHandle>>& InPropertyHandles) override;

private:
	int32 DrawMarkerHandles(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId) const;

	void OnWidgetSettingsUpdated(const FName& PropertyName, const UWaveformTransformationsWidgetsSettings* Settings);
	void ApplyWidgetSettings(const UWaveformTransformationsWidgetsSettings* Settings);

	void SetLoopColors(const TArray<FLinearColor>& InColors);

	bool IsPositionInInteractionRange(const int32 InFramePosition, const FVector2D& InLocalCursorPosition, const FGeometry& WidgetGeometry) const;
	bool SetMarkerInInteractionRange(const FVector2D& InLocalCursorPosition, const FGeometry& WidgetGeometry);
	FVector2D GetLocalCursorPosition(const FPointerEvent& MouseEvent, const FGeometry& EventGeometry) const;

	TArray<TRange<float>> InteractionRanges;

	enum class EMarkerInteractionType : uint8
	{
		None = 0,
		ScrubbingMarkerHandle
	} MarkerInteractionType = EMarkerInteractionType::None;

	class FMarkerInInteractionRange
	{
	public:
		void SetMarkerInInteractionRange(FSoundWaveCuePoint* InMarkerPtr, const bool InIsLoopRegionEndMarker = false);
		const FSoundWaveCuePoint* GetMarker() const { return MarkerPtr; }
		void SetMarkerPosition(const float InPosition);
		
	private:
		FSoundWaveCuePoint* MarkerPtr = nullptr;
		bool IsLoopRegionEndMarker = false;
	} MarkerInInteractionRange;

	EMarkerInteractionType GetInteractionTypeFromCursorPosition(const FVector2D& InLocalCursorPosition, const FGeometry& WidgetGeometry);
	void SetPropertyValueDependingOnInteractionType(const FPointerEvent& MouseEvent, const FGeometry& WidgetGeometry, const EPropertyValueSetFlags::Type Flags = EPropertyValueSetFlags::DefaultFlags);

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
