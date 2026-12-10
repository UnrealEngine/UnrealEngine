// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SKPIHistoryGraph.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformTime.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"

#define LOCTEXT_NAMESPACE "EditorPerformance"

namespace UE::EditorPerformance::Private
{
	/** How often to check for new values. */
	constexpr float GraphRefreshIntervalSeconds = 0.25f;
	/** Repaints at least this often, so the graph scrolls with time. */
	constexpr double ScrollRepaintIntervalSeconds = 1.0;
	constexpr double MinScrollRepaintIntervalSeconds = 1.0 / 60.0;
	/** Two values further apart than this many expected intervals leave a gap in the line. */
	constexpr double GapIntervals = 2.5;
	constexpr double PulseDurationSeconds = 0.8;
	constexpr float PulseMaxSize = 16.0f;
	constexpr float LabelPadding = 4.0f;
	constexpr float TargetHorizontalGridDivisions = 4.0f;
	constexpr float LegendSwatchSize = 8.0f;
	constexpr float MarkerSize = 5.0f;

	/** Rounds a grid step up to 1, 2, 2.5 or 5 times a power of ten. */
	float GetNiceGridStep(float RawStep)
	{
		if (RawStep <= 0.0f || !FMath::IsFinite(RawStep))
		{
			return 1.0f;
		}

		const float Magnitude = FMath::Pow(10.0f, FMath::FloorToFloat(FMath::LogX(10.0f, RawStep)));
		const float Fraction = RawStep / Magnitude;
		const float NiceFraction = Fraction <= 1.0f ? 1.0f : Fraction <= 2.0f ? 2.0f : Fraction <= 2.5f ? 2.5f : Fraction <= 5.0f ? 5.0f : 10.0f;
		return NiceFraction * Magnitude;
	}

	/** Rounds its corners by half its height by default, so a square box draws a circle at any size. */
	const FSlateBrush* GetCircleBrush()
	{
		static const FSlateRoundedBoxBrush CircleBrush(FLinearColor::White);
		return &CircleBrush;
	}

	/** Pixels covered by each point when the values are averaged by bucket. */
	constexpr double PixelsPerBucket = 2.5;

	/** A raw value, or the average of a bucket of values with their range. */
	struct FPlotPoint
	{
		double Time = 0.0;
		float Value = 0.0f;
		float Min = 0.0f;
		float Max = 0.0f;
		/** Follows a gap, so the line restarts here. */
		bool bStartsRun = false;
	};

	/** How long ago a time of the graph is, such as "45 s ago", "12 min ago" or "2 h 15 min ago". */
	FText FormatTimeAgo(double Seconds)
	{
		if (FMath::RoundToInt64(Seconds) <= 0)
		{
			return LOCTEXT("KPIHistoryNow", "Now");
		}
		return FText::Format(LOCTEXT("KPIHistoryAgo", "{0} ago"), SKPIHistoryGraph::FormatDuration(Seconds));
	}

	/** Index of the oldest value of a history that is inside the window. */
	int32 GetFirstIndexInWindow(const TRingBuffer<FKPIHistorySample>& Samples, double WindowStart)
	{
		int32 Index = Samples.Num();
		while (Index > 0 && Samples[Index - 1].Time >= WindowStart)
		{
			--Index;
		}
		return Index;
	}
}

namespace UE::EditorPerformance::Private
{
	/** Interpolates between two points, the line, the range and the time. */
	FPlotPoint LerpPlotPoint(const FPlotPoint& A, const FPlotPoint& B, double Time)
	{
		const float Alpha = B.Time > A.Time ? static_cast<float>((Time - A.Time) / (B.Time - A.Time)) : 0.0f;
		return { Time, FMath::Lerp(A.Value, B.Value, Alpha), FMath::Lerp(A.Min, B.Min, Alpha), FMath::Lerp(A.Max, B.Max, Alpha), A.bStartsRun };
	}

