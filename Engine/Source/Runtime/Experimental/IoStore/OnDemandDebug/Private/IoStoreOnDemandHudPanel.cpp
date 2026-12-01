// Copyright Epic Games, Inc. All Rights Reserved.

#include "IoStoreOnDemandHudPanel.h"

#include "Analytics/EngineStreamingAnalytics.h"
#include "CanvasItem.h"
#include "Containers/ArrayView.h"
#include "Debug/DebugDrawService.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Math/Box2D.h"
#include "Misc/App.h"
#include "Misc/PersistentCVarSettings.h"

namespace UE::IoStore
{

static bool GIaxShowDebugHud = false;
static FAutoConsoleVariableRef CVar_IaxShowDebugHud(
	TEXT("iax.ShowDebugHud"),
	GIaxShowDebugHud,
	TEXT("Show the IAX debug hud."),
	ECVF_Default);

/**
 * DEPRECATED. The legacy cvar that used to drive the old on-screen statistics. It now enables this same debug hud
 * so existing usage keeps working. Prefer iax.ShowDebugHud. When this cvar is what enabled the hud a red warning
 * line is shown, so the cvar can be retired in a couple of weeks.
 */
static bool GIasDisplayOnScreenStatistics = false;
static FAutoConsoleVariableRef CVar_IasDisplayOnScreenStatistics(
	TEXT("ias.DisplayOnScreenStatistics"),
	GIasDisplayOnScreenStatistics,
	TEXT("DEPRECATED. Prefer iax.ShowDebugHud. Enables the IAX debug hud through the legacy cvar."),
	ECVF_Default);

static int32 GIaxHudPos = 2;
static FAutoConsoleVariableRef CVar_IaxHudPos(
	TEXT("iax.HudPos"),
	GIaxHudPos,
	TEXT("Position of the IAX debug hud. 0=centre, 1=top-left, 2=top-right, 3=bottom-left, 4=bottom-right."),
	ECVF_Default);

static int32 GIaxHudOpacityBackground = 75;
static FAutoConsoleVariableRef CVar_IaxHudOpacityBackground(
	TEXT("iax.HudOpacity.Background"),
	GIaxHudOpacityBackground,
	TEXT("Background opacity of the IAX debug hud, 0-100."),
	ECVF_Default);

static int32 GIaxHudOpacityText = 100;
static FAutoConsoleVariableRef CVar_IaxHudOpacityText(
	TEXT("iax.HudOpacity.Text"),
	GIaxHudOpacityText,
	TEXT("Text opacity of the IAX debug hud, 0-100."),
	ECVF_Default);

static int32 GIaxHudHoverOpacityScale = 10;
static FAutoConsoleVariableRef CVar_IaxHudHoverOpacityScale(
	TEXT("iax.HudOpacity.MouseOver"),
	GIaxHudHoverOpacityScale,
	TEXT("Opacity of the whole IAX debug hud as a percentage while the mouse is over it, so it stops obscuring the UI behind it. 100 = normal opacity, 0 = fully hidden."),
	ECVF_Default);

static float GIaxHudFadeTime = 0.25f;
static FAutoConsoleVariableRef CVar_IaxHudFadeTime(
	TEXT("iax.HudFadeTime"),
	GIaxHudFadeTime,
	TEXT("How long (in seconds) the IAX debug hud takes to fade all the way in or out. 0 = no fade."),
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
	TEXT("Show the Y-axis scale value labels on the data rate graph."),
	ECVF_Default);

static bool GIaxHudDataRateSplit = false;
static FAutoConsoleVariableRef CVar_IaxHudDataRateSplit(
	TEXT("iax.HudDataRateSplit"),
	GIaxHudDataRateSplit,
	TEXT("Data rate graph view. 0 (default) = legacy: single-colour bars of all IAX HTTP bytes received each second. ")
	TEXT("1 = split: stacked bars of the IAD (green, bottom) and IAS (blue, top) requests that completed in each second, at their full size; a second with no completions has no bar, and there is no rate cap line."),
	ECVF_Default);

static int32 GIaxHudDataRateSampleCount = 30;
static FAutoConsoleVariableRef CVar_IaxHudDataRateSampleCount(
	TEXT("iax.HudDataRateSampleCount"),
	GIaxHudDataRateSampleCount,
	TEXT("Seconds of history retained in the data rate graph (one sample per second). Older samples are dropped off the back once this is exceeded."),
	ECVF_Default);

static int32 GIaxHudStatDetail = 0;
static FAutoConsoleVariableRef CVar_IaxHudStatDetail(
	TEXT("iax.HudStatDetail"),
	GIaxHudStatDetail,
	TEXT("Detail level of the install cache sections of the IAX debug hud. 0=condensed, 1=extended (every tracked statistic)."),
	ECVF_Default);

static int32 GIaxHudHostGroupDetail = 0;
static FAutoConsoleVariableRef CVar_IaxHudHostGroupDetail(
	TEXT("iax.HudHostGroupDetail"),
	GIaxHudHostGroupDetail,
	TEXT("Detail level of the host group section of the IAX debug hud. 0=condensed (the summary plus any group needing attention), 1=extended (every group). Independent of iax.HudStatDetail."),
	ECVF_Default);

static int32 GIaxHudScale = 80;
static FAutoConsoleVariableRef CVar_IaxHudScale(
	TEXT("iax.HudScale"),
	GIaxHudScale,
	TEXT("Scale of the IAX debug hud as a percentage. 100 = normal size, 50 = half size."),
	ECVF_Default);

#if !UE_BUILD_SHIPPING

/**
 * The hud customization cvars persisted across sessions, managed by the panel's FPersistentCVarSettings. The
 * names double as the keys written to its config section. The top-level iax.ShowDebugHud visibility toggle is
 * deliberately absent, so a debug hud left on does not silently reappear next session.
 */
static const TCHAR* const GHudPersistentCVarNames[] =
{
	TEXT("iax.HudPos"),
	TEXT("iax.HudOpacity.Background"),
	TEXT("iax.HudOpacity.Text"),
	TEXT("iax.HudOpacity.MouseOver"),
	TEXT("iax.HudFadeTime"),
	TEXT("iax.HudShowDataRate"),
	TEXT("iax.HudShowDataRateCap"),
	TEXT("iax.HudShowDataRateValues"),
	TEXT("iax.HudDataRateSplit"),
	TEXT("iax.HudDataRateSampleCount"),
	TEXT("iax.HudStatDetail"),
	TEXT("iax.HudHostGroupDetail"),
	TEXT("iax.HudScale"),
};

#endif // !UE_BUILD_SHIPPING

namespace HudConstants
{

static constexpr int32 NumHorizontalGridLines = 3;

/**
 * The threshold (as a 0-1 percent) that needs to be met before we shrink the width of the panel. Whatever the panel
 * does not give back is dead space on the right edge, because the text is left aligned, so this is kept close to 1.
 * It only needs to be low enough to absorb a digit or two changing in the longest line.
 */
static constexpr float BoxWidthShrinkThreshold = 0.95f;

/** Longest fade step taken from a single draw. Caps how far the fade jumps across a hitch or a breakpoint. */
static constexpr double MaxFadeDeltaTimeSeconds = 0.1;

/**
 * How far past each edge of the panel the cursor still counts as hovering, in natural (unscaled) units. The panel starts
 * fading before the cursor reaches it, so it is already out of the way by the time the cursor arrives.
 */
static constexpr float HoverAreaExpansion = 8.0f;

/** Horizontal gap between the columns of a stat line row, in natural (unscaled) units. */
static constexpr float StatColumnGap = 14.0f;

} // namespace HudConstants

/** Maps a detail level cvar onto EIaxStatDetail. Levels beyond the last one defined fall back to the highest. */
static EIaxStatDetail ToStatDetail(int32 Level)
{
	return Level > 0 ? EIaxStatDetail::Extended : EIaxStatDetail::Condensed;
}

/** Returns Color with its alpha multiplied by OpacityScale. Used to fade the whole HUD uniformly while the mouse is over it. */
static FLinearColor WithScaledAlpha(FLinearColor Color, float OpacityScale)
{
	Color.A *= OpacityScale;
	return Color;
}

/**
 * Draws an axis-aligned line as a translucent tile.
 * FCanvasLineItem cannot be used for faded lines because FBatchedElements::AddLine forces the color's
 * alpha to 1 ("legacy code relies on Color.A being ignored"). Tiles honor alpha, so HUD lines drawn this
 * way fade with the rest of the HUD on hover.
 */
static void DrawTranslucentLine(UCanvas* Canvas, FVector2D Start, FVector2D End, float Thickness, const FLinearColor& Color)
{
	const FVector2D Min(FMath::Min(Start.X, End.X), FMath::Min(Start.Y, End.Y));
	const FVector2D Size(
		FMath::Max(FMath::Abs(End.X - Start.X), Thickness),
		FMath::Max(FMath::Abs(End.Y - Start.Y), Thickness));

	FCanvasTileItem Line(Min, Size, Color);
	Line.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Line);
}

