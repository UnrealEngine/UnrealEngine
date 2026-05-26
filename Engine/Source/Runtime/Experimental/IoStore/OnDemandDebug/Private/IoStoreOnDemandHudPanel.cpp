// Copyright Epic Games, Inc. All Rights Reserved.

#include "IoStoreOnDemandHudPanel.h"

#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "GlobalRenderResources.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#if WITH_EDITOR
#include "Debug/DebugDrawService.h"
#endif // WITH_EDITOR

namespace UE::IoStore
{

static bool GIaxShowDebugHud = false;
static FAutoConsoleVariableRef CVar_IaxShowDebugHud(
	TEXT("iax.ShowDebugHud"),
	GIaxShowDebugHud,
	TEXT("Show the IAX debug hud."),
	ECVF_Default);

static int32 GIaxHudPos = 2;
static FAutoConsoleVariableRef CVar_IaxHudPos(
	TEXT("iax.HudPos"),
	GIaxHudPos,
	TEXT("Position of the IAX debug hud. 0=centre, 1=top-left, 2=top-right, 3=bottom-left, 4=bottom-right."),
	ECVF_Default);

static int32 GIaxHudOpacity = 75;
static FAutoConsoleVariableRef CVar_IaxHudOpacity(
	TEXT("iax.HudOpacity"),
	GIaxHudOpacity,
	TEXT("Background opacity of the IAX debug hud, 0-100."),
	ECVF_Default);

static bool GIaxHudShowDataRate = true;
static FAutoConsoleVariableRef CVar_IaxHudShowDataRate(
	TEXT("iax.HudShowDataRate"),
	GIaxHudShowDataRate,
	TEXT("Show the data rate graph in the IAX debug hud."),
	ECVF_Default);

static bool GIaxHudShowDataRateCap = true;
static FAutoConsoleVariableRef CVar_IaxHudShowDataRateCap(
	TEXT("iax.HudShowDataRateCap"),
	GIaxHudShowDataRateCap,
	TEXT("Show the data rate cap overlay on the data rate graph."),
	ECVF_Default);

static bool GIaxHudShowDataRateValues = true;
static FAutoConsoleVariableRef CVar_IaxHudShowDataRateValues(
	TEXT("iax.HudShowDataRateValues"),
	GIaxHudShowDataRateValues,
	TEXT("Show numeric value labels on the data rate graph (Y-axis scale and per-bar samples)."),
	ECVF_Default);

static int32 GIaxHudScale = 80;
static FAutoConsoleVariableRef CVar_IaxHudScale(
	TEXT("iax.HudScale"),
	GIaxHudScale,
	TEXT("Scale of the IAX debug hud as a percentage. 100 = normal size, 50 = half size."),
	ECVF_Default);

static constexpr int32 NumHorizontalGridLines = 3;

enum class EGraphChartType : uint8
{
	Line,
	Bars,
};

struct FGraphData
{
	uint32 Samples[FOnDemandHttpStats::SAMPLE_COUNT];
	int32 RateLimitSamples[FOnDemandHttpStats::SAMPLE_COUNT];
	uint32 PeakValue;
	float Phase;
	float BackgroundAlpha;
	EGraphChartType ChartType = EGraphChartType::Bars;
};

/** Renders a line-style sample plot with fill, glow, and bright core passes. Phase scrolls the line continuously left to keep motion smooth between sample updates. */
static void DrawGraphLine(
	UCanvas* Canvas,
	FVector2D Origin,
	FVector2D Size,
	const FGraphData& GraphData)
{
	const double RightEdge = Origin.X + Size.X;
	const float MaxSample = float(FMath::Max(GraphData.PeakValue, 1u));

	const int32 NumSamples = FOnDemandHttpStats::SAMPLE_COUNT;
	const double SlotWidth = Size.X / (NumSamples - 1);
	const double Bottom = Origin.Y + Size.Y;

	// Phase shifts all points left continuously within each 1-second window for smooth scrolling.
	auto GetX = [&](int32 Index) -> double
	{
		return RightEdge - (float(Index) + GraphData.Phase) * SlotWidth;
	};
	auto GetY = [&](int32 Index) -> double
	{
		return Origin.Y + Size.Y * (1.0 - double(GraphData.Samples[Index]) / MaxSample);
	};

	const FLinearColor GridColor(0.25f, 0.25f, 0.25f, 0.4f);

	// Vertical grid: fixed 1-second intervals, stationary on screen.
	for (int32 GridIndex = 1; GridIndex < NumSamples; GridIndex++)
	{
		const double GridX = Origin.X + GridIndex * SlotWidth;
		if (GridX >= RightEdge)
		{
			continue;
		}

		FCanvasLineItem VLine(FVector2D(GridX, Origin.Y), FVector2D(GridX, Bottom));
		VLine.LineThickness = 1.0f;
		VLine.SetColor(GridColor);
		Canvas->DrawItem(VLine);
	}

	// Build line segments (hold + sample-to-sample) for fill and line passes
	struct FSegment { FVector2D P0, P1; };
	TArray<FSegment, TInlineAllocator<FOnDemandHttpStats::SAMPLE_COUNT + 1>> Segments;

	// Hold segment: flat line from right edge to the newest (scrolling) sample point, clamped to the left edge
	const double HoldX = FMath::Max(GetX(0), Origin.X);
	Segments.Add({ FVector2D(RightEdge, GetY(0)), FVector2D(HoldX, GetY(0)) });

	// Sample-to-sample segments, newer (right) to older (left)
	for (int32 SegIndex = 0; SegIndex < NumSamples - 1; SegIndex++)
	{
		FVector2D P0(GetX(SegIndex), GetY(SegIndex));
		FVector2D P1(GetX(SegIndex + 1), GetY(SegIndex + 1));

		if (P0.X < Origin.X && P1.X < Origin.X)
		{
			continue;
		}

		if (P1.X < Origin.X)
		{
			const double T = (Origin.X - P0.X) / (P1.X - P0.X);
			P1 = FMath::Lerp(P0, P1, T);
		}
		Segments.Add({ P0, P1 });
	}

	// Gradient fill under the curve: opaque teal at the line, transparent at the baseline
	{
		const FLinearColor TopColor(0.2f, 0.8f, 0.8f, 0.18f);
		const FLinearColor BotColor(0.2f, 0.8f, 0.8f, 0.00f);

		FCanvasTriangleItem FillItem(FVector2D::ZeroVector, FVector2D::ZeroVector, FVector2D::ZeroVector, GWhiteTexture);
		FillItem.BlendMode = SE_BLEND_Translucent;
		FillItem.TriangleList.Reset();

		for (const FSegment& Seg : Segments)
		{
			const FVector2D BotR(Seg.P0.X, Bottom);
			const FVector2D BotL(Seg.P1.X, Bottom);

			FCanvasUVTri T1;
			T1.V0_Pos = Seg.P1; T1.V0_Color = TopColor; T1.V0_UV = FVector2D::ZeroVector;
			T1.V1_Pos = Seg.P0; T1.V1_Color = TopColor; T1.V1_UV = FVector2D::ZeroVector;
			T1.V2_Pos = BotR; T1.V2_Color = BotColor; T1.V2_UV = FVector2D::ZeroVector;
			FillItem.TriangleList.Add(T1);

			FCanvasUVTri T2;
			T2.V0_Pos = Seg.P1; T2.V0_Color = TopColor; T2.V0_UV = FVector2D::ZeroVector;
			T2.V1_Pos = BotR; T2.V1_Color = BotColor; T2.V1_UV = FVector2D::ZeroVector;
			T2.V2_Pos = BotL; T2.V2_Color = BotColor; T2.V2_UV = FVector2D::ZeroVector;
			FillItem.TriangleList.Add(T2);
		}

		Canvas->DrawItem(FillItem);
	}

	// Line: soft outer glow pass then bright inner core pass
	for (const FSegment& Seg : Segments)
	{
		FCanvasLineItem Glow(Seg.P0, Seg.P1);
		Glow.LineThickness = 2.0f;
		Glow.SetColor(FLinearColor(0.2f, 0.8f, 0.8f, 0.25f));
		Canvas->DrawItem(Glow);

		FCanvasLineItem Core(Seg.P0, Seg.P1);
		Core.LineThickness = 1.0f;
		Core.SetColor(FLinearColor(0.5f, 1.0f, 1.0f, 1.0f));
		Canvas->DrawItem(Core);
	}
}

/** Renders an evenly-spaced bar chart, one bar per sample. Phase is ignored — bars sit in fixed slots so each value reads as a discrete time block. */
static void DrawGraphBars(
	UCanvas* Canvas,
	FVector2D Origin,
	FVector2D Size,
	const FGraphData& GraphData)
{
	const int32 NumSamples = FOnDemandHttpStats::SAMPLE_COUNT;
	const float MaxSample = float(FMath::Max(GraphData.PeakValue, 1u));

	const double BarSlotWidth = Size.X / NumSamples;
	const double BarFillRatio = 0.85;
	const double BarWidth = BarSlotWidth * BarFillRatio;
	const double BarGap = BarSlotWidth - BarWidth;
	const double Bottom = Origin.Y + Size.Y;

	const FLinearColor BarColor(0.5f, 1.0f, 1.0f, 0.85f);

	for (int32 SampleIndex = 0; SampleIndex < NumSamples; SampleIndex++)
	{
		// Sample[0] is the newest, drawn at the rightmost slot.
		const int32 SlotFromLeft = NumSamples - 1 - SampleIndex;
		const double BarLeft = Origin.X + SlotFromLeft * BarSlotWidth + BarGap * 0.5;
		const double BarHeight = Size.Y * double(GraphData.Samples[SampleIndex]) / MaxSample;
		const double BarTop = Bottom - BarHeight;

		FCanvasTileItem Bar(
			FVector2D(BarLeft, BarTop),
			FVector2D(BarWidth, BarHeight),
			BarColor);
		Bar.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Bar);
	}
}

