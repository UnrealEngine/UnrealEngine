// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "KPIValue.h"
#include "Styling/SlateColor.h"
#include "Templates/Function.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SLeafWidget.h"

/** One line drawn by SKPIHistoryGraph, from the history of a KPI. */
struct FKPIHistoryGraphSeries
{
	FText Label;
	FSlateColor Color;

	/** Shades the area under the line. */
	bool bFilled = false;

	TSharedPtr<const FKPIHistory> History;
};

/** Background shading behind part of the graph, labelled in the hover readout. */
struct FKPIHistoryGraphBand
{
	FLinearColor Color;
	FText Label;
};

/** Background shading from the history of a KPI: each value shades the graph until the next one. */
struct FKPIHistoryGraphBands
{
	TSharedPtr<const FKPIHistory> History;
	TFunction<TOptional<FKPIHistoryGraphBand>(float)> GetBand;
};

class SKPIHistoryGraph;

// Invalidates its own paint whenever its drawing changes, at least once a second, and has a constant desired size.
template <>
struct TWidgetTypeTraits<SKPIHistoryGraph>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

/**
 * Scrolling graph of the recent values of one or more KPIs, in the spirit of the Windows Performance Monitor.
 * The newest values are on the right. A KPI that was not written for a while leaves a gap in its line.
 */
class SKPIHistoryGraph : public SLeafWidget
{
public:
	using FFormatValue = TFunction<FText(float)>;
	DECLARE_DELEGATE_OneParam(FOnZoom, float /* WheelDelta */);

	SLATE_BEGIN_ARGS(SKPIHistoryGraph)
		: _WindowSeconds(600.0f)
		, _ExpectedIntervalSeconds(1.0f)
		, _MinAutoMaxValue(1.0f)
	{}
		SLATE_ARGUMENT(TArray<FKPIHistoryGraphSeries>, Series)
		SLATE_ARGUMENT(TOptional<FKPIHistoryGraphBands>, Bands)
		/** Seconds of history spanning the width of the graph. */
		SLATE_ATTRIBUTE(float, WindowSeconds)
		/** Seconds between two values of the KPIs. Values further apart than a few intervals leave a gap. */
		SLATE_ARGUMENT(float, ExpectedIntervalSeconds)
		/** Fixed top of the vertical axis. When unset the axis scales to the data. */
		SLATE_ATTRIBUTE(TOptional<float>, MaxValue)
		/** Smallest top of the vertical axis when it scales to the data. */
		SLATE_ARGUMENT(float, MinAutoMaxValue)
		/** Optional threshold drawn as a dashed line. */
		SLATE_ATTRIBUTE(TOptional<float>, Threshold)
		/** Formats the vertical axis labels. */
		SLATE_ARGUMENT(FFormatValue, FormatAxisValue)
		/** Formats values in the hover readout. */
		SLATE_ARGUMENT(FFormatValue, FormatValue)
		/** Shown while no KPI has a value inside the window. */
		SLATE_ATTRIBUTE(FText, EmptyText)
		/** Ctrl+mouse wheel over the graph. Unbound, the wheel is left to the parent. */
		SLATE_EVENT(FOnZoom, OnZoom)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** A duration such as "45 s", "10 min", "2 h" or "2 h 30 min". */
	static FText FormatDuration(double Seconds);

	// SWidget interface
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	// End of SWidget interface

private:
	EActiveTimerReturnType RefreshGraph(double InCurrentTime, float InDeltaTime);
	EActiveTimerReturnType AnimatePulse(double InCurrentTime, float InDeltaTime);
	EActiveTimerReturnType ScrollGraph(double InCurrentTime, float InDeltaTime);

	/** Changes whenever a series gets a new value. */
	uint64 GetNumRecorded() const;

	TArray<FKPIHistoryGraphSeries> Series;
	TOptional<FKPIHistoryGraphBands> Bands;
	TAttribute<float> WindowSeconds;
	float ExpectedIntervalSeconds = 1.0f;
	TAttribute<TOptional<float>> MaxValue;
	float MinAutoMaxValue = 1.0f;
	TAttribute<TOptional<float>> Threshold;
	FFormatValue FormatAxisValue;
	FFormatValue FormatValue;
	TAttribute<FText> EmptyText;
	FOnZoom OnZoom;

	/** Local space position of the mouse while it hovers the graph. */
	TOptional<FVector2f> HoveredPosition;

	/** GetNumRecorded() at the last refresh. */
	uint64 LastNumRecorded = 0;

	/** Last repaint for the passing time. */
	double LastScrollTime = 0.0;

	/** Seconds per pixel as last painted, so the graph repaints each time it scrolls by a pixel. */
	mutable double ScrollIntervalSeconds = 1.0;
	TWeakPtr<FActiveTimerHandle> ScrollTimerHandle;

	/** When the newest value arrived, for the pulse. */
	double PulseStartTime = -1.0;
	TWeakPtr<FActiveTimerHandle> PulseTimerHandle;
};