/** Draws a rectangle outline using four translucent line tiles (see DrawTranslucentLine). */
static void DrawTranslucentBox(UCanvas* Canvas, FVector2D Min, FVector2D Size, float Thickness, const FLinearColor& Color)
{
	const FVector2D Max = Min + Size;
	DrawTranslucentLine(Canvas, FVector2D(Min.X, Min.Y), FVector2D(Max.X, Min.Y), Thickness, Color);
	DrawTranslucentLine(Canvas, FVector2D(Min.X, Max.Y), FVector2D(Max.X, Max.Y), Thickness, Color);
	DrawTranslucentLine(Canvas, FVector2D(Min.X, Min.Y), FVector2D(Min.X, Max.Y), Thickness, Color);
	DrawTranslucentLine(Canvas, FVector2D(Max.X, Min.Y), FVector2D(Max.X, Max.Y), Thickness, Color);
}

struct FGraphData
{
	/** Stabilized throughput samples, newest first. Index 0 is drawn at the rightmost slot. */
	TConstArrayView<uint32> Samples;

	/** Rate limit cap for each entry in Samples, kept in lockstep. A non-positive value means uncapped. */
	TConstArrayView<int32> RateLimitSamples;

	/**
	 * Split view: KiB of the IAS / IAD requests that completed in each entry's second, kept in lockstep with Samples. When
	 * set, the bars show these stacked (IAD at the bottom, IAS on top) instead of Samples. Empty draws the legacy bars.
	 */
	TConstArrayView<uint32> IasCompletedKiB;
	TConstArrayView<uint32> IadCompletedKiB;

	/** Streaming "in bad" state of each entry in Samples (0 good, 1 bad, 2 more than 2 mips short), kept in lockstep. Empty draws no strip. */
	TConstArrayView<uint8> BadStates;

	/**
	 * Number of slots the plot is laid out for, independent of how many samples are present. Samples.Num() may be
	 * fewer while the history fills, so the slot geometry stays fixed and the plot fills in from the right edge.
	 */
	int32 MaxSamples = 0;

	uint32 PeakValue = 0;
	float BackgroundAlpha = 0.0f;

	/** Multiplied into every color's alpha so the whole graph fades with the rest of the HUD on hover. */
	float OpacityScale = 1.0f;
};

/**
 * Returns the whole-pixel X of the slot boundary at SlotFromLeft (0 = the plot's left edge, NumSlots = its right edge).
 * Snapping every boundary to a pixel keeps the gaps between bars uniform: the sub-pixel remainder of the slot width is
 * spread evenly across the slots instead of accumulating into ragged 1-2px gaps as the count changes.
 */
static double SnapSlotEdgeX(double GraphLeft, double GraphWidth, int32 NumSlots, int32 SlotFromLeft)
{
	return FMath::RoundToDouble(GraphLeft + double(SlotFromLeft) * GraphWidth / double(NumSlots));
}

// Stacked bar colours match the EVO IAS / IAD telemetry traces (Content Delivery Metrics): IAS blue, IAD green, and the
// telemetry's "time in bad" red for the in-bad strip. Shared by the bars and the legend under the graph.
static const FColor IasBarColor(0x39, 0x87, 0xE5, 217);
static const FColor IadBarColor(0x3F, 0xB9, 0x50, 217);
static const FColor InBadColor(0xB3, 0x3A, 0x3A, 255);
// The single-colour bars of all HTTP traffic (legacy view, the default).
static const FLinearColor TotalBarColor(0.5f, 1.0f, 1.0f, 0.85f);