/** Renders the HTTP rate limit as a red step line across the graph. The line is drawn only across the span of slots that have any data sample (so empty leading/trailing slots are skipped, but zero slots between two non-zero data points are still bridged). Samples with a non-positive cap inside that span are uncapped and produce no line for that slot; samples larger than PeakValue are clamped to the top of the graph. */
static void DrawRateLimitLine(
	UCanvas* Canvas,
	FVector2D Origin,
	FVector2D Size,
	const FGraphData& GraphData)
{
	const int32 NumSamples = FOnDemandHttpStats::SAMPLE_COUNT;
	const double SlotWidth = Size.X / NumSamples;
	const float MaxSample = float(FMath::Max(GraphData.PeakValue, 1u));

	const FLinearColor LineColor(1.0f, 0.2f, 0.2f, 0.9f);

	// Locate the active data span by finding the lowest and highest sample indices with non-zero data.
	int32 MinDataSampleIndex = NumSamples;
	int32 MaxDataSampleIndex = INDEX_NONE;
	for (int32 SampleIndex = 0; SampleIndex < NumSamples; SampleIndex++)
	{
		if (GraphData.Samples[SampleIndex] > 0)
		{
			MinDataSampleIndex = FMath::Min(MinDataSampleIndex, SampleIndex);
			MaxDataSampleIndex = FMath::Max(MaxDataSampleIndex, SampleIndex);
		}
	}

	if (MaxDataSampleIndex == INDEX_NONE)
	{
		return;
	}

	auto YForCap = [&](int32 Cap) -> double
	{
		if (float(Cap) > MaxSample)
		{
			return Origin.Y;
		}
		return Origin.Y + Size.Y * (1.0 - double(Cap) / MaxSample);
	};

	for (int32 SampleIndex = MinDataSampleIndex; SampleIndex <= MaxDataSampleIndex; SampleIndex++)
	{
		const int32 Cap = GraphData.RateLimitSamples[SampleIndex];
		if (Cap <= 0)
		{
			continue;
		}

		// Sample[0] is the newest, drawn at the rightmost slot.
		const int32 SlotFromLeft = NumSamples - 1 - SampleIndex;
		const double SlotLeft = Origin.X + SlotFromLeft * SlotWidth;
		const double SlotRight = SlotLeft + SlotWidth;
		const double SegmentY = YForCap(Cap);

		FCanvasLineItem Segment(FVector2D(SlotLeft, SegmentY), FVector2D(SlotRight, SegmentY));
		Segment.LineThickness = 1.0f;
		Segment.SetColor(LineColor);
		Canvas->DrawItem(Segment);

		// Vertical connector to the previous (newer, to the right) slot when both are capped and the level changes.
		if (SampleIndex > MinDataSampleIndex)
		{
			const int32 PreviousCap = GraphData.RateLimitSamples[SampleIndex - 1];
			if (PreviousCap > 0)
			{
				const double PreviousY = YForCap(PreviousCap);
				if (!FMath::IsNearlyEqual(SegmentY, PreviousY))
				{
					FCanvasLineItem Connector(FVector2D(SlotRight, SegmentY), FVector2D(SlotRight, PreviousY));
					Connector.LineThickness = 1.0f;
					Connector.SetColor(LineColor);
					Canvas->DrawItem(Connector);
				}
			}
		}
	}
}