	/**
	 * Points of a history inside the window: its raw values, or with a BucketSeconds above zero, the average of the values
	 * of each bucket of that duration. Buckets are aligned on round times so they do not shift as the graph scrolls.
	 * The line is cut exactly at the start of the window, so it scrolls out of the graph smoothly.
	 */
	void BuildPlotPoints(const TRingBuffer<FKPIHistorySample>& Samples, double WindowStart, double Now, double GapSeconds, double BucketSeconds, TArray<FPlotPoint>& OutPoints)
	{
		OutPoints.Reset();

		if (BucketSeconds <= 0.0)
		{
			// Starts with the value before the window, to cut the line at its start
			double PreviousTime = 0.0;
			bool bHasPrevious = false;
			for (int32 Index = FMath::Max(GetFirstIndexInWindow(Samples, WindowStart) - 1, 0); Index < Samples.Num(); ++Index)
			{
				const FKPIHistorySample& Sample = Samples[Index];
				if (!FMath::IsFinite(Sample.Value))
				{
					bHasPrevious = false;
					continue;
				}
				OutPoints.Add({ Sample.Time, Sample.Value, Sample.Value, Sample.Value, !bHasPrevious || Sample.Time - PreviousTime > GapSeconds });
				PreviousTime = Sample.Time;
				bHasPrevious = true;
			}
		}
		else
		{
			int64 Bucket = MIN_int64;
			int64 PreviousBucket = MIN_int64;
			double Sum = 0.0;
			int32 Count = 0;
			float Min = 0.0f;
			float Max = 0.0f;
			double FirstTime = 0.0;
			double LastTime = 0.0;
			double PreviousLastTime = 0.0;
			// Shorter gaps fall inside a bucket and are too small to see
			const double BucketGapSeconds = FMath::Max(GapSeconds, BucketSeconds);
			auto FlushBucket = [&]()
			{
				if (Count > 0)
				{
					double Time = FMath::Min((double(Bucket) + 0.5) * BucketSeconds, LastTime);
					// A bucket with values inside the window keeps its point inside it
					if (LastTime >= WindowStart)
					{
						Time = FMath::Max(Time, WindowStart);
					}
					const bool bStartsRun = PreviousBucket == MIN_int64 || FirstTime - PreviousLastTime > BucketGapSeconds;
					OutPoints.Add({ Time, static_cast<float>(Sum / Count), Min, Max, bStartsRun });
					PreviousBucket = Bucket;
					PreviousLastTime = LastTime;
				}
				Sum = 0.0;
				Count = 0;
			};

			// Starts with the bucket before the window, to cut the line at its start. It takes every value older than the
			// window, so the bucket at the left edge only averages visible values.
			const int64 WindowBucket = static_cast<int64>(FMath::FloorToDouble(WindowStart / BucketSeconds));
			const double FirstBucketStart = double(WindowBucket - 1) * BucketSeconds;
			for (int32 Index = GetFirstIndexInWindow(Samples, FirstBucketStart); Index < Samples.Num(); ++Index)
			{
				const FKPIHistorySample& Sample = Samples[Index];
				if (!FMath::IsFinite(Sample.Value))
				{
					continue;
				}

				const int64 SampleBucket = Sample.Time < WindowStart ? WindowBucket - 1 : static_cast<int64>(FMath::FloorToDouble(Sample.Time / BucketSeconds));
				if (SampleBucket != Bucket)
				{
					FlushBucket();
					Bucket = SampleBucket;
					FirstTime = Sample.Time;
					Min = Sample.Value;
					Max = Sample.Value;
				}
				Sum += Sample.Value;
				Count++;
				LastTime = Sample.Time;
				Min = FMath::Min(Min, Sample.Value);
				Max = FMath::Max(Max, Sample.Value);
			}
			FlushBucket();
		}

		// Drops the points before the window, keeping the last one to cut the line at the start of the window
		int32 NumBefore = 0;
		while (NumBefore < OutPoints.Num() && OutPoints[NumBefore].Time < WindowStart)
		{
			++NumBefore;
		}
		if (NumBefore > 0)
		{
			const bool bCutsLine = NumBefore < OutPoints.Num() && !OutPoints[NumBefore].bStartsRun;
			if (bCutsLine)
			{
				OutPoints[NumBefore - 1] = LerpPlotPoint(OutPoints[NumBefore - 1], OutPoints[NumBefore], WindowStart);
			}
			OutPoints.RemoveAt(0, bCutsLine ? NumBefore - 1 : NumBefore);
			if (!OutPoints.IsEmpty())
			{
				OutPoints[0].bStartsRun = true;
			}
		}

		// Ends the line on the newest value while the KPI is still being written, where the marker is drawn
		if (!OutPoints.IsEmpty() && !Samples.IsEmpty() && FMath::IsFinite(Samples.Last().Value) && Now - Samples.Last().Time <= GapSeconds)
		{
			const float NewestValue = Samples.Last().Value;
			OutPoints.Add({ Now, NewestValue, NewestValue, NewestValue, false });
		}
	}
}

void SKPIHistoryGraph::Construct(const FArguments& InArgs)
{
	Series = InArgs._Series;
	Bands = InArgs._Bands;
	WindowSeconds = InArgs._WindowSeconds;
	ExpectedIntervalSeconds = FMath::Max(InArgs._ExpectedIntervalSeconds, KINDA_SMALL_NUMBER);
	MaxValue = InArgs._MaxValue;
	MinAutoMaxValue = InArgs._MinAutoMaxValue;
	Threshold = InArgs._Threshold;
	FormatAxisValue = InArgs._FormatAxisValue;
	FormatValue = InArgs._FormatValue;
	EmptyText = InArgs._EmptyText;
	OnZoom = InArgs._OnZoom;

	LastNumRecorded = GetNumRecorded();

	RegisterActiveTimer(UE::EditorPerformance::Private::GraphRefreshIntervalSeconds, FWidgetActiveTimerDelegate::CreateSP(this, &SKPIHistoryGraph::RefreshGraph));
}