/** Renders an evenly-spaced bar chart, one bar per sample. Bars sit in fixed slots so each value reads as a discrete time block. Slot boundaries snap to whole pixels (see SnapSlotEdgeX) so the gaps stay uniform at any sample count. */
static void DrawGraphBars(
	UCanvas* Canvas,
	FVector2D Origin,
	FVector2D Size,
	const FGraphData& GraphData)
{
	const int32 NumSamples = GraphData.Samples.Num();
	const int32 NumSlots = FMath::Max(GraphData.MaxSamples, 1);
	const float MaxSample = float(FMath::Max(GraphData.PeakValue, 1u));

	const double BarSlotWidth = Size.X / NumSlots;
	const double BarFillRatio = 0.85;

	// One fixed pixel gap for every bar, so the spacing reads as uniform. With the slot boundaries snapped to whole
	// pixels the bar widths then vary by at most one pixel as the slots absorb the sub-pixel remainder.
	const double BarGap = FMath::Max(1.0, FMath::RoundToDouble(BarSlotWidth * (1.0 - BarFillRatio)));
	const double LeftInset = FMath::FloorToDouble(BarGap * 0.5);
	const double RightInset = BarGap - LeftInset;
	const double Bottom = Origin.Y + Size.Y;

	const FLinearColor BarColor = WithScaledAlpha(TotalBarColor, GraphData.OpacityScale);
	const FLinearColor IasColor = WithScaledAlpha(FLinearColor(IasBarColor), GraphData.OpacityScale);
	const FLinearColor IadColor = WithScaledAlpha(FLinearColor(IadBarColor), GraphData.OpacityScale);
	auto DrawTile = [Canvas](double Left, double Top, double Width, double Height, const FLinearColor& Color)
	{
		FCanvasTileItem Tile(FVector2D(Left, Top), FVector2D(Width, Height), Color);
		Tile.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(Tile);
	};

	for (int32 SampleIndex = 0; SampleIndex < NumSamples; SampleIndex++)
	{
		// Sample[0] is the newest, drawn at the rightmost slot. The history fills in from the right as it grows.
		const int32 SlotFromLeft = NumSlots - 1 - SampleIndex;
		const double SlotLeft = SnapSlotEdgeX(Origin.X, Size.X, NumSlots, SlotFromLeft);
		const double SlotRight = SnapSlotEdgeX(Origin.X, Size.X, NumSlots, SlotFromLeft + 1);

		const double BarLeft = SlotLeft + LeftInset;
		const double BarWidth = FMath::Max(1.0, (SlotRight - RightInset) - BarLeft);
		// Split view: the bar is the IAS + IAD bytes that completed in this second; legacy: all bytes received.
		const bool bSplit = GraphData.IasCompletedKiB.IsValidIndex(SampleIndex) && GraphData.IadCompletedKiB.IsValidIndex(SampleIndex);
		const double IasValue = bSplit ? double(GraphData.IasCompletedKiB[SampleIndex]) : 0.0;
		const double IadValue = bSplit ? double(GraphData.IadCompletedKiB[SampleIndex]) : 0.0;
		const double BarValue = bSplit ? IasValue + IadValue : double(GraphData.Samples[SampleIndex]);
		const double BarHeight = Size.Y * FMath::Min(BarValue / MaxSample, 1.0);
		const double BarTop = Bottom - BarHeight;

		// In bad: a thin red strip just under the graph, in the telemetry's "time in bad" red, solid when more than 2 mips short.
		if (GraphData.BadStates.IsValidIndex(SampleIndex) && GraphData.BadStates[SampleIndex] > 0)
		{
			const uint8 BadAlpha = GraphData.BadStates[SampleIndex] > 1 ? 255 : 153;
			DrawTile(BarLeft, Bottom + 1.0, BarWidth, 3.0, WithScaledAlpha(FLinearColor(FColor(InBadColor.R, InBadColor.G, InBadColor.B, BadAlpha)), GraphData.OpacityScale));
		}

		if (!bSplit)
		{
			DrawTile(BarLeft, BarTop, BarWidth, BarHeight, BarColor);
			continue;
		}

		// Stacked: IAD (green) at the bottom, IAS (blue) on top of it. Nothing completed: no bar.
		if (BarValue <= 0.0)
		{
			continue;
		}
		const double IasHeight = BarHeight * (IasValue / BarValue);
		DrawTile(BarLeft, BarTop, BarWidth, IasHeight, IasColor);
		DrawTile(BarLeft, BarTop + IasHeight, BarWidth, BarHeight - IasHeight, IadColor);
	}
}

/**
 * Renders the HTTP rate limit as a red step line across the graph. The line is drawn across every populated history
 * slot regardless of the throughput sample value, so the cap stays visible even while throughput is zero. Slots with
 * a non-positive cap are uncapped and produce no line; caps larger than PeakValue are clamped to the top of the graph.
 */