/** Rounds Value up to a power-of-two-derived "nice" maximum suitable for a Y-axis scale. Each octave is sub-divided into 1.0, 1.25, 1.5, 2.0 of the next-lower power of two, e.g. 4142 -> 5120 (1.25 * 4096). */
static uint32 RoundUpToNiceScale(uint32 Value)
{
	if (Value <= 1)
	{
		return Value;
	}

	const uint32 Magnitude = uint32(1) << FMath::FloorLog2(Value);
	const uint32 Candidates[] = {
		Magnitude,
		Magnitude + (Magnitude >> 2),
		Magnitude + (Magnitude >> 1),
		Magnitude << 1,
	};

	for (uint32 Candidate : Candidates)
	{
		if (Candidate >= Value)
		{
			return Candidate;
		}
	}

	return Magnitude << 1;
}

/** Renders the numeric sample value of each bar centered below its slot, matching the bar order (newest on the right). */
static void DrawBarValueLabels(
	UCanvas* Canvas,
	const UFont* Font,
	float ScaleFactor,
	FVector2D Origin,
	FVector2D Size,
	const uint32* Samples)
{
	const int32 NumSamples = FOnDemandHttpStats::SAMPLE_COUNT;
	const double BarSlotWidth = Size.X / NumSamples;
	const double Bottom = Origin.Y + Size.Y;
	const float LabelPadding = 2.0f * ScaleFactor;

	const FLinearColor LabelColor(0.65f, 0.65f, 0.65f, 1.0f);

	for (int32 SampleIndex = 0; SampleIndex < NumSamples; SampleIndex++)
	{
		const int32 SlotFromLeft = NumSamples - 1 - SampleIndex;
		const double SlotCenter = Origin.X + (double(SlotFromLeft) + 0.5) * BarSlotWidth;

		const FString ValueText = FString::Printf(TEXT("%u"), Samples[SampleIndex]);
		float TextWidth = 0.0f, TextHeight = 0.0f;
		Canvas->TextSize(Font, ValueText, TextWidth, TextHeight);

		FCanvasTextItem ValueLabel(
			FVector2D(SlotCenter - TextWidth * ScaleFactor * 0.5f, Bottom + LabelPadding),
			FText::FromString(ValueText),
			Font,
			LabelColor);
		ValueLabel.EnableShadow(FLinearColor::Black);
		ValueLabel.Scale = FVector2D(ScaleFactor, ScaleFactor);
		Canvas->DrawItem(ValueLabel);
	}
}

