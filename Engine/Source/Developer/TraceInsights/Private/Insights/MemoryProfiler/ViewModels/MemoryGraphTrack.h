// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "Math/Color.h"

// TraceInsights
#include "Insights/MemoryProfiler/ViewModels/MemoryTag.h"
#include "Insights/MemoryProfiler/ViewModels/MemoryTracker.h"
#include "Insights/ViewModels/GraphSeries.h"
#include "Insights/ViewModels/GraphTrack.h"

class FSlateFontMeasure;
struct FSlateBrush;

namespace UE::Insights::MemoryProfiler
{

class FMemorySharedState;

////////////////////////////////////////////////////////////////////////////////////////////////////

enum class EGraphTrackLabelUnit
{
	Auto,
	Byte,
	KiB, // 2^10 bytes (kibibyte)
	MiB, // 2^20 bytes (mebibyte)
	GiB, // 2^30 bytes (gibibyte)
	TiB, // 2^40 bytes (tebibyte)
	PiB, // 2^50 bytes (pebibyte)
	EiB, // 2^60 bytes (exbibyte)
	AutoCount,
	Count,
};

////////////////////////////////////////////////////////////////////////////////////////////////////

class FMemoryGraphSeries : public FGraphSeries
{
	INSIGHTS_DECLARE_RTTI(FMemoryGraphSeries, FGraphSeries)

public:
	FMemoryGraphSeries()
	{
	}
	virtual ~FMemoryGraphSeries()
	{
	}

	virtual FString FormatValue(double Value) const override;
	virtual void PreUpdate(FGraphTrack& GraphTrack, const FTimingTrackViewport& Viewport) = 0;
	virtual void Update(FGraphTrack& GraphTrack, const FTimingTrackViewport& Viewport) = 0;

	double GetMinValue() const { return MinValue; }
	double GetMaxValue() const { return MaxValue; }
	void SetValueRange(double Min, double Max) { MinValue = Min; MaxValue = Max; }

private:
	double MinValue = 0.0;
	double MaxValue = 0.0;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

class FMemTagGraphSeries : public FMemoryGraphSeries
{
	INSIGHTS_DECLARE_RTTI(FMemTagGraphSeries, FMemoryGraphSeries)

public:
	FMemTagGraphSeries(FMemoryTrackerId InTrackerId, FMemoryTagSetId InTagSetId, FMemoryTagId InTagId);
	virtual ~FMemTagGraphSeries();

	virtual FString FormatValue(double Value) const override;
	virtual void PreUpdate(FGraphTrack& GraphTrack, const FTimingTrackViewport& Viewport) override;
	virtual void Update(FGraphTrack& GraphTrack, const FTimingTrackViewport& Viewport) override;

	FMemoryTrackerId GetTrackerId() const { return TrackerId; }
	FMemoryTagSetId GetTagSetId() const { return TagSetId; }
	FMemoryTagId GetTagId() const { return TagId; }

private:
	FMemoryTrackerId TrackerId = FMemoryTracker::InvalidTrackerId; // LLM tracker id
	FMemoryTagSetId TagSetId = FMemoryTagSet::InvalidTagSetId; // LLM tag set id
	FMemoryTagId TagId = FMemoryTag::InvalidTagId; // LLM tag id
};

////////////////////////////////////////////////////////////////////////////////////////////////////

class FAllocationsGraphSeries : public FMemoryGraphSeries
{
	INSIGHTS_DECLARE_RTTI(FAllocationsGraphSeries, FMemoryGraphSeries)

public:
	enum class ETimeline
	{
		Unknown = -1,

		MinTotalMem = 0,
		MaxTotalMem,
		MinLiveAllocs,
		MaxLiveAllocs,
		MinSwapMem,
		MaxSwapMem,
		MinCompressedSwapMem,
		MaxCompressedSwapMem,
		AllocEvents,
		FreeEvents,
		PageInEvents,
		PageOutEvents,
		SwapFreeEvents,

		/** Not an actual parameter. Number of known timelines. */
		Count,
	};

	enum class EValueType
	{
		Unknown,
		IntegerBytes,
		IntegerCounter,
	};

public:
	FAllocationsGraphSeries(ETimeline InTimeline);
	virtual ~FAllocationsGraphSeries();

	virtual FString FormatValue(double Value) const override;
	virtual void PreUpdate(FGraphTrack& GraphTrack, const FTimingTrackViewport& Viewport) override;
	virtual void Update(FGraphTrack& GraphTrack, const FTimingTrackViewport& Viewport) override;

	ETimeline GetTimeline() const { return Timeline; }

private:
	void Initialize();

private:
	ETimeline Timeline = ETimeline::Unknown;
	EValueType ValueType = EValueType::Unknown;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

enum class EMemoryTrackHeightMode
{
	Small = 0,
	Medium,
	Large,