static void DrawRateLimitLine(
	UCanvas* Canvas,
	FVector2D Origin,
	FVector2D Size,
	const FGraphData& GraphData)
{
	const int32 NumSamples = GraphData.Samples.Num();
	const int32 NumSlots = FMath::Max(GraphData.MaxSamples, 1);
	const float MaxSample = float(FMath::Max(GraphData.PeakValue, 1u));

	const FLinearColor LineColor = WithScaledAlpha(FLinearColor(1.0f, 0.2f, 0.2f, 0.9f), GraphData.OpacityScale);

	if (NumSamples == 0)
	{
		return;
	}

	// Draw across the whole populated history, independent of the throughput values, so the cap renders even where the sample is zero.
	const int32 MinDataSampleIndex = 0;
	const int32 MaxDataSampleIndex = NumSamples - 1;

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

		// Sample[0] is the newest, drawn at the rightmost slot. Slot edges snap to whole pixels to match the bars.
		const int32 SlotFromLeft = NumSlots - 1 - SampleIndex;
		const double SlotLeft = SnapSlotEdgeX(Origin.X, Size.X, NumSlots, SlotFromLeft);
		const double SlotRight = SnapSlotEdgeX(Origin.X, Size.X, NumSlots, SlotFromLeft + 1);
		const double SegmentY = YForCap(Cap);

		DrawTranslucentLine(Canvas, FVector2D(SlotLeft, SegmentY), FVector2D(SlotRight, SegmentY), 1.0f, LineColor);

		// Vertical connector to the previous (newer, to the right) slot when both are capped and the level changes.
		if (SampleIndex > MinDataSampleIndex)
		{
			const int32 PreviousCap = GraphData.RateLimitSamples[SampleIndex - 1];
			if (PreviousCap > 0)
			{
				const double PreviousY = YForCap(PreviousCap);
				if (!FMath::IsNearlyEqual(SegmentY, PreviousY))
				{
					DrawTranslucentLine(Canvas, FVector2D(SlotRight, SegmentY), FVector2D(SlotRight, PreviousY), 1.0f, LineColor);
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

/** Renders Y-axis scale labels next to the graph's horizontal lines (top edge, the grid lines, bottom edge). Labels are right-aligned to LabelRightX so digit counts line up. PeakValue labels the top line; 0 labels the bottom. */
static void DrawGraphScaleLabels(
	UCanvas* Canvas,
	const UFont* Font,
	float ScaleFactor,
	double GraphTopY,
	double GraphBottomY,
	double LabelRightX,
	uint32 PeakValue,
	float OpacityScale)
{
	const int32 NumLabels = HudConstants::NumHorizontalGridLines + 2;
	const float LineHeight = Font->GetMaxCharHeight() * ScaleFactor;
	const double GraphSpanY = GraphBottomY - GraphTopY;
	const FLinearColor LabelColor = WithScaledAlpha(FLinearColor(0.65f, 0.65f, 0.65f, 1.0f), OpacityScale);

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
		ScaleLabel.EnableShadow(WithScaledAlpha(FLinearColor::Black, OpacityScale));
		ScaleLabel.Scale = FVector2D(ScaleFactor, ScaleFactor);
		Canvas->DrawItem(ScaleLabel);
	}
}

/** Renders the shared graph chrome (background, border, horizontal grid), the bar chart, then the rate limit overlay. */
static void DrawGraph(
	UCanvas* Canvas,
	FVector2D Origin,
	FVector2D Size,
	const FGraphData& GraphData)
{
	const FLinearColor GridColor = WithScaledAlpha(FLinearColor(0.25f, 0.25f, 0.25f, 0.4f), GraphData.OpacityScale);
	const double RightEdge = Origin.X + Size.X;

	// Darker background rect to frame the plot area
	{
		FCanvasTileItem GraphBg(Origin, FVector2D(Size.X, Size.Y), FLinearColor(0.03f, 0.05f, 0.05f, GraphData.BackgroundAlpha));
		GraphBg.BlendMode = SE_BLEND_Translucent;
		Canvas->DrawItem(GraphBg);
	}

	// 1px border around the plot area in the grid color
	DrawTranslucentBox(Canvas, Origin, FVector2D(Size.X, Size.Y), 1.0f, GridColor);

	// Horizontal grid: evenly-spaced lines dividing the graph into equal vertical bands.
	for (int32 GridIndex = 1; GridIndex <= HudConstants::NumHorizontalGridLines; GridIndex++)
	{
		const double GridY = Origin.Y + Size.Y * (GridIndex / double(HudConstants::NumHorizontalGridLines + 1));
		DrawTranslucentLine(Canvas, FVector2D(Origin.X, GridY), FVector2D(RightEdge, GridY), 1.0f, GridColor);
	}

	DrawGraphBars(Canvas, Origin, Size, GraphData);

	// The cap limits the bytes received, so it goes on the legacy bars only: split-view bars are the full sizes of the
	// requests that completed in each second and can rise above it.
	const bool bSplitView = !GraphData.IasCompletedKiB.IsEmpty() || !GraphData.IadCompletedKiB.IsEmpty();
	if (GIaxHudShowDataRateCap && !bSplitView)
	{
		DrawRateLimitLine(Canvas, Origin, Size, GraphData);
	}
}

/** Assembles the FGraphData handed to DrawGraph from the retained history views and this frame's derived values. */
static FGraphData BuildDataRateGraphData(
	TConstArrayView<uint32> Samples,
	TConstArrayView<int32> RateLimitSamples,
	TConstArrayView<uint32> IasCompletedKiB,
	TConstArrayView<uint32> IadCompletedKiB,
	TConstArrayView<uint8> BadStates,
	int32 MaxSamples,
	uint32 PeakValue,
	float BackgroundAlpha,
	float OpacityScale)
{
	FGraphData GraphData;
	GraphData.Samples = Samples;
	GraphData.RateLimitSamples = RateLimitSamples;
	GraphData.IasCompletedKiB = IasCompletedKiB;
	GraphData.IadCompletedKiB = IadCompletedKiB;
	GraphData.BadStates = BadStates;
	GraphData.MaxSamples = MaxSamples;
	GraphData.PeakValue = PeakValue;
	GraphData.BackgroundAlpha = BackgroundAlpha;
	GraphData.OpacityScale = OpacityScale;
	return GraphData;
}

/** Resolves the top-left corner of the HUD box from the anchor position (iax.HudPos) and the view and box dimensions. */
static FVector2D ResolveHudBoxPosition(int32 AnchorPos, float ViewWidth, float ViewHeight, float BoxWidth, float BoxHeight, float Margin)
{
	switch (AnchorPos)
	{
		case 0: // centre
			return FVector2D((ViewWidth - BoxWidth) * 0.5f, (ViewHeight - BoxHeight) * 0.5f);
		case 2: // top-right
			return FVector2D(ViewWidth - BoxWidth - Margin, Margin);
		case 3: // bottom-left
			return FVector2D(Margin, ViewHeight - BoxHeight - Margin);
		case 4: // bottom-right
			return FVector2D(ViewWidth - BoxWidth - Margin, ViewHeight - BoxHeight - Margin);
		default: // 1 = top-left
			return FVector2D(Margin, Margin);
	}
}

/**
 * Eases CurrentFade towards the TargetFade at the constant rate iax.HudFadeTime asks for, so a full fade from invisible to
 * fully opaque takes that many seconds no matter where it starts from.
 */
static float StepHudFade(float CurrentFade, float TargetFade, float DeltaTime)
{
	const float FadeTime = FMath::Max(GIaxHudFadeTime, 0.0f);
	if (FadeTime <= 0.0f)
	{
		return TargetFade;
	}

	return FMath::FInterpConstantTo(CurrentFade, TargetFade, DeltaTime, 1.0f / FadeTime);
}

/**
 * Returns whether a mouse cursor is actually drawn on screen as the mouse should only affect the debug HUD
 * if it can be seen.
 */
static bool IsMouseCursorVisible(const UGameViewportClient* GameViewport, const APlayerController* PlayerController)
{
	const APlayerController* CursorOwner = PlayerController;
	if (CursorOwner == nullptr && GameViewport->GetGameInstance() != nullptr)
	{
		CursorOwner = GameViewport->GetGameInstance()->GetFirstLocalPlayerController();
	}

	// With no player controller nothing is hiding the cursor, e.g. an editor viewport, so it is on screen.
	return CursorOwner == nullptr || CursorOwner->ShouldShowMouseCursor();
}

/** Returns whether the cursor is both visible and currently hovering over the debug panel. */
static bool IsMouseOverHud(const APlayerController* PlayerController, FVector2D BoxPosition, FVector2D BoxSize, float DPIScale)
{
	if (GEngine == nullptr || !FApp::HasFocus())
	{
		return false;
	}

	const UGameViewportClient* GameViewport = GEngine->GameViewport;
	if (GameViewport == nullptr)
	{
		return false;
	}

	if (!IsMouseCursorVisible(GameViewport, PlayerController))
	{
		return false;
	}

	FVector2D MousePosition;
	if (!GameViewport->GetMousePosition(MousePosition))
	{
		return false;
	}

	MousePosition /= DPIScale;

	return FBox2D(BoxPosition, BoxPosition + BoxSize).ExpandBy(HudConstants::HoverAreaExpansion).IsInsideOrOn(MousePosition);
}

/** Natural (unscaled) width of Text in Font. */
static float MeasureTextWidth(UCanvas* Canvas, const UFont* Font, const FString& Text)
{
	float TextWidth = 0.0f;
	float TextHeight = 0.0f;
	Canvas->TextSize(Font, Text, TextWidth, TextHeight);
	return TextWidth;
}

/** The natural (unscaled) column widths shared by one run of consecutive rows. */
struct FStatColumnRun
{
	int32 FirstLine = INDEX_NONE;
	int32 NumLines = 0;
	TArray<float> ColumnWidths;
};

/** Finds each run of consecutive table rows in Lines and measures the widths the rows of that run share. */
static void BuildStatColumnRuns(UCanvas* Canvas, const UFont* Font, TConstArrayView<FIaxStatLine> Lines, TArray<FStatColumnRun>& OutRuns)
{
	for (int32 LineIndex = 0; LineIndex < Lines.Num(); ++LineIndex)
	{
		if (!Lines[LineIndex].HasMultipleEntries())
		{
			continue;
		}

		FStatColumnRun& Run = OutRuns.AddDefaulted_GetRef();
		Run.FirstLine = LineIndex;

		for (; LineIndex < Lines.Num() && Lines[LineIndex].HasMultipleEntries(); ++LineIndex)
		{
			const FIaxStatLine::FCells& Cells = Lines[LineIndex].Cells;
			if (Run.ColumnWidths.Num() < Cells.Num())
			{
				Run.ColumnWidths.SetNumZeroed(Cells.Num());
			}

			for (int32 ColumnIndex = 0; ColumnIndex < Cells.Num(); ++ColumnIndex)
			{
				Run.ColumnWidths[ColumnIndex] = FMath::Max(Run.ColumnWidths[ColumnIndex], MeasureTextWidth(Canvas, Font, Cells[ColumnIndex]));
			}

			++Run.NumLines;
		}

		// Step back onto the line that ended the run so the outer loop steps past it exactly once.
		--LineIndex;
	}
}

/** Natural (unscaled) width of a full row of Run, gaps included. */
static float GetStatColumnRunWidth(const FStatColumnRun& Run)
{
	float Width = 0.0f;
	for (float ColumnWidth : Run.ColumnWidths)
	{
		Width += ColumnWidth;
	}

	return Width + HudConstants::StatColumnGap * float(FMath::Max(Run.ColumnWidths.Num() - 1, 0));
}

/** Color of a stat line before the hud opacity scale is applied. */
static FLinearColor GetStatLineColor(EIaxStatLineType Type)
{
	switch (Type)
	{
	case EIaxStatLineType::Error:
		return FLinearColor::Red;

	case EIaxStatLineType::Warning:
		return FLinearColor(1.0f, 0.75f, 0.18f, 1.0f);

	default:
		return FLinearColor::White;
	}
}

/** Draws hud text with the shadow and scale settings shared by every line. */
static void DrawStatText(UCanvas* Canvas, const UFont* Font, const FString& Text, FVector2D Position, float ScaleFactor, const FLinearColor& Color)
{
	FCanvasTextItem TextItem(Position, FText::FromString(Text), Font, Color);
	TextItem.EnableShadow(FLinearColor(0.0f, 0.0f, 0.0f, Color.A));
	TextItem.Scale = FVector2D(ScaleFactor, ScaleFactor);
	Canvas->DrawItem(TextItem);
}

/** Draws one graph legend entry at Position (top left of the text line): a colour swatch, then Label. Returns the X where the next entry starts. */
static float DrawLegendEntry(
	UCanvas* Canvas,
	const UFont* Font,
	FVector2D Position,
	float LineHeight,
	float ScaleFactor,
	const FLinearColor& SwatchColor,
	const FString& Label,
	const FLinearColor& TextColor)
{
	const float SwatchSize = FMath::Max(FMath::RoundToFloat(LineHeight * 0.6f), 1.0f);
	const float SwatchTop = float(Position.Y) + FMath::RoundToFloat((LineHeight - SwatchSize) * 0.5f);
	FCanvasTileItem Swatch(FVector2D(Position.X, SwatchTop), FVector2D(SwatchSize, SwatchSize), SwatchColor);
	Swatch.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Swatch);

	const float TextX = float(Position.X) + SwatchSize + 4.0f * ScaleFactor;
	DrawStatText(Canvas, Font, Label, FVector2D(TextX, Position.Y), ScaleFactor, TextColor);
	return TextX + MeasureTextWidth(Canvas, Font, Label) * ScaleFactor + 12.0f * ScaleFactor;
}

/** Draws the gathered IAX stat lines top-to-bottom from TopLeft, fading each by OpacityScale. */
static void DrawStatLines(
	UCanvas* Canvas,
	const UFont* Font,
	TConstArrayView<FIaxStatLine> Lines,
	TConstArrayView<FStatColumnRun> ColumnRuns,
	FVector2D TopLeft,
	float ScaleFactor,
	float LineHeight,
	float LineSpacing,
	float OpacityScale)
{
	float DrawY = float(TopLeft.Y);
	int32 RunIndex = 0;

	for (int32 LineIndex = 0; LineIndex < Lines.Num(); ++LineIndex)
	{
		// Runs are built in line order and are always separated by at least one plain line, so advancing by at
		// most one run per line keeps this in step with them.
		if (RunIndex < ColumnRuns.Num() && LineIndex >= ColumnRuns[RunIndex].FirstLine + ColumnRuns[RunIndex].NumLines)
		{
			++RunIndex;
		}

		const FIaxStatLine& Line = Lines[LineIndex];
		const FLinearColor Color = WithScaledAlpha(GetStatLineColor(Line.Type), OpacityScale);

		if (Line.HasMultipleEntries() && RunIndex < ColumnRuns.Num())
		{
			const FStatColumnRun& Run = ColumnRuns[RunIndex];
			float DrawX = float(TopLeft.X);

			for (int32 ColumnIndex = 0; ColumnIndex < Line.Cells.Num(); ++ColumnIndex)
			{
				DrawStatText(Canvas, Font, Line.Cells[ColumnIndex], FVector2D(DrawX, DrawY), ScaleFactor, Color);
				DrawX += (Run.ColumnWidths[ColumnIndex] + HudConstants::StatColumnGap) * ScaleFactor;
			}
		}
		else if (!Line.Cells.IsEmpty())
		{
			DrawStatText(Canvas, Font, Line.Cells[0], FVector2D(TopLeft.X, DrawY), ScaleFactor, Color);
		}

		DrawY += LineHeight + LineSpacing;
	}
}

FIoStoreOnDemandHudPanel::FIoStoreOnDemandHudPanel()
{
#if !UE_BUILD_SHIPPING
	HudSettings = MakeUnique<UE::FPersistentCVarSettings>(
		TEXT("IoStoreOnDemand.DebugHud"),
		GHudPersistentCVarNames,
		TEXT("iax.HudResetSettings"),
		TEXT("Clear the saved IAX debug hud settings and restore the built-in defaults."));
#endif // !UE_BUILD_SHIPPING

	// Render through the debug draw service. The service invokes the callback during the viewport
	// draw, when the viewport debug canvas is valid, so there is no viewport binding to miss and no
	// transient canvas to query at the wrong time.
	//
	// The callback only fires for views whose show flag is set. The game build uses the "Game" flag,
	// which is always accessible and set on game and PIE views. The editor build uses "Editor" so the
	// HUD still draws in editor viewports.
#if WITH_EDITOR
	const TCHAR* ShowFlagName = TEXT("Editor");
#else
	const TCHAR* ShowFlagName = TEXT("Game");
#endif // WITH_EDITOR

	DebugDrawDelegateHandle = UDebugDrawService::Register(
		ShowFlagName, FDebugDrawDelegate::CreateRaw(this, &FIoStoreOnDemandHudPanel::OnDraw));
}

FIoStoreOnDemandHudPanel::~FIoStoreOnDemandHudPanel()
{
	UDebugDrawService::Unregister(DebugDrawDelegateHandle);
}

bool FIoStoreOnDemandHudPanel::FFade::IsVisible() const
{
	return VisibilityScale > 0.0f;
}

void FIoStoreOnDemandHudPanel::FFade::Reset()
{
	VisibilityScale = 0.0f;
	HoverScale = 1.0f;
	LastDrawTimeSeconds = 0.0;
}

float FIoStoreOnDemandHudPanel::FFade::Update(bool bWantsVisible, float TargetHoverScale)
{
	const double DrawTimeSeconds = FPlatformTime::Seconds();

	// The first draw after a reset has no previous timestamp to measure against, so the fade starts from a standstill.
	const float DeltaTime = LastDrawTimeSeconds > 0.0
		? float(FMath::Clamp(DrawTimeSeconds - LastDrawTimeSeconds, 0.0, HudConstants::MaxFadeDeltaTimeSeconds))
		: 0.0f;
	LastDrawTimeSeconds = DrawTimeSeconds;

	VisibilityScale = StepHudFade(VisibilityScale, bWantsVisible ? 1.0f : 0.0f, DeltaTime);
	HoverScale = StepHudFade(HoverScale, TargetHoverScale, DeltaTime);

	return VisibilityScale * HoverScale;
}

FIoStoreOnDemandHudPanel::FThroughputReadout FIoStoreOnDemandHudPanel::UpdateThroughputHistory()
{
	FOnDemandHttpStats HttpStats;
	uint64 IasBytes = 0, IadBytes = 0;
	if (const IOnDemandIoStore* Store = TryGetOnDemandIoStore())
	{
		Store->GetHttpStats(HttpStats);
		Store->GetHttpDownloadedBytes(IasBytes, IadBytes);
	}

	// Streaming time-in-bad totals summed over every slot (textures, static and skeletal meshes): any slot in bad counts.
	double TimeInBad = 0.0, TimeInBad2Mip = 0.0;
	for (int32 Slot = 0; Slot < int32(UE::Analytics::Streaming::EStreamingQualitySlot::Num); ++Slot)
	{
		const UE::Analytics::Streaming::FStreamingQualityMetrics Metrics = UE::Analytics::Streaming::GetStreamingQualityStats(UE::Analytics::Streaming::EStreamingQualitySlot(Slot)).Metrics;
		TimeInBad += Metrics.TimeInBadSec;
		TimeInBad2Mip += Metrics.TimeInBadWithin2MipSec;
	}

	uint32 ThroughputSamples[FOnDemandHttpStats::SAMPLE_COUNT] = {};
	HttpStats.GetRecvKiBps(ThroughputSamples);

	const int32 MaxSamples = FMath::Max(GIaxHudDataRateSampleCount, 1);
	const int32 CurrentCapKiBps = HttpStats.GetRateLimitKiBPerSecond();

	// The marker counts one-second buckets on the loop clock and advances even while idle, so its delta since the last
	// poll is exactly how many buckets to push - no timer needed here. Idle buckets read back as zero throughput.
	const uint32 Marker = HttpStats.GetRecvSampleMarker();
	if (!bHasThroughputBaseline)
	{
		// Seed the marker without pushing, so buckets that predate the hud opening are not treated as a catch-up burst.
		LastRecvSampleMarker = Marker;
		LastIasBytes = IasBytes;
		LastIadBytes = IadBytes;
		LastTimeInBad = TimeInBad;
		LastTimeInBad2Mip = TimeInBad2Mip;
		bHasThroughputBaseline = true;
	}

	const uint32 Delta = Marker - LastRecvSampleMarker;
	LastRecvSampleMarker = Marker;

	if (Delta > 0)
	{
		// Index 0 is the still-settling live second, so only SAMPLE_COUNT - 1 settled values can be recovered. Buckets
		// beyond that scrolled out of the ring and are pushed as zero. No point pushing more than the graph displays.
		const uint32 RecoverableCount = FOnDemandHttpStats::SAMPLE_COUNT - 1;
		const uint32 InsertCount = FMath::Min(Delta, uint32(MaxSamples));

		// Split view (iax.HudDataRateSplit): the IAS / IAD bytes of the requests that completed since the last push, at
		// their full size. They count when a request completes, so they go on the newest bucket only; nothing completed
		// is zero. After a stats reset the counter restarted from zero, so its whole value is new.
		const uint64 IasDelta = IasBytes >= LastIasBytes ? IasBytes - LastIasBytes : IasBytes;
		const uint64 IadDelta = IadBytes >= LastIadBytes ? IadBytes - LastIadBytes : IadBytes;
		LastIasBytes = IasBytes;
		LastIadBytes = IadBytes;
		const uint32 IasCompleted = uint32(FMath::Min<uint64>(IasDelta >> 10, MAX_uint32));
		const uint32 IadCompleted = uint32(FMath::Min<uint64>(IadDelta >> 10, MAX_uint32));

		// In bad when any streaming slot's time in bad grew since the last push (as the EVO telemetry reads the
		// TimeToStable totals); more than 2 mips short when the Within2Mip total grew too. A reset restarts from zero.
		const double BadDelta = TimeInBad >= LastTimeInBad ? TimeInBad - LastTimeInBad : TimeInBad;
		const double Bad2MipDelta = TimeInBad2Mip >= LastTimeInBad2Mip ? TimeInBad2Mip - LastTimeInBad2Mip : TimeInBad2Mip;
		LastTimeInBad = TimeInBad;
		LastTimeInBad2Mip = TimeInBad2Mip;
		const uint8 BadState = BadDelta > 0.0 ? (Bad2MipDelta > 0.0 ? 2 : 1) : 0;

		// Insert oldest first so the newest bucket ends up at the front. Offset doubles as the snapshot index.
		for (uint32 Offset = InsertCount; Offset > 0; --Offset)
		{
			const uint32 SampleValue = (Offset <= RecoverableCount) ? ThroughputSamples[Offset] : 0;
			ThroughputHistory.Insert(SampleValue, 0);
			RateLimitHistory.Insert(CurrentCapKiBps, 0);
			IasCompletedHistory.Insert(Offset == 1 ? IasCompleted : 0u, 0);
			IadCompletedHistory.Insert(Offset == 1 ? IadCompleted : 0u, 0);
			BadHistory.Insert(BadState, 0);
		}

		if (Delta > RecoverableCount)
		{
			UE_LOGF(LogIas, Warning,
				"IAX debug hud sampled too late. %u buckets elapsed since the last poll but only %u are still in the ring. %u bucket(s) could not be recovered.",
				Delta, RecoverableCount, Delta - RecoverableCount);
		}
	}

	// Enforce the history cap. Trimming on read also handles iax.HudDataRateSampleCount shrinking at runtime.
	if (ThroughputHistory.Num() > MaxSamples)
	{
		ThroughputHistory.SetNum(MaxSamples);
		RateLimitHistory.SetNum(MaxSamples);
		IasCompletedHistory.SetNum(MaxSamples);
		IadCompletedHistory.SetNum(MaxSamples);
		BadHistory.SetNum(MaxSamples);
	}

	// Peak across the retained history. Recomputed every frame so the scale shrinks once an older high rolls off.
	// The scale follows what the bars show: bytes received (legacy) or IAS + IAD completed (split view).
	uint32 PeakThroughputKiBps = 0;
	if (GIaxHudDataRateSplit)
	{
		for (int32 Index = 0; Index < IasCompletedHistory.Num() && Index < IadCompletedHistory.Num(); ++Index)
		{
			const uint64 Completed = uint64(IasCompletedHistory[Index]) + uint64(IadCompletedHistory[Index]);
			PeakThroughputKiBps = FMath::Max(PeakThroughputKiBps, uint32(FMath::Min<uint64>(Completed, MAX_uint32)));
		}
	}
	else
	{
		for (uint32 Sample : ThroughputHistory)
		{
			PeakThroughputKiBps = FMath::Max(PeakThroughputKiBps, Sample);
		}
	}

	FOnDemandHttpActiveStats Active;
	HttpStats.GetActiveStats(Active);

	if (Active.PeriodCount != LastActivePeriodCount && Active.LastPeriodMs > 0)
	{
		const uint32 PeriodKiBps = uint32((uint64(Active.LastPeriodKiB) * 1000) / Active.LastPeriodMs);
		PeakActiveThroughputKiBps = FMath::Max(PeakActiveThroughputKiBps, PeriodKiBps);
	}

	LastActivePeriodCount = Active.PeriodCount;

	FThroughputReadout Readout;
	Readout.CurrentThroughputKiBps = ThroughputSamples[0];
	Readout.CurrentCapKiBps = CurrentCapKiBps;
	Readout.AverageThroughputKiBps = Active.ActiveMs > 0 ? uint32((uint64(HttpStats.GetTotalRecvKiB()) * 1000) / Active.ActiveMs) : 0;
	Readout.PeakThroughputKiBps = PeakActiveThroughputKiBps;

	// Round the peak up to a nicer scale so the Y-axis labels read as round numbers.
	Readout.NicePeak = RoundUpToNiceScale(PeakThroughputKiBps);
	Readout.MaxSamples = MaxSamples;
	return Readout;
}

void FIoStoreOnDemandHudPanel::OnDraw(UCanvas* Canvas, APlayerController* PlayerController)
{
	const bool bShowFromLegacyCVar = GIasDisplayOnScreenStatistics;
	const bool bWantsVisible = GIaxShowDebugHud || bShowFromLegacyCVar;

	// Drawing continues after the hud is switched off until it has finished fading out.
	if (!bWantsVisible && !Fade.IsVisible())
	{
		Fade.Reset();
		return;
	}

	FIaxStatLineOptions StatLineOptions;
	StatLineOptions.InstallCacheDetail = ToStatDetail(GIaxHudStatDetail);
	StatLineOptions.HostGroupDetail = ToStatDetail(GIaxHudHostGroupDetail);

	IOnDemandIoStore* IoStore = TryGetOnDemandIoStore();
	TArray<FIaxStatLine> Lines;
	if (IoStore == nullptr || !IoStore->GatherOnScreenStatLines(Lines, StatLineOptions))
	{
		// There is nothing to fade out, so drop the fade rather than resuming a stale one once the stats come back.
		Fade.Reset();
		return;
	}

	// The legacy ias.DisplayOnScreenStatistics cvar now drives this same hud. Warn so the cvar can be retired.
	if (bShowFromLegacyCVar)
	{
		Lines.EmplaceAt(0, TEXT("ias.DisplayOnScreenStatistics is deprecated. Use iax.ShowDebugHud instead."), EIaxStatLineType::Error);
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
	TArray<FStatColumnRun> ColumnRuns;
	BuildStatColumnRuns(Canvas, Font, Lines, ColumnRuns);

	float MaxTextWidth = 0.0f;
	for (const FIaxStatLine& Line : Lines)
	{
		if (!Line.HasMultipleEntries() && !Line.Cells.IsEmpty())
		{
			MaxTextWidth = FMath::Max(MaxTextWidth, MeasureTextWidth(Canvas, Font, Line.Cells[0]) * ScaleFactor);
		}
	}

	for (const FStatColumnRun& Run : ColumnRuns)
	{
		MaxTextWidth = FMath::Max(MaxTextWidth, GetStatColumnRunWidth(Run) * ScaleFactor);
	}

	const float TotalTextHeight = float(Lines.Num()) * LineHeight + float(FMath::Max(Lines.Num() - 1, 0)) * LineSpacing;

	// Grow to fit new content immediately, but only shrink once it is meaningfully narrower.
	const float DesiredBoxWidth = MaxTextWidth + Padding * 2.0f;
	if (DesiredBoxWidth > StableBoxWidth || DesiredBoxWidth < StableBoxWidth * HudConstants::BoxWidthShrinkThreshold)
	{
		StableBoxWidth = DesiredBoxWidth;
	}
	const float BoxWidth = StableBoxWidth;

	// The legend under the graph names the bar colours (and the in-bad strip) of whichever view is drawn.
	// The gap leaves room for the 1 + 3 px in-bad strip drawn just under the graph.
	const bool bShowLegend = GIaxHudShowDataRate;
	const float LegendGap = FMath::Max(6.0f * ScaleFactor, 6.0f);
	const float LegendHeight = bShowLegend ? LegendGap + LineHeight : 0.0f;

	const float BoxHeight = GIaxHudShowDataRate
		? Padding + TotalTextHeight + GraphGap + LabelHeight + LabelGap + GraphHeight + LegendHeight + Padding
		: Padding + TotalTextHeight + Padding;

	const float ViewW = float(Canvas->ClipX);
	const float ViewH = float(Canvas->ClipY);
	const FVector2D BoxPosition = ResolveHudBoxPosition(GIaxHudPos, ViewW, ViewH, BoxWidth, BoxHeight, Margin);
	const float BoxX = float(BoxPosition.X);
	const float BoxY = float(BoxPosition.Y);

	// Fade the whole HUD out while the cursor is over it, so it stops obscuring the UI behind it.
	const bool bMouseOverHud = IsMouseOverHud(PlayerController, BoxPosition, FVector2D(BoxWidth, BoxHeight), Canvas->GetDPIScale());
	const float TargetHoverScale = bMouseOverHud
		? float(FMath::Clamp(GIaxHudHoverOpacityScale, 0, 100)) / 100.0f
		: 1.0f;

	// The combined fade multiplies every element's alpha (background, border, text, graph) below.
	const float HudOpacityScale = Fade.Update(bWantsVisible, TargetHoverScale);

	const float DefaultPanelAlpha = 0.82f;
	const float DefaultGraphBackgroundAlpha = 0.9f;
	const float PanelAlpha = float(FMath::Clamp(GIaxHudOpacityBackground, 0, 100)) / 100.0f;

	// Text opacity is independent of the background opacity, but still fades with the rest of the HUD on hover.
	const float TextScale = HudOpacityScale * float(FMath::Clamp(GIaxHudOpacityText, 0, 100)) / 100.0f;

	// Semi-transparent background enclosing text + label + graph
	FCanvasTileItem Background(
		FVector2D(BoxX, BoxY),
		FVector2D(BoxWidth, BoxHeight),
		WithScaledAlpha(FLinearColor(0.08f, 0.08f, 0.08f, PanelAlpha), HudOpacityScale));
	Background.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Background);

	// 1px black border
	DrawTranslucentBox(Canvas, FVector2D(BoxX, BoxY), FVector2D(BoxWidth, BoxHeight), 1.0f, WithScaledAlpha(FLinearColor::Black, HudOpacityScale));

	// Draw text lines
	DrawStatLines(Canvas, Font, Lines, ColumnRuns, FVector2D(BoxX + Padding, BoxY + Padding), ScaleFactor, LineHeight, LineSpacing, TextScale);

	if (GIaxHudShowDataRate)
	{
		const FThroughputReadout Readout = UpdateThroughputHistory();

		// Reserve room next to the plot for the Y-axis scale labels at each horizontal line.
		// Width is sized from NicePeak since it produces the widest label text.
		float ScaleLabelReserveWidth = 0.0f;
		float ScaleLabelGap = 0.0f;
		if (GIaxHudShowDataRateValues)
		{
			float TextWidth = 0.0f, TextHeight = 0.0f;
			Canvas->TextSize(Font, FString::Printf(TEXT("%u"), Readout.NicePeak), TextWidth, TextHeight);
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

		const FString CapText = Readout.CurrentCapKiBps > 0
			? FString::Printf(TEXT("%d"), Readout.CurrentCapKiBps)
			: FString(TEXT("∞"));

		FCanvasTextItem GraphLabel(
			FVector2D(BoxX + Padding, LabelY),
			FText::FromString(FString::Printf(TEXT("Data Throughput: %u / %s KiB/s | Avg: %u KiB/s | Peak: %u KiB/s"),
				Readout.CurrentThroughputKiBps, *CapText, Readout.AverageThroughputKiBps, Readout.PeakThroughputKiBps)),
			Font,
			WithScaledAlpha(FLinearColor(0.65f, 0.65f, 0.65f, 1.0f), TextScale));

		GraphLabel.EnableShadow(WithScaledAlpha(FLinearColor::Black, TextScale));
		GraphLabel.Scale = FVector2D(ScaleFactor, ScaleFactor);
		Canvas->DrawItem(GraphLabel);

		const float GraphBackgroundAlpha = FMath::Clamp(PanelAlpha * (DefaultGraphBackgroundAlpha / DefaultPanelAlpha), 0.0f, 1.0f) * HudOpacityScale;
		const FGraphData GraphData = BuildDataRateGraphData(
			ThroughputHistory, RateLimitHistory,
			GIaxHudDataRateSplit ? TConstArrayView<uint32>(IasCompletedHistory) : TConstArrayView<uint32>(),
			GIaxHudDataRateSplit ? TConstArrayView<uint32>(IadCompletedHistory) : TConstArrayView<uint32>(),
			TConstArrayView<uint8>(BadHistory), Readout.MaxSamples, Readout.NicePeak, GraphBackgroundAlpha, HudOpacityScale);
		DrawGraph(Canvas, GraphOrigin, GraphSize, GraphData);

		if (GIaxHudShowDataRateValues)
		{
			const double ScaleLabelRightX = bLabelsOnLeft
				? double(BoxX + Padding + ScaleLabelReserveWidth)
				: GraphOrigin.X + GraphSize.X + ScaleLabelGap + ScaleLabelReserveWidth;
			DrawGraphScaleLabels(Canvas, Font, ScaleFactor, GraphOrigin.Y, GraphOrigin.Y + GraphSize.Y, ScaleLabelRightX, Readout.NicePeak, TextScale);
		}

		if (bShowLegend)
		{
			const FLinearColor LegendTextColor = WithScaledAlpha(FLinearColor(0.65f, 0.65f, 0.65f, 1.0f), TextScale);
			FVector2D LegendPos(GraphOrigin.X, GraphOrigin.Y + GraphSize.Y + LegendGap);
			if (GIaxHudDataRateSplit)
			{
				LegendPos.X = DrawLegendEntry(Canvas, Font, LegendPos, LineHeight, ScaleFactor, WithScaledAlpha(FLinearColor(IasBarColor), HudOpacityScale), TEXT("IAS completed"), LegendTextColor);
				LegendPos.X = DrawLegendEntry(Canvas, Font, LegendPos, LineHeight, ScaleFactor, WithScaledAlpha(FLinearColor(IadBarColor), HudOpacityScale), TEXT("IAD completed"), LegendTextColor);
			}
			else
			{
				LegendPos.X = DrawLegendEntry(Canvas, Font, LegendPos, LineHeight, ScaleFactor, WithScaledAlpha(TotalBarColor, HudOpacityScale), TEXT("IAX received"), LegendTextColor);
			}

			// The in-bad strip needs the streaming quality sampler: show its entry while the sampler is on, or while strips
			// recorded before it was turned off are still in the history.
			static const IConsoleVariable* StreamingAnalyticsEnabled = IConsoleManager::Get().FindConsoleVariable(TEXT("Analytics.Streaming.Enabled"));
			const bool bSamplerOn = StreamingAnalyticsEnabled && StreamingAnalyticsEnabled->GetInt() != 0;
			if (bSamplerOn || BadHistory.ContainsByPredicate([](uint8 State) { return State > 0; }))
			{
				DrawLegendEntry(Canvas, Font, LegendPos, LineHeight, ScaleFactor, WithScaledAlpha(FLinearColor(InBadColor), HudOpacityScale), TEXT("In bad"), LegendTextColor);
			}
		}
	}
}

} // namespace UE::IoStore