/** Renders Y-axis scale labels next to the graph's horizontal lines (top edge, the grid lines, bottom edge). Labels are right-aligned to LabelRightX so digit counts line up. PeakValue labels the top line; 0 labels the bottom. */
static void DrawGraphScaleLabels(
	UCanvas* Canvas,
	const UFont* Font,
	float ScaleFactor,
	double GraphTopY,
	double GraphBottomY,
	double LabelRightX,
	uint32 PeakValue)
{
	const int32 NumLabels = NumHorizontalGridLines + 2;
	const float LineHeight = Font->GetMaxCharHeight() * ScaleFactor;
	const double GraphSpanY = GraphBottomY - GraphTopY;
	const FLinearColor LabelColor(0.65f, 0.65f, 0.65f, 1.0f);

	for (int32 ScaleIndex = 0; ScaleIndex < NumLabels; ScaleIndex++)
	{
		const bool bIsBottomLabel = (ScaleIndex == NumLabels - 1);

		// No data yet: every line would print "0", so only the bottom label is drawn for context.
		if (PeakValue == 0 && !bIsBottomLabel)
		{
			continue;
		}

		const uint32 ScaleValue = uint32(uint64(PeakValue) * uint64(NumLabels - 1 - ScaleIndex) / uint64(NumLabels - 1));
		const double LineY = GraphTopY + GraphSpanY * double(ScaleIndex) / double(NumLabels - 1);

		// Bottom label is nudged up to match the graph's left-edge padding so its glyphs don't crowd the bottom border.
		const double BottomEdgePadding = bIsBottomLabel ? 5.0 * ScaleFactor : 0.0;
		const double TextY = LineY - LineHeight * 0.5 - BottomEdgePadding;

		const FString ScaleText = FString::Printf(TEXT("%u"), ScaleValue);
		float TextWidth = 0.0f, TextHeight = 0.0f;
		Canvas->TextSize(Font, ScaleText, TextWidth, TextHeight);

		FCanvasTextItem ScaleLabel(
			FVector2D(LabelRightX - TextWidth * ScaleFactor, TextY),
			FText::FromString(ScaleText),
			Font,
			LabelColor);
		ScaleLabel.EnableShadow(FLinearColor::Black);
		ScaleLabel.Scale = FVector2D(ScaleFactor, ScaleFactor);
		Canvas->DrawItem(ScaleLabel);
	}
}