uint64 SKPIHistoryGraph::GetNumRecorded() const
{
	uint64 NumRecorded = 0;
	for (const FKPIHistoryGraphSeries& Line : Series)
	{
		NumRecorded += Line.History.IsValid() ? Line.History->GetNumRecorded() : 0;
	}
	return NumRecorded;
}

EActiveTimerReturnType SKPIHistoryGraph::RefreshGraph(double InCurrentTime, float InDeltaTime)
{
	using namespace UE::EditorPerformance::Private;

	const double CurrentTime = FSlateApplication::Get().GetCurrentTime();
	const uint64 NumRecorded = GetNumRecorded();
	if (NumRecorded != LastNumRecorded)
	{
		LastNumRecorded = NumRecorded;
		LastScrollTime = CurrentTime;
		Invalidate(EInvalidateWidgetReason::Paint);

		// Pulse around the new value, repainting every frame until the pulse fades out
		PulseStartTime = CurrentTime;
		if (!PulseTimerHandle.IsValid())
		{
			PulseTimerHandle = RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SKPIHistoryGraph::AnimatePulse));
		}
	}
	else if (CurrentTime - LastScrollTime >= ScrollIntervalSeconds)
	{
		LastScrollTime = CurrentTime;
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	// Zoomed in, a pixel lasts less than this poll, so scroll from a timer of every frame
	if (ScrollIntervalSeconds < GraphRefreshIntervalSeconds && !ScrollTimerHandle.IsValid())
	{
		ScrollTimerHandle = RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SKPIHistoryGraph::ScrollGraph));
	}
	return EActiveTimerReturnType::Continue;
}

EActiveTimerReturnType SKPIHistoryGraph::ScrollGraph(double InCurrentTime, float InDeltaTime)
{
	if (ScrollIntervalSeconds >= UE::EditorPerformance::Private::GraphRefreshIntervalSeconds)
	{
		ScrollTimerHandle.Reset();
		return EActiveTimerReturnType::Stop;
	}

	const double CurrentTime = FSlateApplication::Get().GetCurrentTime();
	if (CurrentTime - LastScrollTime >= ScrollIntervalSeconds)
	{
		LastScrollTime = CurrentTime;
		Invalidate(EInvalidateWidgetReason::Paint);
	}
	return EActiveTimerReturnType::Continue;
}

EActiveTimerReturnType SKPIHistoryGraph::AnimatePulse(double InCurrentTime, float InDeltaTime)
{
	Invalidate(EInvalidateWidgetReason::Paint);
	if (FSlateApplication::Get().GetCurrentTime() - PulseStartTime >= UE::EditorPerformance::Private::PulseDurationSeconds)
	{
		PulseTimerHandle.Reset();
		return EActiveTimerReturnType::Stop;
	}
	return EActiveTimerReturnType::Continue;
}

FText SKPIHistoryGraph::FormatDuration(double Seconds)
{
	const int64 TotalSeconds = FMath::Max<int64>(FMath::RoundToInt64(Seconds), 0);
	if (TotalSeconds < 60)
	{
		return FText::Format(LOCTEXT("KPIHistoryDurationSeconds", "{0} s"), TotalSeconds);
	}

	const int64 TotalMinutes = TotalSeconds / 60;
	if (TotalMinutes < 60)
	{
		return FText::Format(LOCTEXT("KPIHistoryDurationMinutes", "{0} min"), TotalMinutes);
	}

	const int64 Hours = TotalMinutes / 60;
	const int64 Minutes = TotalMinutes % 60;
	return Minutes == 0
		? FText::Format(LOCTEXT("KPIHistoryDurationHours", "{0} h"), Hours)
		: FText::Format(LOCTEXT("KPIHistoryDurationHoursMinutes", "{0} h {1} min"), Hours, Minutes);
}

FVector2D SKPIHistoryGraph::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	return FVector2D(300.0, 150.0);
}

FReply SKPIHistoryGraph::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	HoveredPosition = FVector2f(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	Invalidate(EInvalidateWidgetReason::Paint);
	return FReply::Unhandled();
}

void SKPIHistoryGraph::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	SLeafWidget::OnMouseLeave(MouseEvent);
	HoveredPosition.Reset();
	Invalidate(EInvalidateWidgetReason::Paint);
}