	Count
};

////////////////////////////////////////////////////////////////////////////////////////////////////

class FMemoryGraphTrack : public FGraphTrack
{
	INSIGHTS_DECLARE_RTTI(FMemoryGraphTrack, FGraphTrack)

public:
	FMemoryGraphTrack(FMemorySharedState& InSharedState);
	virtual ~FMemoryGraphTrack();

	void SetLabelUnit(EGraphTrackLabelUnit InLabelUnit, int32 InLabelDecimalDigitCount) { LabelUnit = InLabelUnit; LabelDecimalDigitCount = InLabelDecimalDigitCount; }

	bool IsAutoZoomEnabled() const { return bAutoZoom; }
	void EnableAutoZoom() { bAutoZoom = true; }
	void DisableAutoZoom() { bAutoZoom = false; }
	void SetAutoZoom(bool bOnOff) { bAutoZoom = bOnOff; }

	void SetDefaultValueRange(double InDefaultMinValue, double InDefaultMaxValue) { DefaultMinValue = InDefaultMinValue; DefaultMaxValue = InDefaultMaxValue; }
	void ResetDefaultValueRange();

	bool IsStacked() const { return bIsStacked; }
	void SetStacked(bool bOnOff) { bIsStacked = bOnOff; }

	TSharedPtr<FMemoryGraphSeries> GetMainSeries() const { return MainSeries; }
	void SetMainSeries(TSharedPtr<FMemoryGraphSeries> InMainSeries) { MainSeries = InMainSeries; }

	virtual void Update(const ITimingTrackUpdateContext& Context) override;
	virtual void InitTooltip(FTooltipDrawState& InOutTooltip, const ITimingEvent& InTooltipEvent) const override;

	TSharedPtr<FMemTagGraphSeries> GetMemTagSeries(FMemoryTrackerId InMemTrackerId, FMemoryTagSetId InMemTagSetId, FMemoryTagId InMemTagId);
	TSharedPtr<FMemTagGraphSeries> AddMemTagSeries(FMemoryTrackerId InMemTrackerId, FMemoryTagSetId InMemTagSetId, FMemoryTagId InMemTagId);
	int32 RemoveMemTagSeries(FMemoryTrackerId InMemTrackerId, FMemoryTagSetId InMemTagSetId, FMemoryTagId InMemTagId);
	int32 RemoveAllMemTagSeries();

	TSharedPtr<FAllocationsGraphSeries> GetTimelineSeries(FAllocationsGraphSeries::ETimeline InTimeline);
	TSharedPtr<FAllocationsGraphSeries> AddTimelineSeries(FAllocationsGraphSeries::ETimeline InTimeline);

	void SetAvailableTrackHeight(EMemoryTrackHeightMode InMode, float InTrackHeight);
	void SetCurrentTrackHeight(EMemoryTrackHeightMode InMode);

	static void GetUnit(const EGraphTrackLabelUnit InLabelUnit, const double InPrecision, double& OutUnitValue, const TCHAR*& OutUnitText);
	static FString FormatValue(const double InValue, const double InUnitValue, const TCHAR* InUnitText, const int32 InDecimalDigitCount);

protected:
	virtual void DrawVerticalAxisGrid(const ITimingTrackDrawContext& Context) const override;

	struct TDrawHorizontalAxisLabelParams
	{
		TDrawHorizontalAxisLabelParams(FDrawContext& InDrawContext, const FSlateBrush* InBrush, const TSharedRef<FSlateFontMeasure>& InFontMeasureService)
		: DrawContext(InDrawContext), Brush(InBrush), FontMeasureService(InFontMeasureService)
		{
		}

		FDrawContext& DrawContext;
		const FSlateBrush* Brush;
		const TSharedRef<FSlateFontMeasure>& FontMeasureService;
		FLinearColor TextBgColor;
		FLinearColor TextColor;
		float X;
		float Y;
		double Value;
		double Precision;
		bool bShowTextDetail;
		FString Prefix;
	};
	void DrawHorizontalAxisLabel(const TDrawHorizontalAxisLabelParams& Params) const;

protected:
	FMemorySharedState& SharedState;

	EGraphTrackLabelUnit LabelUnit;

	/**
	 * Number of decimal digits for labels.
	 * Specifies the number of decimal digits to use when formatting labels of the vertical axis grid.
	 * If negative, the formatting will use maximum the number of decimal digits specified (trims trailing 0s),
	 * otherwise, it will use exactly the number of decimal digits specified.
	 */
	int32 LabelDecimalDigitCount;

	double DefaultMinValue;
	double DefaultMaxValue;
	double AllSeriesMinValue;
	double AllSeriesMaxValue;

	bool bAutoZoom; // all series will share same scale

	float AvailableTrackHeights[static_cast<uint32>(EMemoryTrackHeightMode::Count)];

	bool bIsStacked;
	TSharedPtr<FMemoryGraphSeries> MainSeries;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::MemoryProfiler