/** Renders the shared graph chrome (background, border, horizontal grid) then dispatches to the per-type renderer specified by GraphData.ChartType. */
static void DrawGraph(
	UCanvas* Canvas,
	FVector2D Origin,
	FVector2D Size,
	const FGraphData& GraphData)
{
	const FLinearColor GridColor(0.25f, 0.25f, 0.25f, 0.4f);
	const double RightEdge = Origin.X + Size.X;

	// Darker background rect to frame the plot area
	{
		FCanvasTileItem GraphBg(Origin, FVector2D(Size.X, Size.Y), FLinearColor(0.03f, 0.05f, 0.05f, GraphData.BackgroundAlpha));
		GraphBg.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(GraphBg);
	}

	// 1px border around the plot area in the grid color
	{
		FCanvasBoxItem GraphBorder(Origin, FVector2D(Size.X, Size.Y));
		GraphBorder.LineThickness = 1.0f;
		GraphBorder.SetColor(GridColor);
		Canvas->DrawItem(GraphBorder);
	}

	// Horizontal grid: evenly-spaced lines dividing the graph into equal vertical bands.
	for (int32 GridIndex = 1; GridIndex <= NumHorizontalGridLines; GridIndex++)
	{
		const double GridY = Origin.Y + Size.Y * (GridIndex / double(NumHorizontalGridLines + 1));
		FCanvasLineItem HLine(FVector2D(Origin.X, GridY), FVector2D(RightEdge, GridY));
		HLine.LineThickness = 1.0f;
		HLine.SetColor(GridColor);
		Canvas->DrawItem(HLine);
	}

	switch (GraphData.ChartType)
	{
		case EGraphChartType::Line:
			DrawGraphLine(Canvas, Origin, Size, GraphData);
			break;
		case EGraphChartType::Bars:
			DrawGraphBars(Canvas, Origin, Size, GraphData);
			break;
	}

	if (GIaxHudShowDataRateCap)
	{
		DrawRateLimitLine(Canvas, Origin, Size, GraphData);
	}
}

FIoStoreOnDemandHudPanel::FIoStoreOnDemandHudPanel()
{
	LastThroughputPollTime = FPlatformTime::Seconds();

#if WITH_EDITOR
	DebugDrawDelegateHandle = UDebugDrawService::Register(
		TEXT("Editor"), FDebugDrawDelegate::CreateRaw(this, &FIoStoreOnDemandHudPanel::OnDebugDraw));
#else
	DrawCanvas = NewObject<UCanvas>();

	if (GEngine && GEngine->GameViewport)
	{
		BindToViewport(GEngine->GameViewport);
	}
	else
	{
		// Viewport may not exist yet at module startup — bind once it's ready.
		ViewportCreatedHandle = UGameViewportClient::OnViewportCreated().AddRaw(
			this, &FIoStoreOnDemandHudPanel::OnViewportCreated);
	}
#endif // WITH_EDITOR
}

