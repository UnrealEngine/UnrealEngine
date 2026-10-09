// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Delegates/Delegate.h"
#include "Fonts/SlateFontInfo.h"
#include "Math/Color.h"
#include "Misc/Attribute.h"
#include "Misc/Optional.h"
#include "Styling/ISlateStyle.h" // SLATE_STYLE_ARGUMENT's overloads need the complete type
#include "Styling/SlateWidgetStyle.h"
#include "Styling/SlateWidgetStyleAsset.h" // as does this one, for its USlateWidgetStyleAsset overloads
#include "Templates/SharedPointer.h"
#include "WaveformLaneData.h"
#include "Widgets/SLeafWidget.h"

namespace UE::Subsonic::Editor
{
	// Visual constants for SWaveformLane; registered as "SubsonicEditor.WaveformLane" in FSlateStyle.
	struct FWaveformLaneStyle : public FSlateWidgetStyle
	{
		FWaveformLaneStyle();

		static const FWaveformLaneStyle& GetDefault();
		virtual void GetResources(TArray<const FSlateBrush*>& OutBrushes) const override;
		virtual const FName GetTypeName() const override { return TypeName; }

		static const FName TypeName;

		FSlateRoundedBoxBrush BackgroundBrush;
		float BarGap;
		float BarWidth;
		FLinearColor CenterLineColor;
		FLinearColor ClipColor;
		FLinearColor EnvelopeColor;
		FLinearColor PlayheadColor;
		FLinearColor TimeTextColor;
		FSlateFontInfo TimeTextFont;
		FLinearColor ValueTextColor;
		FSlateFontInfo ValueTextFont;
		FLinearColor WaveformColor;
		float WaveformOpacity;
		FLinearColor WindowDimColor;
		FLinearColor WindowLineColor;
		float WindowLineThickness;
	};

	DECLARE_DELEGATE_RetVal_OneParam(bool, FIsWaveformLaneHandleEditable, EWaveformLaneHandle /* Handle */);
	DECLARE_DELEGATE_TwoParams(FOnWaveformLaneHandleDragged, EWaveformLaneHandle /* Handle */, float /* Value */);

	// Paints fixed-resolution min/max peak bins for one sound as a compact lane of bars. Owns no
	// audio data: Data is supplied by the caller (typically from FSoundWaveLaneDataCache) and is
	// never (re)built from OnPaint. A null Data attribute paints background and center line only.
	// A drag that starts on an editable handle, a window bound's bar or a fade's ramp (see
	// FindWaveformLaneHandleAt), reports the handle's new values; the owner writes them, and the lane follows
	// through Envelope.
	class SWaveformLane : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SWaveformLane)
			: _bShowAxisLabels(false)
			, _bShowEnvelope(false)
			, _bStackChannels(false)
			, _LaneHeight(76.0f)
			, _Style(nullptr)
			{ }

			SLATE_ARGUMENT(bool, bShowAxisLabels) // +-1.0 on the wave and a start/middle/end time row under it
			SLATE_ARGUMENT(bool, bShowEnvelope) // the envelope's outline over the bars, and the window's bounds wherever they fall, as the mock draws them
			SLATE_ARGUMENT(bool, bStackChannels) // false: one lane of per-bin max magnitude across channels
			SLATE_ATTRIBUTE(TSharedPtr<const FWaveformLaneData>, Data)
			SLATE_ATTRIBUTE(FWaveformLaneEnvelope, Envelope)
			SLATE_ARGUMENT(float, LaneHeight) // desired height, 76 by default (16 for a collapsed summary); a taller slot stretches the lane
			SLATE_ATTRIBUTE(TOptional<float>, PlayheadSeconds)
			SLATE_STYLE_ARGUMENT(FWaveformLaneStyle, Style) // unset: "SubsonicEditor.WaveformLane" from the SubsonicStyle set
			SLATE_EVENT(FIsWaveformLaneHandleEditable, IsHandleEditable) // unbound, nothing on the lane drags
			SLATE_EVENT(FSimpleDelegate, OnHandleDragEnded) // on release, when the drag loses its capture, or when the lane is destroyed mid-drag
			SLATE_EVENT(FOnWaveformLaneHandleDragged, OnHandleDragged) // each value a drag reaches (see DragWaveformLaneHandle)
		SLATE_END_ARGS()

		virtual ~SWaveformLane() override;

		void Construct(const FArguments& InArgs);

		virtual FVector2D ComputeDesiredSize(float) const override;

	private:
		// One drawable band's peaks for one bar, before gain and clamping are applied at paint time.
		struct FBarPeaks
		{
			float Max = 0.0f;
			float Min = 0.0f;
		};

		// WaveGeometry is the area the bars span, above the time row when axis labels show.
		void DrawEnvelope(const FGeometry& WaveGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId, float DurationSeconds) const;
		void DrawPlayhead(const FGeometry& WaveGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId, float DurationSeconds) const;
		void DrawTimeLabels(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId, float DurationSeconds) const;
		void DrawValueLabels(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId, float WaveBottom) const;
		void DrawWaveform(const FGeometry& WaveGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWaveformLaneData& InData) const;
		void DrawWindow(const FGeometry& WaveGeometry, FSlateWindowElementList& OutDrawElements, int32 LayerId, float DurationSeconds) const;
		void EndHandleDrag();

		// The handle a press at LocalX would drag, if it is editable and there is a wave. OutDurationSeconds is the
		// duration of the data it was found against.
		TOptional<EWaveformLaneHandle> FindDraggableHandle(float LocalX, float Width, float& OutDurationSeconds) const;

		virtual FCursorReply OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const override;
		virtual void OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;
		virtual FReply OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

		// Regroups InData's fixed-resolution bins to one entry per bar (and, when bStackChannels, per
		// channel band); a no-op when neither the data nor the bar count changed since the last call.
		void RebuildBarsIfNeeded(const TSharedRef<const FWaveformLaneData>& InDataRef, int32 NumBars) const;

		bool bShowAxisLabels = false;
		bool bShowEnvelope = false;
		bool bStackChannels = false;
		TAttribute<TSharedPtr<const FWaveformLaneData>> Data;
		TAttribute<FWaveformLaneEnvelope> Envelope;
		FIsWaveformLaneHandleEditable IsHandleEditable;
		float LaneHeight = 76.0f;
		FSimpleDelegate OnHandleDragEnded;
		FOnWaveformLaneHandleDragged OnHandleDragged;
		TAttribute<TOptional<float>> PlayheadSeconds;
		FWaveformLaneStyle Style;

		// Set from a press that starts a handle drag to its release, which measures from the envelope as it stood
		// at the press, and from where the press landed in local units.
		TOptional<EWaveformLaneHandle> DraggedHandle;
		float DragDurationSeconds = 0.0f;
		FWaveformLaneEnvelope DragEnvelope;
		float DragLastValue = 0.0f;
		FVector2f DragStartPosition = FVector2f::ZeroVector;

		// Outer index is the band (1 unless bStackChannels); inner index is the bar.
		mutable TArray<TArray<FBarPeaks>> CachedBands;
		// Shared, not a raw pointer: freed data could otherwise be replaced at the same address and look unchanged.
		mutable TSharedPtr<const FWaveformLaneData> CachedData;
		mutable int32 CachedNumBars = 0;
	};
} // namespace UE::Subsonic::Editor