FReply SKPIHistoryGraph::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (OnZoom.IsBound() && MouseEvent.IsControlDown())
	{
		OnZoom.Execute(MouseEvent.GetWheelDelta());
		Invalidate(EInvalidateWidgetReason::Paint);
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

int32 SKPIHistoryGraph::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	using namespace UE::EditorPerformance::Private;

	// Same clock as FKPIHistorySample::Time
	const double Now = FPlatformTime::Seconds();
	const double CurrentWindowSeconds = FMath::Max(WindowSeconds.Get(), 1.0f);
	const double WindowStart = Now - CurrentWindowSeconds;
	const double GapSeconds = ExpectedIntervalSeconds * GapIntervals;

	auto FormatAxis = [this](float Value)
	{
		return FormatAxisValue ? FormatAxisValue(Value) : FText::AsNumber(Value);
	};
	auto Format = [this](float Value)
	{
		return FMath::IsFinite(Value) ? (FormatValue ? FormatValue(Value) : FText::AsNumber(Value)) : LOCTEXT("KPIHistoryNoValue", "-");
	};

	bool bHasValues = false;
	float DataMin = TNumericLimits<float>::Max();
	float DataMax = TNumericLimits<float>::Lowest();
	for (const FKPIHistoryGraphSeries& Line : Series)
	{
		if (!Line.History.IsValid())
		{
			continue;
		}

		const TRingBuffer<FKPIHistorySample>& Samples = Line.History->GetSamples();
		for (int32 Index = GetFirstIndexInWindow(Samples, WindowStart); Index < Samples.Num(); ++Index)
		{
			const float Value = Samples[Index].Value;
			if (FMath::IsFinite(Value))
			{
				bHasValues = true;
				DataMin = FMath::Min(DataMin, Value);
				DataMax = FMath::Max(DataMax, Value);
			}
		}
	}

	// Vertical axis range, either fixed or scaled to fit the data and the threshold
	const TOptional<float> ThresholdValue = Threshold.Get();
	const TOptional<float> FixedMaxValue = MaxValue.Get();
	float AxisMin = 0.0f;
	float AxisMax = 0.0f;
	float GridStep = 1.0f;
	if (FixedMaxValue.IsSet() && FixedMaxValue.GetValue() > 0.0f)
	{
		AxisMax = FixedMaxValue.GetValue();
		GridStep = GetNiceGridStep(AxisMax / TargetHorizontalGridDivisions);
	}
	else
	{
		if (ThresholdValue.IsSet())
		{
			DataMin = FMath::Min(DataMin, ThresholdValue.GetValue());
			DataMax = FMath::Max(DataMax, ThresholdValue.GetValue());
		}
		if (DataMin > DataMax)
		{
			// No data yet
			DataMin = 0.0f;
			DataMax = 0.0f;
		}

		// The axis starts at zero, or below it for negative values
		const float Low = FMath::Min(DataMin, 0.0f);
		const float High = FMath::Max(DataMax, MinAutoMaxValue);

		GridStep = GetNiceGridStep((High - Low) / TargetHorizontalGridDivisions);
		AxisMin = FMath::FloorToFloat(Low / GridStep) * GridStep;
		AxisMax = FMath::Max(FMath::CeilToFloat(High / GridStep) * GridStep, AxisMin + GridStep);
	}

	// Horizontal grid values, skipping a step that would crowd the top label
	TArray<float> GridValues;
	const int32 FirstGridStep = FMath::CeilToInt(AxisMin / GridStep);
	for (int32 Step = FirstGridStep; float(Step) * GridStep < AxisMax - GridStep * 0.25f; ++Step)
	{
		GridValues.Add(float(Step) * GridStep);
	}
	GridValues.Add(AxisMax);

	const FSlateFontInfo LabelFont = FCoreStyle::GetDefaultFontStyle("Regular", 8);
	const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const FSlateBrush* WhiteBrush = FAppStyle::GetBrush("WhiteBrush");
	const ESlateDrawEffect DrawEffects = ShouldBeEnabled(bParentEnabled) ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
	const FLinearColor LabelColor = FStyleColors::Foreground.GetSpecifiedColor();
	const FLinearColor GridColor = LabelColor.CopyWithNewOpacity(0.1f);

	auto Measure = [&FontMeasure, &LabelFont](const FText& Text)
	{
		return FVector2f(FontMeasure->Measure(Text, LabelFont));
	};

	TArray<FText> GridLabels;
	float AxisLabelWidth = 0.0f;
	for (const float GridValue : GridValues)
	{
		GridLabels.Add(FormatAxis(GridValue));
		AxisLabelWidth = FMath::Max(AxisLabelWidth, Measure(GridLabels.Last()).X);
	}
	const float LabelHeight = Measure(FText::FromString(TEXT("0"))).Y;

	// Reserve room on the left for the axis labels, above for the legend and below for the time labels
	const bool bShowLegend = Series.Num() > 1;
	const FVector2f Size = AllottedGeometry.GetLocalSize();
	const FSlateRect PlotRect(
		AxisLabelWidth + 2.0f * LabelPadding,
		bShowLegend ? LabelHeight + LabelPadding : LabelHeight * 0.5f,
		Size.X - LabelPadding,
		Size.Y - LabelHeight - LabelPadding);
	const FVector2f PlotSize = PlotRect.GetSize2f();
	if (PlotSize.X <= 1.0f || PlotSize.Y <= 1.0f)
	{
		return LayerId;
	}

	// Now is on the right edge and older values scroll to the left
	auto TimeToX = [&PlotRect, &PlotSize, Now, CurrentWindowSeconds](double Time)
	{
		return PlotRect.Right - static_cast<float>((Now - Time) / CurrentWindowSeconds) * PlotSize.X;
	};
	auto ValueToY = [&PlotRect, &PlotSize, AxisMin, AxisMax](float Value)
	{
		return PlotRect.Bottom - FMath::Clamp((Value - AxisMin) / (AxisMax - AxisMin), 0.0f, 1.0f) * PlotSize.Y;
	};
	// Fills start from zero, or from the edge of the axis when zero is off the axis
	const float BaselineY = ValueToY(FMath::Clamp(0.0f, AxisMin, AxisMax));

	auto DrawLabel = [&](const FText& Text, const FVector2f& Position, int32 Layer, const FLinearColor& Color)
	{
		FSlateDrawElement::MakeText(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(Measure(Text), FSlateLayoutTransform(Position)), Text, LabelFont, DrawEffects, Color);
	};
	auto DrawBox = [&](const FVector2f& Position, const FVector2f& BoxSize, int32 Layer, const FLinearColor& Color)
	{
		FSlateDrawElement::MakeBox(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(BoxSize, FSlateLayoutTransform(Position)), WhiteBrush, DrawEffects, Color);
	};
	auto DrawSegment = [&](const FVector2f& Start, const FVector2f& End, int32 Layer, const FLinearColor& Color)
	{
		const bool bAntialias = false;
		FSlateDrawElement::MakeLines(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(), TArray<FVector2f>({ Start, End }), DrawEffects, Color, bAntialias);
	};
	auto DrawMarker = [&](const FVector2f& Center, float MarkerDiameter, int32 Layer, const FLinearColor& Color)
	{
		FSlateDrawElement::MakeBox(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(FVector2f(MarkerDiameter), FSlateLayoutTransform(Center - FVector2f(MarkerDiameter * 0.5f))), GetCircleBrush(), DrawEffects, Color);
	};

	const int32 BackgroundLayer = LayerId;
	const int32 BandLayer = LayerId + 1;
	const int32 GridLayer = LayerId + 2;
	const int32 FillLayer = LayerId + 3;
	const int32 LineLayer = LayerId + 4;
	const int32 HoverLayer = LayerId + 5;

	DrawBox(PlotRect.GetTopLeft2f(), PlotSize, BackgroundLayer, FStyleColors::Recessed.GetSpecifiedColor());

	// Background bands, merging neighbours of the same color
	if (Bands.IsSet() && Bands->History.IsValid() && Bands->GetBand)
	{
		const TRingBuffer<FKPIHistorySample>& Samples = Bands->History->GetSamples();
		TOptional<FLinearColor> RunColor;
		double RunStart = 0.0;
		double RunEnd = 0.0;
		auto FlushRun = [&]()
		{
			if (RunColor.IsSet())
			{
				const float Left = FMath::Max(TimeToX(RunStart), PlotRect.Left);
				const float Right = FMath::Min(TimeToX(RunEnd), PlotRect.Right);
				if (Right > Left)
				{
					DrawBox(FVector2f(Left, PlotRect.Top), FVector2f(Right - Left, PlotSize.Y), BandLayer, RunColor.GetValue());
				}
				RunColor.Reset();
			}
		};

		// Start one value before the window so a band already in progress is drawn from the left edge
		for (int32 Index = FMath::Max(GetFirstIndexInWindow(Samples, WindowStart) - 1, 0); Index < Samples.Num(); ++Index)
		{
			const double Start = Samples[Index].Time;
			const double End = FMath::Min(Index + 1 < Samples.Num() ? Samples[Index + 1].Time : Now, Start + GapSeconds);
			const TOptional<FKPIHistoryGraphBand> Band = Bands->GetBand(Samples[Index].Value);
			if (Band.IsSet() && RunColor.IsSet() && RunColor.GetValue() == Band->Color && FMath::IsNearlyEqual(RunEnd, Start))
			{
				RunEnd = End;
				continue;
			}

			FlushRun();
			if (Band.IsSet())
			{
				RunColor = Band->Color;
				RunStart = Start;
				RunEnd = End;
			}
		}
		FlushRun();
	}

	// Horizontal grid lines with their labels
	for (int32 GridIndex = 0; GridIndex < GridValues.Num(); ++GridIndex)
	{
		const float Y = ValueToY(GridValues[GridIndex]);
		DrawSegment(FVector2f(PlotRect.Left, Y), FVector2f(PlotRect.Right, Y), GridLayer, GridColor);

		const FVector2f GridLabelSize = Measure(GridLabels[GridIndex]);
		DrawLabel(GridLabels[GridIndex], FVector2f(PlotRect.Left - LabelPadding - GridLabelSize.X, Y - GridLabelSize.Y * 0.5f), GridLayer, LabelColor);
	}

	// Vertical grid lines on round times, so they scroll with time
	{
		// About a dozen lines at most
		static constexpr double GridSpacings[] = { 60.0, 300.0, 600.0, 1800.0, 3600.0, 7200.0 };
		double GridSpacingSeconds = GridSpacings[UE_ARRAY_COUNT(GridSpacings) - 1];
		for (const double Spacing : GridSpacings)
		{
			if (CurrentWindowSeconds / Spacing <= 12.0)
			{
				GridSpacingSeconds = Spacing;
				break;
			}
		}

		for (double GridTime = FMath::FloorToDouble(Now / GridSpacingSeconds) * GridSpacingSeconds; GridTime > WindowStart; GridTime -= GridSpacingSeconds)
		{
			const float X = TimeToX(GridTime);
			DrawSegment(FVector2f(X, PlotRect.Top), FVector2f(X, PlotRect.Bottom), GridLayer, GridColor);
		}
	}

	const float TimeLabelY = PlotRect.Bottom + LabelPadding * 0.5f;
	const FText OldestLabel = FormatTimeAgo(CurrentWindowSeconds);
	const FText NewestLabel = LOCTEXT("KPIHistoryNewest", "Now");
	DrawLabel(OldestLabel, FVector2f(PlotRect.Left, TimeLabelY), GridLayer, LabelColor);
	DrawLabel(NewestLabel, FVector2f(PlotRect.Right - Measure(NewestLabel).X, TimeLabelY), GridLayer, LabelColor);

	// Legend, right aligned above the plot
	if (bShowLegend)
	{
		float LegendX = PlotRect.Right;
		for (int32 SeriesIndex = Series.Num() - 1; SeriesIndex >= 0; --SeriesIndex)
		{
			const FKPIHistoryGraphSeries& Line = Series[SeriesIndex];
			const FVector2f LegendLabelSize = Measure(Line.Label);
			LegendX -= LegendLabelSize.X;
			DrawLabel(Line.Label, FVector2f(LegendX, 0.0f), GridLayer, LabelColor);
			LegendX -= LegendSwatchSize + LabelPadding;
			DrawBox(FVector2f(LegendX, (LabelHeight - LegendSwatchSize) * 0.5f), FVector2f(LegendSwatchSize), GridLayer, Line.Color.GetSpecifiedColor());
			LegendX -= 3.0f * LabelPadding;
		}
	}

	if (ThresholdValue.IsSet())
	{
		const float Y = ValueToY(ThresholdValue.GetValue());
		FSlateDrawElement::MakeDashedLines(OutDrawElements, LineLayer, AllottedGeometry.ToPaintGeometry(), TArray<FVector2f>({ FVector2f(PlotRect.Left, Y), FVector2f(PlotRect.Right, Y) }), DrawEffects, FStyleColors::Warning.GetSpecifiedColor(), 1.0f, 6.0f);
	}

	const FText CurrentEmptyText = EmptyText.Get();
	if (!bHasValues && !CurrentEmptyText.IsEmpty())
	{
		const FVector2f EmptyTextSize = Measure(CurrentEmptyText);
		DrawLabel(CurrentEmptyText, PlotRect.GetCenter2f() - EmptyTextSize * 0.5f, LineLayer, LabelColor.CopyWithNewOpacity(0.6f));
	}

	// With more values than pixels, each point averages a bucket of values, so the line stays readable
	const double PixelSeconds = CurrentWindowSeconds / PlotSize.X;
	ScrollIntervalSeconds = FMath::Clamp(PixelSeconds, MinScrollRepaintIntervalSeconds, ScrollRepaintIntervalSeconds);
	const double BucketSeconds = PixelSeconds > ExpectedIntervalSeconds ? PixelSeconds * PixelsPerBucket : 0.0;

	TArray<TArray<FPlotPoint>> SeriesPoints;
	SeriesPoints.SetNum(Series.Num());
	for (int32 SeriesIndex = 0; SeriesIndex < Series.Num(); ++SeriesIndex)
	{
		if (Series[SeriesIndex].History.IsValid())
		{
			BuildPlotPoints(Series[SeriesIndex].History->GetSamples(), WindowStart, Now, GapSeconds, BucketSeconds, SeriesPoints[SeriesIndex]);
		}
	}

	const FSlateRenderTransform& RenderTransform = AllottedGeometry.GetAccumulatedRenderTransform();
	const FSlateResourceHandle ResourceHandle = FSlateApplication::Get().GetRenderer()->GetResourceHandle(*WhiteBrush);

	// Strip of quads between two lines that share their X, such as a line and the baseline
	auto DrawStrip = [&](TConstArrayView<FVector2f> Top, TConstArrayView<FVector2f> Bottom, const FColor& Color)
	{
		TArray<FSlateVertex> Verts;
		TArray<SlateIndex> Indices;
		Verts.Reserve(Top.Num() * 2);
		Indices.Reserve((Top.Num() - 1) * 6);
		for (int32 PointIndex = 0; PointIndex < Top.Num(); ++PointIndex)
		{
			Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(RenderTransform, Top[PointIndex], FVector2f::ZeroVector, Color));
			Verts.Add(FSlateVertex::Make<ESlateVertexRounding::Disabled>(RenderTransform, Bottom[PointIndex], FVector2f::ZeroVector, Color));
			if (PointIndex > 0)
			{
				const SlateIndex Base = SlateIndex((PointIndex - 1) * 2);
				Indices.Append({ Base, SlateIndex(Base + 1), SlateIndex(Base + 2), SlateIndex(Base + 1), SlateIndex(Base + 3), SlateIndex(Base + 2) });
			}
		}
		FSlateDrawElement::MakeCustomVerts(OutDrawElements, FillLayer, ResourceHandle, Verts, Indices, nullptr, 0, 0, DrawEffects);
	};

	for (int32 SeriesIndex = 0; SeriesIndex < Series.Num(); ++SeriesIndex)
	{
		const FKPIHistoryGraphSeries& Line = Series[SeriesIndex];
		const TArray<FPlotPoint>& Points = SeriesPoints[SeriesIndex];
		const FLinearColor LineColor = Line.Color.GetSpecifiedColor();

		int32 RunStart = 0;
		while (RunStart < Points.Num())
		{
			int32 RunEnd = RunStart + 1;
			while (RunEnd < Points.Num() && !Points[RunEnd].bStartsRun)
			{
				++RunEnd;
			}

			TArray<FVector2f> LinePoints;
			TArray<FVector2f> MinPoints;
			TArray<FVector2f> MaxPoints;
			TArray<FVector2f> BaselinePoints;
			bool bHasRange = false;
			for (int32 PointIndex = RunStart; PointIndex < RunEnd; ++PointIndex)
			{
				const FPlotPoint& Point = Points[PointIndex];
				const float X = TimeToX(Point.Time);
				LinePoints.Add(FVector2f(X, ValueToY(Point.Value)));
				MinPoints.Add(FVector2f(X, ValueToY(Point.Min)));
				MaxPoints.Add(FVector2f(X, ValueToY(Point.Max)));
				BaselinePoints.Add(FVector2f(X, BaselineY));
				bHasRange |= Point.Min != Point.Max;
			}

			if (LinePoints.Num() == 1)
			{
				DrawBox(LinePoints[0] - FVector2f(1.5f), FVector2f(3.0f), LineLayer, LineColor);
			}
			else
			{
				if (Line.bFilled)
				{
					DrawStrip(LinePoints, BaselinePoints, LineColor.CopyWithNewOpacity(0.2f).ToFColorSRGB());
				}
				// The range of the averaged values, faint behind the line so spikes stay visible
				if (bHasRange)
				{
					DrawStrip(MaxPoints, MinPoints, LineColor.CopyWithNewOpacity(0.2f).ToFColorSRGB());
				}
				const bool bAntialias = true;
				FSlateDrawElement::MakeLines(OutDrawElements, LineLayer, AllottedGeometry.ToPaintGeometry(), LinePoints, DrawEffects, LineColor, bAntialias, 1.5f);
			}

			RunStart = RunEnd;
		}
	}

	// Newest value of each KPI still being written, pulsing when it arrives
	{
		const float PulseAlpha = PulseStartTime >= 0.0
			? 1.0f - FMath::Clamp(static_cast<float>((FSlateApplication::Get().GetCurrentTime() - PulseStartTime) / PulseDurationSeconds), 0.0f, 1.0f)
			: 0.0f;
		const float PulseSize = FMath::Lerp(PulseMaxSize, MarkerSize, PulseAlpha);

		for (const FKPIHistoryGraphSeries& Line : Series)
		{
			if (!Line.History.IsValid() || Line.History->GetSamples().IsEmpty())
			{
				continue;
			}

			const FKPIHistorySample& Newest = Line.History->GetSamples().Last();
			if (Now - Newest.Time > GapSeconds || !FMath::IsFinite(Newest.Value))
			{
				continue;
			}

			// At the right edge, where the line holds the newest value
			const FVector2f Point(TimeToX(Now), ValueToY(Newest.Value));
			const FLinearColor Color = Line.Color.GetSpecifiedColor();
			DrawMarker(Point, MarkerSize, LineLayer, Color);
			if (PulseAlpha > 0.0f)
			{
				DrawMarker(Point, PulseSize, LineLayer, Color.CopyWithNewOpacity(0.5f * PulseAlpha));
			}
		}
	}

	// Hover readout of the values under the cursor
	if (HoveredPosition.IsSet() && bHasValues && PlotRect.ContainsPoint(HoveredPosition.GetValue()))
	{
		const float X = HoveredPosition->X;
		const double HoveredTime = Now - static_cast<double>((PlotRect.Right - X) / PlotSize.X) * CurrentWindowSeconds;

		DrawSegment(FVector2f(X, PlotRect.Top), FVector2f(X, PlotRect.Bottom), HoverLayer, LabelColor.CopyWithNewOpacity(0.4f));

		TArray<FText> ReadoutLines;
		ReadoutLines.Add(FormatTimeAgo(Now - HoveredTime));

		for (int32 SeriesIndex = 0; SeriesIndex < Series.Num(); ++SeriesIndex)
		{
			const FKPIHistoryGraphSeries& Line = Series[SeriesIndex];

			// The point closest to the cursor, if one is close enough
			const double MaxDistanceSeconds = BucketSeconds > 0.0 ? BucketSeconds : ExpectedIntervalSeconds;
			const FPlotPoint* Closest = nullptr;
			for (const FPlotPoint& Point : SeriesPoints[SeriesIndex])
			{
				if (!Closest || FMath::Abs(Point.Time - HoveredTime) < FMath::Abs(Closest->Time - HoveredTime))
				{
					Closest = &Point;
				}
			}
			if (Closest && FMath::Abs(Closest->Time - HoveredTime) > MaxDistanceSeconds)
			{
				Closest = nullptr;
			}

			FText Value = LOCTEXT("KPIHistoryNoValue", "-");
			if (Closest)
			{
				DrawMarker(FVector2f(TimeToX(Closest->Time), ValueToY(Closest->Value)), MarkerSize, HoverLayer, Line.Color.GetSpecifiedColor());
				Value = Closest->Min == Closest->Max
					? Format(Closest->Value)
					: FText::Format(LOCTEXT("KPIHistoryAverageReadout", "{0} ({1} - {2})"), Format(Closest->Value), Format(Closest->Min), Format(Closest->Max));
			}
			ReadoutLines.Add(Line.Label.IsEmpty() ? Value : FText::Format(LOCTEXT("KPIHistoryReadoutLine", "{0}: {1}"), Line.Label, Value));
		}

		if (Bands.IsSet() && Bands->History.IsValid() && Bands->GetBand)
		{
			// The band of the last value written before the cursor, unless it ended in a gap
			const TRingBuffer<FKPIHistorySample>& Samples = Bands->History->GetSamples();
			for (int32 Index = Samples.Num() - 1; Index >= 0; --Index)
			{
				if (Samples[Index].Time <= HoveredTime)
				{
					if (HoveredTime - Samples[Index].Time <= GapSeconds)
					{
						if (const TOptional<FKPIHistoryGraphBand> Band = Bands->GetBand(Samples[Index].Value); Band.IsSet() && !Band->Label.IsEmpty())
						{
							ReadoutLines.Add(Band->Label);
						}
					}
					break;
				}
			}
		}

		float ReadoutWidth = 0.0f;
		for (const FText& ReadoutLine : ReadoutLines)
		{
			ReadoutWidth = FMath::Max(ReadoutWidth, Measure(ReadoutLine).X);
		}
		const FVector2f ReadoutSize(ReadoutWidth + 2.0f * LabelPadding, float(ReadoutLines.Num()) * LabelHeight + 2.0f * LabelPadding);

		// Keep the readout inside the plot by flipping it to the left of the cursor near the right edge
		float ReadoutX = X + 2.0f * LabelPadding;
		if (ReadoutX + ReadoutSize.X > PlotRect.Right)
		{
			ReadoutX = X - 2.0f * LabelPadding - ReadoutSize.X;
		}
		const FVector2f ReadoutPosition(FMath::Max(ReadoutX, PlotRect.Left), PlotRect.Top + LabelPadding);

		DrawBox(ReadoutPosition, ReadoutSize, HoverLayer + 1, FStyleColors::Dropdown.GetSpecifiedColor());
		for (int32 LineIndex = 0; LineIndex < ReadoutLines.Num(); ++LineIndex)
		{
			DrawLabel(ReadoutLines[LineIndex], ReadoutPosition + FVector2f(LabelPadding, LabelPadding + float(LineIndex) * LabelHeight), HoverLayer + 2, LabelColor);
		}
	}

	return HoverLayer + 2;
}

#undef LOCTEXT_NAMESPACE