FIoStoreOnDemandHudPanel::~FIoStoreOnDemandHudPanel()
{
#if WITH_EDITOR
	UDebugDrawService::Unregister(DebugDrawDelegateHandle);
#else
	UGameViewportClient::OnViewportCreated().Remove(ViewportCreatedHandle);

	if (GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->OnEndDraw().Remove(EndDrawDelegateHandle);
	}
#endif // WITH_EDITOR
}

void FIoStoreOnDemandHudPanel::AddReferencedObjects(FReferenceCollector& Collector)
{
#if !WITH_EDITOR
	Collector.AddReferencedObject(DrawCanvas);
#endif // !WITH_EDITOR
}

#if WITH_EDITOR
void FIoStoreOnDemandHudPanel::OnDebugDraw(UCanvas* Canvas, APlayerController*)
{
	OnDraw(Canvas);
}
#else
void FIoStoreOnDemandHudPanel::BindToViewport(UGameViewportClient* ViewportClient)
{
	EndDrawDelegateHandle = ViewportClient->OnEndDraw().AddRaw(this, &FIoStoreOnDemandHudPanel::OnEndDraw);
}

void FIoStoreOnDemandHudPanel::OnViewportCreated()
{
	UGameViewportClient::OnViewportCreated().Remove(ViewportCreatedHandle);

	if (GEngine && GEngine->GameViewport)
	{
		BindToViewport(GEngine->GameViewport);
	}
}

void FIoStoreOnDemandHudPanel::OnEndDraw()
{
	if (!GEngine || !GEngine->GameViewport || !GEngine->GameViewport->Viewport)
	{
		return;
	}

	FCanvas* DebugCanvas = GEngine->GameViewport->Viewport->GetDebugCanvas();
	if (!DebugCanvas || !DrawCanvas)
	{
		return;
	}

	FVector2D ViewportSize;
	GEngine->GameViewport->GetViewportSize(ViewportSize);
	DrawCanvas->Init(int32(ViewportSize.X), int32(ViewportSize.Y), nullptr, DebugCanvas);
	DrawCanvas->Update();
	OnDraw(DrawCanvas);
}
#endif // WITH_EDITOR

void FIoStoreOnDemandHudPanel::OnDraw(UCanvas* Canvas)
{
	if (!GIaxShowDebugHud)
	{
		return;
	}

	IOnDemandIoStore* IoStore = TryGetOnDemandIoStore();
	TArray<FIaxStatLine> Lines;
	if (IoStore == nullptr || !IoStore->GatherOnScreenStatLines(Lines))
	{
		return;
	}

	const float ScaleFactor = float(FMath::Max(GIaxHudScale, 1)) / 100.0f;

	const UFont* Font = GEngine->GetSmallFont();
	const float LineHeight = Font->GetMaxCharHeight() * ScaleFactor;
	const float LineSpacing = 1.0f * ScaleFactor;
	const float Padding = 6.0f * ScaleFactor;
	const float GraphGap = 6.0f * ScaleFactor;
	const float LabelHeight = LineHeight;
	const float LabelGap = 4.0f * ScaleFactor;
	const float GraphHeight = 120.0f * ScaleFactor;
	const float Margin = 30.0f;

	// Canvas->TextSize returns natural (unscaled) dimensions; text renders at ScaleFactor size via TextItem.Scale.
	float MaxTextWidth = 0.0f;
	for (const FIaxStatLine& Line : Lines)
	{
		float TextWidth = 0.0f, TextHeight = 0.0f;
		Canvas->TextSize(Font, Line.Text, TextWidth, TextHeight);
		MaxTextWidth = FMath::Max(MaxTextWidth, TextWidth * ScaleFactor);
	}

	const float TotalTextHeight = float(Lines.Num()) * LineHeight + float(FMath::Max(Lines.Num() - 1, 0)) * LineSpacing;
	const float BoxWidth = MaxTextWidth + Padding * 2.0f;
	const float BarValueRowHeight = GIaxHudShowDataRateValues ? LineHeight + 2.0f * ScaleFactor : 0.0f;
	const float BoxHeight = GIaxHudShowDataRate
		? Padding + TotalTextHeight + GraphGap + LabelHeight + LabelGap + GraphHeight + BarValueRowHeight + Padding
		: Padding + TotalTextHeight + Padding;

	const float ViewW = float(Canvas->SizeX);
	const float ViewH = float(Canvas->SizeY);
	float BoxX, BoxY;
	switch (GIaxHudPos)
	{
		case 0:
			BoxX = (ViewW - BoxWidth) * 0.5f;
			BoxY = (ViewH - BoxHeight) * 0.5f;
			break;
		case 2:
			BoxX = ViewW - BoxWidth - Margin;
			BoxY = Margin;
			break;
		case 3:
			BoxX = Margin;
			BoxY = ViewH - BoxHeight - Margin;
			break;
		case 4:
			BoxX = ViewW - BoxWidth - Margin;
			BoxY = ViewH - BoxHeight - Margin;
			break;
		default: // 1 = top-left
			BoxX = Margin;
			BoxY = Margin;
			break;
	}

	const float DefaultPanelAlpha = 0.82f;
	const float DefaultGraphBackgroundAlpha = 0.9f;
	const float PanelAlpha = float(FMath::Clamp(GIaxHudOpacity, 0, 100)) / 100.0f;

	// Semi-transparent background enclosing text + label + graph
	FCanvasTileItem Background(
		FVector2D(BoxX, BoxY),
		FVector2D(BoxWidth, BoxHeight),
		FLinearColor(0.08f, 0.08f, 0.08f, PanelAlpha));
	Background.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Background);

	// 1px black border
	FCanvasBoxItem Border(FVector2D(BoxX, BoxY), FVector2D(BoxWidth, BoxHeight));
	Border.LineThickness = 1.0f;
	Border.SetColor(FLinearColor::Black);
	Canvas->DrawItem(Border);

	// Draw text lines
	float DrawY = BoxY + Padding;
	for (const FIaxStatLine& Line : Lines)
	{
		const FLinearColor Color = Line.Type == EIaxStatLineType::Error ? FLinearColor::Red : FLinearColor::White;
		FCanvasTextItem TextItem(
			FVector2D(BoxX + Padding, DrawY),
			FText::FromString(Line.Text),
			Font,
			Color);
		TextItem.EnableShadow(FLinearColor::Black);
		TextItem.Scale = FVector2D(ScaleFactor, ScaleFactor);
		Canvas->DrawItem(TextItem);
		DrawY += LineHeight + LineSpacing;
	}

	if (GIaxHudShowDataRate)
	{
		const double Now = FPlatformTime::Seconds();

		if (const IOnDemandIoStore* Store = TryGetOnDemandIoStore())
		{
			Store->GetHttpStats(HttpStats);
		}
		HttpStats.GetRecvKiBps(ThroughputSamples);

		// Peak across the current visible sample window. Recomputed every frame so the scale shrinks once an older high rolls off the buffer.
		PeakThroughputKiBps = 0;
		for (uint32 Sample : ThroughputSamples)
		{
			PeakThroughputKiBps = FMath::Max(PeakThroughputKiBps, Sample);
		}

		// Detect when the IoStore rolls its sample buffer (once per second) and reset
		// LastThroughputPollTime at that exact moment. This keeps Phase tightly synced
		// with the actual data update, minimizing the visual jump on rollover.
		// On rollover we also shift the parallel rate-limit buffer and snapshot the
		// current cap, so one cap sample is recorded per throughput sample.
		if (FMemory::Memcmp(ThroughputSamples, PreviousThroughputSamples, sizeof(ThroughputSamples)) != 0)
		{
			FMemory::Memcpy(PreviousThroughputSamples, ThroughputSamples, sizeof(ThroughputSamples));
			LastThroughputPollTime = Now;

			FMemory::Memmove(&RateLimitSamples[1], &RateLimitSamples[0], sizeof(RateLimitSamples) - sizeof(RateLimitSamples[0]));
			RateLimitSamples[0] = HttpStats.GetRateLimitKiBPerSecond();
		}

		// Phase is elapsed seconds within the current 1-second sample window [0, 1).
		// It offsets every data point continuously to the left each frame, so the graph
		// scrolls smoothly rather than jumping once per second when new samples arrive.
		const float Phase = float(Now - LastThroughputPollTime);

		// Round the peak up to a nicer scale so the Y-axis labels read as round numbers.
		const uint32 NicePeak = RoundUpToNiceScale(PeakThroughputKiBps);

		// Reserve room next to the plot for the Y-axis scale labels at each horizontal line.
		// Width is sized from NicePeak since it produces the widest label text.
		float ScaleLabelReserveWidth = 0.0f;
		float ScaleLabelGap = 0.0f;
		if (GIaxHudShowDataRateValues)
		{
			float TextWidth = 0.0f, TextHeight = 0.0f;
			Canvas->TextSize(Font, FString::Printf(TEXT("%u"), NicePeak), TextWidth, TextHeight);
			ScaleLabelReserveWidth = TextWidth * ScaleFactor;
			ScaleLabelGap = 4.0f * ScaleFactor;
		}

		// Labels sit on the side of the graph closest to the screen edge that the HUD is anchored to (left positions 1 and 3); otherwise they sit on the right.
		const bool bLabelsOnLeft = (GIaxHudPos == 1 || GIaxHudPos == 3);
		const float GraphOriginX = bLabelsOnLeft
			? BoxX + Padding + ScaleLabelReserveWidth + ScaleLabelGap
			: BoxX + Padding;

		const float LabelY = BoxY + Padding + TotalTextHeight + GraphGap;
		const FVector2D GraphOrigin(GraphOriginX, LabelY + LabelHeight + LabelGap);
		const FVector2D GraphSize(BoxWidth - Padding * 2.0f - ScaleLabelGap - ScaleLabelReserveWidth, GraphHeight);

		const int32 CurrentCap = RateLimitSamples[0];
		const FString CapText = CurrentCap > 0
			? FString::Printf(TEXT("%d"), CurrentCap)
			: FString(TEXT("∞"));

		FCanvasTextItem GraphLabel(
			FVector2D(BoxX + Padding, LabelY),
			FText::FromString(FString::Printf(TEXT("Data Throughput: %u / %s KiB/s"), ThroughputSamples[0], *CapText)),
			Font,
			FLinearColor(0.65f, 0.65f, 0.65f, 1.0f));

		GraphLabel.EnableShadow(FLinearColor::Black);
		GraphLabel.Scale = FVector2D(ScaleFactor, ScaleFactor);
		Canvas->DrawItem(GraphLabel);

		FGraphData GraphData;
		FMemory::Memcpy(GraphData.Samples, ThroughputSamples, sizeof(GraphData.Samples));
		FMemory::Memcpy(GraphData.RateLimitSamples, RateLimitSamples, sizeof(GraphData.RateLimitSamples));
		GraphData.PeakValue = NicePeak;
		GraphData.Phase = Phase;
		GraphData.BackgroundAlpha = FMath::Clamp(PanelAlpha * (DefaultGraphBackgroundAlpha / DefaultPanelAlpha), 0.0f, 1.0f);
		GraphData.ChartType = EGraphChartType::Bars;
		DrawGraph(Canvas, GraphOrigin, GraphSize, GraphData);

		if (GIaxHudShowDataRateValues)
		{
			DrawBarValueLabels(Canvas, Font, ScaleFactor, GraphOrigin, GraphSize, ThroughputSamples);

			const double ScaleLabelRightX = bLabelsOnLeft
				? double(BoxX + Padding + ScaleLabelReserveWidth)
				: GraphOrigin.X + GraphSize.X + ScaleLabelGap + ScaleLabelReserveWidth;
			DrawGraphScaleLabels(Canvas, Font, ScaleFactor, GraphOrigin.Y, GraphOrigin.Y + GraphSize.Y, ScaleLabelRightX, NicePeak);
		}
	}
}

} // namespace UE::IoStore
