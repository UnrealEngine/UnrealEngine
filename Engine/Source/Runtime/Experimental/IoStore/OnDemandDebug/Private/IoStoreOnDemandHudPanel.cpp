// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

static bool GIaxHudShowCacheLayout = false;
static FAutoConsoleVariableRef CVar_IaxHudShowCacheLayout(
	TEXT("iax.HudShowCacheLayout"),
	GIaxHudShowCacheLayout,
	TEXT("Show bars of the IAS streaming cache ring buffer and the IAD install cache blocks in the IAX debug hud."),
	ECVF_Default);

static bool GIaxShowCacheBars = false;
static FAutoConsoleVariableRef CVar_IaxShowCacheBars(
	TEXT("iax.ShowCacheBars"),
	GIaxShowCacheBars,
	TEXT("Show the IAS and IAD cache bars along the bottom of the screen, with or without the IAX debug hud. While it is on, the hud leaves out its own cache bars."),
	ECVF_Default);

static float GIaxHudCacheLayoutInterval = 0.5f;
static FAutoConsoleVariableRef CVar_IaxHudCacheLayoutInterval(
	TEXT("iax.HudCacheLayoutInterval"),
	GIaxHudCacheLayoutInterval,
	TEXT("Seconds between samples of the cache layout shown by iax.HudShowCacheLayout. Each sample walks every cache entry."),
	ECVF_Default);

#if !UE_BUILD_SHIPPING

/**
 * The hud customization cvars persisted across sessions, managed by the panel's FPersistentCVarSettings. The
 * names double as the keys written to its config section. The top-level iax.ShowDebugHud and iax.ShowCacheBars
 * visibility toggles are deliberately absent, so a debug hud left on does not silently reappear next session.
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
	TEXT("iax.HudShowCacheLayout"),
	TEXT("iax.HudCacheLayoutInterval"),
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

/** Hud box background opacity that DefaultGraphBackgroundAlpha is matched to. */
static constexpr float DefaultPanelAlpha = 0.82f;

/** Graph and cache bar background opacity for a hud box background of DefaultPanelAlpha. Both scale with iax.HudOpacity.Background. */
static constexpr float DefaultGraphBackgroundAlpha = 0.9f;

/** Horizontal gap between the columns of a stat line row, in natural (unscaled) units. */
static constexpr float StatColumnGap = 14.0f;

/** Horizontal gap between the colored segments of a cache bar label, in natural (unscaled) units. */
static constexpr float CacheLabelSegmentGap = 10.0f;

/** Number of equal-size regions the IAS ring buffer layout is sampled into. The bar sums them into its own segments, so this sets the finest detail it can show. */
static constexpr int32 NumStreamingCacheRegions = 4096;

/** Narrowest IAS bar segment, in pixels, that keeps a 1px gap after it, so at least 2px of fill shows. */
static constexpr double MinGappedStreamingSegmentWidth = 3.0;

/** Largest share of its width the IAS bar may lose so its gapped segments are whole pixels wide. Beyond it, the segments touch and fill the bar. */
static constexpr double MaxStreamingBarShortfall = 0.1;

/** Height of a cache bar, in natural (unscaled) units. */
static constexpr float CacheBarHeight = 14.0f;

/** Narrowest the cache bars may be, in natural (unscaled) units. */
static constexpr float MinCacheBarWidth = 320.0f;

/** Share of a cache row used by the memory cache gauge. */
static constexpr double MemoryGaugeFraction = 0.12;

/** Widest the memory cache gauge may be, in natural (unscaled) units, so a wide cache bar strip gives the room to the disk bar. */
static constexpr double MaxMemoryGaugeWidth = 100.0;

/**
 * Space the cache bar strip leaves free at the right of the screen, in pixels. Not scaled, as it makes room for
 * other debug huds in the bottom right corner, such as the PlatformWrite hud, which don't follow iax.HudScale.
 */
static constexpr float CacheBarStripRightReserve = 280.0f;

/** Gap between the memory cache gauge and the disk bar, in natural (unscaled) units. */
static constexpr float MemoryGaugeGap = 5.0f;

/** How far the IAS write head markers stick out above and below the disk bar, in natural (unscaled) units. */
static constexpr float StreamingHeadMarkerLength = 3.0f;

/** Narrowest IAS region or IAD block, in pixels, that gives up its right edge for the 1px gap between neighbors. Narrower ones touch, so they don't vanish. */
static constexpr double MinGappedSpanWidth = 4.0;

/** How long the memory gauge frame stays red after a sample shows new dropped bytes. */
static constexpr double DropHighlightSeconds = 1.5;

/** Colors of the cache bars and their labels, before the hud opacity scale is applied. */
static const FLinearColor CacheLabelColor(0.65f, 0.65f, 0.65f, 1.0f);
static const FLinearColor CacheTitleColor(0.9f, 0.9f, 0.9f, 1.0f);
static const FLinearColor StreamingNewestColor(0.45f, 0.8f, 1.0f, 1.0f);
static const FLinearColor StreamingRecentColor(0.25f, 0.5f, 0.8f, 1.0f);
static const FLinearColor StreamingOldestColor(0.12f, 0.22f, 0.5f, 1.0f);
static const FLinearColor StreamingHeadColor(1.0f, 1.0f, 1.0f, 1.0f);
static const FLinearColor StreamingPendingColor(0.75f, 0.6f, 1.0f, 1.0f);
static const FLinearColor InstallReferencedColor(0.3f, 0.8f, 0.35f, 1.0f);
static const FLinearColor InstallPurgeableColor(0.85f, 0.6f, 0.2f, 1.0f);
static const FLinearColor InstallDeadColor(0.8f, 0.2f, 0.2f, 1.0f);
static const FLinearColor InstallReserveColor(0.35f, 0.35f, 0.35f, 0.5f);
static const FLinearColor InstallDefragColor(0.0f, 1.0f, 1.0f, 1.0f);
static const FLinearColor InstallLastWriteColor(1.0f, 1.0f, 1.0f, 1.0f);
static const FLinearColor CacheLossColor(1.0f, 0.35f, 0.3f, 1.0f);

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

/** Opacity of the graph and cache bar backgrounds from iax.HudOpacity.Background, before the hud opacity scale is applied. */
static float GetGraphBackgroundAlpha()
{
	const float PanelAlpha = float(FMath::Clamp(GIaxHudOpacityBackground, 0, 100)) / 100.0f;
	return FMath::Clamp(PanelAlpha * (HudConstants::DefaultGraphBackgroundAlpha / HudConstants::DefaultPanelAlpha), 0.0f, 1.0f);
}

/** Draws the semi-transparent background and 1px black border of a hud box. */
static void DrawHudBackground(UCanvas* Canvas, FVector2D Position, FVector2D Size, float OpacityScale)
{
	const float PanelAlpha = float(FMath::Clamp(GIaxHudOpacityBackground, 0, 100)) / 100.0f;
	FCanvasTileItem Background(Position, Size, WithScaledAlpha(FLinearColor(0.08f, 0.08f, 0.08f, PanelAlpha), OpacityScale));
	Background.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Background);

	DrawTranslucentBox(Canvas, Position, Size, 1.0f, WithScaledAlpha(FLinearColor::Black, OpacityScale));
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

/** Sizes shared by the hud panel and the cache bar strip, in pixels at the current hud scale. */
struct FHudLayoutMetrics
{
	float ScaleFactor = 1.0f;
	float LineHeight = 0.0f;
	float LineSpacing = 0.0f;
	float Padding = 0.0f;
	float GraphGap = 0.0f;
	float LabelGap = 0.0f;
	float CacheBarHeight = 0.0f;

	/** Distance from the screen edge. Not scaled. */
	float Margin = 30.0f;
};

/** Scales the hud's natural (unscaled) sizes by ScaleFactor. */
static FHudLayoutMetrics MakeHudLayoutMetrics(const UFont* Font, float ScaleFactor)
{
	FHudLayoutMetrics Metrics;
	Metrics.ScaleFactor = ScaleFactor;
	Metrics.LineHeight = Font->GetMaxCharHeight() * ScaleFactor;
	Metrics.LineSpacing = 1.0f * ScaleFactor;
	Metrics.Padding = 6.0f * ScaleFactor;
	Metrics.GraphGap = 6.0f * ScaleFactor;
	Metrics.LabelGap = 4.0f * ScaleFactor;
	Metrics.CacheBarHeight = HudConstants::CacheBarHeight * ScaleFactor;
	return Metrics;
}

/** One colored piece of a cache bar label. */
struct FCacheLabelSegment
{
	FString Text;
	FLinearColor Color = FLinearColor::White;
};

/** The two label lines and the data drawn for one cache bar. Points into the panel's sampled cache usage. */
struct FCacheBarSection
{
	TArray<FCacheLabelSegment> Summary;
	TArray<FCacheLabelSegment> Legend;

	/** The cache drawn by the disk bar. Only one of the two is set. */
	const FOnDemandStreamingCacheLayout* StreamingLayout = nullptr;
	const FOnDemandInstallCacheUsage::FCasUsage* InstallUsage = nullptr;

	/** The memory cache in front of the disk cache, drawn as its own gauge left of the disk bar. */
	uint64 MemoryUsedBytes = 0;
	uint64 MemoryMaxBytes = 0;

	/** The memory cache dropped data recently, so its gauge gets a red frame. */
	bool bMemoryDropping = false;
};

/** Formats a byte count in MiB, or in GiB from 1 GiB up. */
static FString FormatCacheBytes(uint64 Bytes)
{
	if (Bytes >= (1ull << 30))
	{
		return FString::Printf(TEXT("%.2f GiB"), double(Bytes) / double(1ull << 30));
	}
	return FString::Printf(TEXT("%.1f MiB"), double(Bytes) / double(1ull << 20));
}

enum class ECacheShareAccuracy : uint8
{
	Exact,
	Approximate,
};

/** Formats a labeled byte count followed by its share of TotalBytes, for example "pinned 88.0 MiB 34%", or "dead ~2.1 MiB ~0.1%" when approximate. */
static FString FormatCacheShare(const TCHAR* Label, uint64 Bytes, uint64 TotalBytes, ECacheShareAccuracy Accuracy = ECacheShareAccuracy::Exact)
{
	const double Percent = TotalBytes > 0 ? 100.0 * double(Bytes) / double(TotalBytes) : 0.0;
	const TCHAR* Approx = Accuracy == ECacheShareAccuracy::Approximate ? TEXT("~") : TEXT("");

	// Small shares keep a decimal, so they don't all read as 0% next to a large free space
	if (Percent < 9.95)
	{
		return FString::Printf(TEXT("%s %s%s %s%.1f%%"), Label, Approx, *FormatCacheBytes(Bytes), Approx, Percent);
	}
	return FString::Printf(TEXT("%s %s%s %s%.0f%%"), Label, Approx, *FormatCacheBytes(Bytes), Approx, Percent);
}

/** Bytes the full width of the IAD bar stands for, so the legend shares match the bar. */
static uint64 GetInstallCacheBarScaleBytes(const FOnDemandInstallCacheUsage::FCasUsage& CasUsage)
{
	return FMath::Max3(CasUsage.DiskQuota, CasUsage.MaxSize, CasUsage.TotalSize);
}

/** Natural (unscaled) width of the segments when drawn in one row. */
static float MeasureCacheLabelWidth(UCanvas* Canvas, const UFont* Font, TConstArrayView<FCacheLabelSegment> Segments)
{
	float Width = 0.0f;
	for (const FCacheLabelSegment& Segment : Segments)
	{
		Width += MeasureTextWidth(Canvas, Font, Segment.Text);
	}
	return Width + HudConstants::CacheLabelSegmentGap * float(FMath::Max(Segments.Num() - 1, 0));
}

/** Draws the segments left to right in one row from Position, each in its own color. */
static void DrawCacheLabel(
	UCanvas* Canvas,
	const UFont* Font,
	TConstArrayView<FCacheLabelSegment> Segments,
	FVector2D Position,
	float ScaleFactor,
	float OpacityScale)
{
	for (const FCacheLabelSegment& Segment : Segments)
	{
		DrawStatText(Canvas, Font, Segment.Text, Position, ScaleFactor, WithScaledAlpha(Segment.Color, OpacityScale));
		Position.X += (MeasureTextWidth(Canvas, Font, Segment.Text) + HudConstants::CacheLabelSegmentGap) * ScaleFactor;
	}
}

/** Returns X1 pulled in by the 1px gap that separates a span from its right neighbor, or X1 unchanged if the span is too narrow to spare it. */
static double GetGappedSpanEndX(double X0, double X1)
{
	return X1 - X0 >= HudConstants::MinGappedSpanWidth ? X1 - 1.0 : X1;
}

/** Fills the span from X0 to X1 with a translucent tile. Empty spans draw nothing. */
static void DrawCacheBarSpan(UCanvas* Canvas, double X0, double X1, double Y, double Height, const FLinearColor& Color)
{
	if (X1 <= X0 || Height <= 0.0)
	{
		return;
	}

	FCanvasTileItem Tile(FVector2D(X0, Y), FVector2D(X1 - X0, Height), Color);
	Tile.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Tile);
}

/** Fills the labels and bar data of the IAS streaming cache section from its sampled layout. */
static void BuildStreamingCacheSection(const FOnDemandStreamingCacheLayout& Layout, FCacheBarSection& OutSection)
{
	uint64 UsedBytes = 0;
	for (uint64 RegionBytes : Layout.RegionBytes)
	{
		UsedBytes += RegionBytes;
	}

	const double HeadPercent = Layout.DataSize > 0 ? 100.0 * double(Layout.WriteOffset) / double(Layout.DataSize) : 0.0;

	OutSection.StreamingLayout = &Layout;
	OutSection.MemoryUsedBytes = Layout.PendingBytes;
	OutSection.MemoryMaxBytes = Layout.PendingMaxBytes;
	OutSection.Summary =
	{
		{ TEXT("IAS cache"), HudConstants::CacheTitleColor },
		{ FString::Printf(TEXT("memory %s / %s (%d)"), *FormatCacheBytes(Layout.PendingBytes), *FormatCacheBytes(Layout.PendingMaxBytes), Layout.NumPendingEntries), HudConstants::StreamingPendingColor },
		{ FString::Printf(TEXT("disk %s / %s (%d)"), *FormatCacheBytes(UsedBytes), *FormatCacheBytes(Layout.DataSize), Layout.NumEntries), HudConstants::StreamingNewestColor },
		{ FString::Printf(TEXT("head at %.0f%%"), HeadPercent), HudConstants::StreamingHeadColor },
		{ FString::Printf(TEXT("wrapped %ux"), Layout.WrapCount), HudConstants::CacheLabelColor },
		{ FString::Printf(TEXT("last write %s"), *FormatCacheBytes(Layout.LastWriteBytes)), HudConstants::CacheLabelColor },
	};
	OutSection.Legend =
	{
		{ TEXT("disk newest"), HudConstants::StreamingNewestColor },
		{ TEXT("disk oldest"), HudConstants::StreamingOldestColor },
		{ FString::Printf(TEXT("written %s"), *FormatCacheBytes(Layout.WrittenBytes)), HudConstants::CacheLabelColor },
		{ FString::Printf(TEXT("overwritten %s"), *FormatCacheBytes(Layout.OverwrittenBytes)), HudConstants::CacheLabelColor },
		{ FString::Printf(TEXT("dropped %s"), *FormatCacheBytes(Layout.DroppedBytes)), Layout.DroppedBytes > 0 ? HudConstants::CacheLossColor : HudConstants::CacheLabelColor },
	};

	if (Layout.EvictedBytes > 0)
	{
		OutSection.Legend.Add({ FString::Printf(TEXT("evicted %s"), *FormatCacheBytes(Layout.EvictedBytes)), HudConstants::CacheLossColor });
	}
}

/** Fills the labels and bar data of one IAD install cache section from its sampled CAS usage. */
static void BuildInstallCacheSection(const FOnDemandInstallCacheUsage::FCasUsage& CasUsage, FCacheBarSection& OutSection)
{
	uint64 ReferencedBytes = 0;
	uint64 PurgeableBytes = 0;
	uint64 DeadBytes = 0;
	int32 NumOpenBlocks = 0;
	for (const FOnDemandInstallCacheBlockUsage& Block : CasUsage.Blocks)
	{
		const uint64 UsedSize = FMath::Min(Block.UsedSize, Block.FileSize);
		const uint64 ReferencedSize = FMath::Min(Block.ReferencedSize, UsedSize);
		ReferencedBytes += ReferencedSize;
		PurgeableBytes += UsedSize - ReferencedSize;
		DeadBytes += Block.FileSize - UsedSize;
		NumOpenBlocks += Block.bHasOpenHandles ? 1 : 0;
	}

	OutSection.InstallUsage = &CasUsage;
	OutSection.MemoryUsedBytes = CasUsage.PendingSize;
	OutSection.MemoryMaxBytes = CasUsage.MaxPendingSize;
	OutSection.Summary =
	{
		{ FString::Printf(TEXT("IAD cache (%s)"), LexToString(CasUsage.CasType)), HudConstants::CacheTitleColor },
		{ FString::Printf(TEXT("memory %s / %s (%d)"), *FormatCacheBytes(CasUsage.PendingSize), *FormatCacheBytes(CasUsage.MaxPendingSize), CasUsage.NumPendingChunks), HudConstants::StreamingPendingColor },
		{ FString::Printf(TEXT("disk %s / %s (%d blocks)"), *FormatCacheBytes(CasUsage.TotalSize), *FormatCacheBytes(CasUsage.MaxSize), CasUsage.Blocks.Num()), HudConstants::CacheLabelColor },
		{ FString::Printf(TEXT("%d open"), NumOpenBlocks), HudConstants::StreamingHeadColor },
		{ FString::Printf(TEXT("last write %s"), *FormatCacheBytes(CasUsage.LastWriteSize)), HudConstants::InstallLastWriteColor },
	};

	if (CasUsage.NumDefragBlocks > 0)
	{
		OutSection.Summary.Add({ FString::Printf(TEXT("defrag %d/%d blocks, %s / %s moved"),
			CasUsage.NumDefraggedBlocks, CasUsage.NumDefragBlocks, *FormatCacheBytes(CasUsage.DefragMovedSize), *FormatCacheBytes(CasUsage.DefragMoveSize)),
			HudConstants::InstallDefragColor });
	}

	const uint64 ScaleBytes = GetInstallCacheBarScaleBytes(CasUsage);
	OutSection.Legend =
	{
		{ FormatCacheShare(TEXT("pinned"), ReferencedBytes, ScaleBytes), HudConstants::InstallReferencedColor },
		{ FormatCacheShare(TEXT("unreferenced"), PurgeableBytes, ScaleBytes), HudConstants::InstallPurgeableColor },
		// Cached chunks of containers that are not loaded are not counted as used, so they show as dead
		{ FormatCacheShare(TEXT("dead"), DeadBytes, ScaleBytes, ECacheShareAccuracy::Approximate), HudConstants::InstallDeadColor },
		{ FormatCacheShare(TEXT("free"), CasUsage.MaxSize > CasUsage.TotalSize ? CasUsage.MaxSize - CasUsage.TotalSize : 0, ScaleBytes), HudConstants::CacheLabelColor },
	};

	if (CasUsage.DiskQuota > CasUsage.MaxSize)
	{
		OutSection.Legend.Add({ FormatCacheShare(TEXT("defrag reserve"), CasUsage.DiskQuota - CasUsage.MaxSize, ScaleBytes), HudConstants::InstallReserveColor });
	}
}

/**
 * Draws how full a memory cache is, filling from the left. The fill rounds up so any pending data shows at least one
 * pixel. Pending data can briefly overshoot the maximum.
 */
static void DrawMemoryCacheGauge(UCanvas* Canvas, FVector2D Origin, FVector2D Size, uint64 UsedBytes, uint64 MaxBytes, float OpacityScale)
{
	if (MaxBytes == 0 || UsedBytes == 0)
	{
		return;
	}

	const double Fill = FMath::Clamp(double(UsedBytes) / double(MaxBytes), 0.0, 1.0);
	const double FillWidth = FMath::Min(FMath::CeilToDouble(Size.X * Fill), Size.X);
	DrawCacheBarSpan(Canvas, Origin.X, Origin.X + FillWidth, Origin.Y, Size.Y, WithScaledAlpha(HudConstants::StreamingPendingColor, OpacityScale));
}

/** How the IAS ring buffer bar is split into segments, and how wide it is drawn. */
struct FStreamingCacheBarGeometry
{
	/** Segments across the bar, each covering an equal share of the ring buffer. */
	int32 NumSegments = 0;
	/** Whole-pixel width of each segment including its 1px gap, or 0 when the segments touch and their edges are rounded to pixels instead. */
	double SegmentWidth = 0.0;
	/** Whole-pixel width of the bar. With gaps it is the segment width times the count, so it can be shorter than the space it was given. */
	double Width = 0.0;
};

/**
 * Splits the IAS bar into one segment per memory budget of disk. The segments get whole-pixel widths and 1px gaps when
 * each is at least MinGappedStreamingSegmentWidth wide and the bar loses at most MaxStreamingBarShortfall of its width.
 * Otherwise they touch and fill the bar. Without a memory budget, the bar has one segment per pixel.
 */
static FStreamingCacheBarGeometry GetStreamingCacheBarGeometry(const FOnDemandStreamingCacheLayout& Layout, double MaxWidth)
{
	FStreamingCacheBarGeometry Geometry;
	Geometry.Width = FMath::FloorToDouble(MaxWidth);
	const int32 MaxSegments = int32(Geometry.Width);
	if (MaxSegments <= 0 || Layout.DataSize == 0)
	{
		return Geometry;
	}

	if (Layout.PendingMaxBytes == 0)
	{
		Geometry.NumSegments = MaxSegments;
		return Geometry;
	}

	const uint64 MemorySizedSegments = (Layout.DataSize + Layout.PendingMaxBytes / 2) / Layout.PendingMaxBytes;
	Geometry.NumSegments = int32(FMath::Clamp<uint64>(MemorySizedSegments, 1, uint64(MaxSegments)));
	const double SegmentWidth = FMath::FloorToDouble(Geometry.Width / double(Geometry.NumSegments));
	const double GappedWidth = SegmentWidth * double(Geometry.NumSegments);
	if (SegmentWidth >= HudConstants::MinGappedStreamingSegmentWidth && GappedWidth >= Geometry.Width * (1.0 - HudConstants::MaxStreamingBarShortfall))
	{
		Geometry.SegmentWidth = SegmentWidth;
		Geometry.Width = GappedWidth;
	}
	return Geometry;
}

/** Returns the bytes of entries from ByteStart up to ByteEnd, taking each sampled region's bytes as spread evenly across it. */
static double GetStreamingCacheBytesInRange(const FOnDemandStreamingCacheLayout& Layout, uint64 ByteStart, uint64 ByteEnd)
{
	const int32 NumRegions = Layout.RegionBytes.Num();
	const uint64 RegionSize = FMath::DivideAndRoundUp(Layout.DataSize, uint64(NumRegions));
	double Bytes = 0.0;
	for (uint64 Region = ByteStart / RegionSize; Region < uint64(NumRegions) && Region * RegionSize < ByteEnd; Region++)
	{
		const uint64 RegionStart = Region * RegionSize;
		const uint64 RegionEnd = FMath::Min(RegionStart + RegionSize, Layout.DataSize);
		const uint64 OverlapStart = FMath::Max(RegionStart, ByteStart);
		const uint64 OverlapEnd = FMath::Min(RegionEnd, ByteEnd);
		if (OverlapEnd > OverlapStart)
		{
			Bytes += double(Layout.RegionBytes[int32(Region)]) * double(OverlapEnd - OverlapStart) / double(RegionEnd - RegionStart);
		}
	}
	return Bytes;
}

/**
 * Draws the IAS disk ring buffer. A segment's height is how full it is, and its color is how long ago the write head
 * passed it. The data just in front of the head is the oldest, and the head overwrites it next.
 */
static void DrawStreamingCacheBar(
	UCanvas* Canvas,
	FVector2D Origin,
	FVector2D Size,
	const FStreamingCacheBarGeometry& Geometry,
	const FOnDemandStreamingCacheLayout& Layout,
	float ScaleFactor,
	float OpacityScale)
{
	const int32 NumSegments = Geometry.NumSegments;
	if (NumSegments == 0 || Layout.RegionBytes.Num() == 0 || Layout.DataSize == 0)
	{
		return;
	}

	auto GetSegmentStartOffset = [&Layout, NumSegments](int32 SegmentIndex) -> uint64
	{
		return Layout.DataSize * uint64(SegmentIndex) / uint64(NumSegments);
	};
	auto GetSegmentIndex = [&Layout, NumSegments](uint64 Offset) -> int32
	{
		return FMath::Min(int32(((Offset + 1) * uint64(NumSegments) - 1) / Layout.DataSize), NumSegments - 1);
	};
	auto GetSegmentStartX = [Origin, Size, &Geometry](int32 SegmentIndex) -> double
	{
		if (Geometry.SegmentWidth > 0.0)
		{
			return Origin.X + Geometry.SegmentWidth * double(SegmentIndex);
		}
		return SnapSlotEdgeX(Origin.X, Size.X, Geometry.NumSegments, SegmentIndex);
	};
	// With gaps, a segment gives up its right pixel to the gap before the next one
	auto GetSegmentEndX = [&GetSegmentStartX, &Geometry](int32 SegmentIndex) -> double
	{
		const double EndX = GetSegmentStartX(SegmentIndex + 1);
		return Geometry.SegmentWidth > 0.0 ? EndX - 1.0 : EndX;
	};

	// The segment holding the last byte written, which is behind the head and wraps to the end of the ring at offset 0.
	const uint64 LastWrittenOffset = (Layout.WriteOffset + Layout.DataSize - 1) % Layout.DataSize;
	const int32 NewestSegmentIndex = GetSegmentIndex(LastWrittenOffset);
	bool bNewestSegmentHasData = false;

	for (int32 SegmentIndex = 0; SegmentIndex < NumSegments; SegmentIndex++)
	{
		const uint64 SegmentStart = GetSegmentStartOffset(SegmentIndex);
		const uint64 SegmentEnd = GetSegmentStartOffset(SegmentIndex + 1);
		if (SegmentEnd <= SegmentStart)
		{
			continue;
		}

		const double Fill = FMath::Clamp(GetStreamingCacheBytesInRange(Layout, SegmentStart, SegmentEnd) / double(SegmentEnd - SegmentStart), 0.0, 1.0);
		if (Fill <= 0.0)
		{
			continue;
		}

		// The newest segment gets its own color so a partly written segment stands out from the older ones.
		FLinearColor Color = HudConstants::StreamingNewestColor;
		if (SegmentIndex == NewestSegmentIndex)
		{
			bNewestSegmentHasData = true;
		}
		else
		{
			const uint64 SegmentCenter = SegmentStart + (SegmentEnd - SegmentStart) / 2;
			const uint64 BytesBehindHead = (Layout.WriteOffset + Layout.DataSize - SegmentCenter) % Layout.DataSize;
			const float Age = float(double(BytesBehindHead) / double(Layout.DataSize));
			Color = FMath::Lerp(HudConstants::StreamingRecentColor, HudConstants::StreamingOldestColor, Age);
		}

		const double Height = FMath::Max(1.0, FMath::RoundToDouble(Size.Y * Fill));
		DrawCacheBarSpan(Canvas, GetSegmentStartX(SegmentIndex), GetSegmentEndX(SegmentIndex), Origin.Y + Size.Y - Height, Height, WithScaledAlpha(Color, OpacityScale));
	}

	// The head can be anywhere inside the newest segment, so it is marked at the segment's right edge, in the gap after
	// it, to line up with the newest color. Before the first write there is no newest segment, so it marks the start of
	// the segment the head writes next.
	const double HeadX = bNewestSegmentHasData ? GetSegmentEndX(NewestSegmentIndex) : GetSegmentStartX(GetSegmentIndex(Layout.WriteOffset));

	// Drawn as markers above and below the bar, so it never covers the region it is writing.
	const double HeadMarkerLength = HudConstants::StreamingHeadMarkerLength * ScaleFactor;
	const FLinearColor HeadColor = WithScaledAlpha(HudConstants::StreamingHeadColor, OpacityScale);
	DrawCacheBarSpan(Canvas, HeadX, HeadX + 1.0, Origin.Y - HeadMarkerLength, HeadMarkerLength, HeadColor);
	DrawCacheBarSpan(Canvas, HeadX, HeadX + 1.0, Origin.Y + Size.Y, HeadMarkerLength, HeadColor);
}

/**
 * Draws the IAD CAS blocks oldest first, each as wide as its file. A block is split into the bytes content handles
 * reference, the valid bytes nothing references (a purge frees them) and the dead bytes (only a defrag frees them).
 * The block a running defrag is moving chunks out of is underlined below the bar, and the block the last write went
 * to is overlined above it.
 */
static void DrawInstallCacheBar(UCanvas* Canvas, FVector2D Origin, FVector2D Size, const FOnDemandInstallCacheUsage::FCasUsage& CasUsage, float OpacityScale)
{
	const uint64 ScaleBytes = GetInstallCacheBarScaleBytes(CasUsage);
	if (ScaleBytes == 0)
	{
		return;
	}

	auto BytesToX = [Origin, Size, ScaleBytes](uint64 Bytes) -> double
	{
		return FMath::RoundToDouble(Origin.X + Size.X * double(Bytes) / double(ScaleBytes));
	};

	if (CasUsage.DiskQuota > CasUsage.MaxSize)
	{
		DrawCacheBarSpan(Canvas, BytesToX(CasUsage.MaxSize), Origin.X + Size.X, Origin.Y, Size.Y, WithScaledAlpha(HudConstants::InstallReserveColor, OpacityScale));
	}

	uint64 BlockStart = 0;
	for (const FOnDemandInstallCacheBlockUsage& Block : CasUsage.Blocks)
	{
		const uint64 UsedEnd = BlockStart + FMath::Min(Block.UsedSize, Block.FileSize);
		const uint64 ReferencedEnd = FMath::Min(BlockStart + Block.ReferencedSize, UsedEnd);
		const uint64 BlockEnd = BlockStart + Block.FileSize;

		// The block's spans stop short of the gap that separates it from the next block.
		const double BlockX0 = BytesToX(BlockStart);
		const double BlockX1 = GetGappedSpanEndX(BlockX0, BytesToX(BlockEnd));
		const double ReferencedEndX = FMath::Min(BytesToX(ReferencedEnd), BlockX1);
		const double UsedEndX = FMath::Min(BytesToX(UsedEnd), BlockX1);

		DrawCacheBarSpan(Canvas, BlockX0, ReferencedEndX, Origin.Y, Size.Y, WithScaledAlpha(HudConstants::InstallReferencedColor, OpacityScale));
		DrawCacheBarSpan(Canvas, ReferencedEndX, UsedEndX, Origin.Y, Size.Y, WithScaledAlpha(HudConstants::InstallPurgeableColor, OpacityScale));
		DrawCacheBarSpan(Canvas, UsedEndX, BlockX1, Origin.Y, Size.Y, WithScaledAlpha(HudConstants::InstallDeadColor, OpacityScale));

		// An open block can not be deleted or defragmented.
		if (Block.bHasOpenHandles)
		{
			DrawCacheBarSpan(Canvas, BlockX0, BlockX1, Origin.Y, 2.0, WithScaledAlpha(HudConstants::StreamingHeadColor, OpacityScale));
		}

		// Overlined above the bar, mirroring the defrag underline, so it never covers the block's own colors.
		if (Block.bLastWritten)
		{
			DrawCacheBarSpan(Canvas, BlockX0, BlockX1, Origin.Y - 3.0, 2.0, WithScaledAlpha(HudConstants::InstallLastWriteColor, OpacityScale));
		}

		// Underlined below the bar, like the IAS head marker, so it never covers the block's own colors.
		if (Block.bDefragSource)
		{
			DrawCacheBarSpan(Canvas, BlockX0, BlockX1, Origin.Y + Size.Y + 1.0, 2.0, WithScaledAlpha(HudConstants::InstallDefragColor, OpacityScale));
		}

		BlockStart = BlockEnd;
	}
}

/** Height of one cache row: the gap above it, its two label lines and its bar. */
static float GetCacheSectionHeight(const FHudLayoutMetrics& Metrics)
{
	return Metrics.GraphGap + Metrics.LineHeight * 2.0f + Metrics.LineSpacing + Metrics.LabelGap + Metrics.CacheBarHeight;
}

/** Draws one cache row per section, top down from Origin. Each row starts with the gap above it. */
static void DrawCacheBarSections(
	UCanvas* Canvas,
	const UFont* Font,
	TConstArrayView<FCacheBarSection> Sections,
	FVector2D Origin,
	double RowWidth,
	const FHudLayoutMetrics& Metrics,
	float OpacityScale,
	float TextScale)
{
	const float CacheBarBackgroundAlpha = GetGraphBackgroundAlpha() * OpacityScale;
	const FLinearColor GridColor = WithScaledAlpha(FLinearColor(0.25f, 0.25f, 0.25f, 0.4f), OpacityScale);
	const FLinearColor CacheBarBackgroundColor(0.03f, 0.05f, 0.05f, CacheBarBackgroundAlpha);
	const double MemoryBarWidth = FMath::RoundToDouble(FMath::Min(RowWidth * HudConstants::MemoryGaugeFraction, HudConstants::MaxMemoryGaugeWidth * Metrics.ScaleFactor));
	const FVector2D MemoryBarSize(MemoryBarWidth, Metrics.CacheBarHeight);
	const double MemoryGaugeGap = HudConstants::MemoryGaugeGap * Metrics.ScaleFactor;
	const FVector2D BarSize(RowWidth - MemoryBarWidth - MemoryGaugeGap, Metrics.CacheBarHeight);

	double SectionY = Origin.Y;
	for (const FCacheBarSection& Section : Sections)
	{
		SectionY += Metrics.GraphGap;
		DrawCacheLabel(Canvas, Font, Section.Summary, FVector2D(Origin.X, SectionY), Metrics.ScaleFactor, TextScale);
		SectionY += Metrics.LineHeight + Metrics.LineSpacing;
		DrawCacheLabel(Canvas, Font, Section.Legend, FVector2D(Origin.X, SectionY), Metrics.ScaleFactor, TextScale);
		SectionY += Metrics.LineHeight + Metrics.LabelGap;

		const FVector2D MemoryBarOrigin(Origin.X, SectionY);
		DrawCacheBarSpan(Canvas, MemoryBarOrigin.X, MemoryBarOrigin.X + MemoryBarSize.X, MemoryBarOrigin.Y, MemoryBarSize.Y, CacheBarBackgroundColor);
		DrawMemoryCacheGauge(Canvas, MemoryBarOrigin, MemoryBarSize, Section.MemoryUsedBytes, Section.MemoryMaxBytes, OpacityScale);
		if (Section.bMemoryDropping)
		{
			DrawTranslucentBox(Canvas, MemoryBarOrigin, MemoryBarSize, 2.0f, WithScaledAlpha(HudConstants::CacheLossColor, OpacityScale));
		}
		else
		{
			DrawTranslucentBox(Canvas, MemoryBarOrigin, MemoryBarSize, 1.0f, GridColor);
		}

		// Starts on a whole pixel so whole-pixel segment widths keep sharp edges
		const FVector2D BarOrigin(FMath::RoundToDouble(MemoryBarOrigin.X + MemoryBarSize.X + MemoryGaugeGap), SectionY);
		FVector2D SectionBarSize = BarSize;
		FStreamingCacheBarGeometry StreamingGeometry;
		if (Section.StreamingLayout != nullptr)
		{
			StreamingGeometry = GetStreamingCacheBarGeometry(*Section.StreamingLayout, BarSize.X);
			SectionBarSize.X = StreamingGeometry.Width;
		}

		DrawCacheBarSpan(Canvas, BarOrigin.X, BarOrigin.X + SectionBarSize.X, BarOrigin.Y, SectionBarSize.Y, CacheBarBackgroundColor);
		if (Section.StreamingLayout != nullptr)
		{
			DrawStreamingCacheBar(Canvas, BarOrigin, SectionBarSize, StreamingGeometry, *Section.StreamingLayout, Metrics.ScaleFactor, OpacityScale);
		}
		else if (Section.InstallUsage != nullptr)
		{
			DrawInstallCacheBar(Canvas, BarOrigin, SectionBarSize, *Section.InstallUsage, OpacityScale);
		}
		DrawTranslucentBox(Canvas, BarOrigin, SectionBarSize, 1.0f, GridColor);
		SectionY += Metrics.CacheBarHeight;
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

	if (CacheLayoutTask.IsValid())
	{
		CacheLayoutTask.Wait();
	}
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

const FOnDemandCacheUsage& FIoStoreOnDemandHudPanel::UpdateCacheLayout()
{
	const double NowSeconds = FPlatformTime::Seconds();
	if (CacheLayoutTask.IsValid() && CacheLayoutTask.IsCompleted())
	{
		// The first sample has no baseline, so drops from before it don't count as new.
		const bool bHadPreviousLayout = CacheLayoutUsage.StreamingCache.Layout.bIsValid;
		const uint64 PreviousDroppedBytes = CacheLayoutUsage.StreamingCache.Layout.DroppedBytes;
		CacheLayoutUsage = MoveTemp(CacheLayoutTask.GetResult());
		CacheLayoutTask = UE::Tasks::TTask<FOnDemandCacheUsage>();

		if (bHadPreviousLayout && CacheLayoutUsage.StreamingCache.Layout.DroppedBytes > PreviousDroppedBytes)
		{
			StreamingDropHighlightEndSeconds = NowSeconds + HudConstants::DropHighlightSeconds;
		}
	}

	if (!CacheLayoutTask.IsValid()
		&& (LastCacheLayoutSampleSeconds < 0.0 || NowSeconds - LastCacheLayoutSampleSeconds >= double(GIaxHudCacheLayoutInterval)))
	{
		LastCacheLayoutSampleSeconds = NowSeconds;
		CacheLayoutTask = UE::Tasks::Launch(UE_SOURCE_LOCATION, []()
			{
				FOnDemandGetCacheUsageArgs Args;
				Args.Options = EOnDemandGetCacheUsageOptions::IncludeLayout;
				Args.NumStreamingCacheRegions = HudConstants::NumStreamingCacheRegions;

				if (const IOnDemandIoStore* IoStore = TryGetOnDemandIoStore())
				{
					return IoStore->GetCacheUsage(Args);
				}

				return FOnDemandCacheUsage();
			},
			UE::Tasks::ETaskPriority::BackgroundNormal);
	}

	return CacheLayoutUsage;
}

void FIoStoreOnDemandHudPanel::GatherCacheBarSections(TArray<FCacheBarSection>& OutSections)
{
	// Caches with nothing in memory or on disk are hidden, so the unused ones on a platform don't take up rows. An IAS
	// cache that only dropped data stays visible so the loss shows.
	const FOnDemandCacheUsage& CacheUsage = UpdateCacheLayout();
	const FOnDemandStreamingCacheLayout& StreamingLayout = CacheUsage.StreamingCache.Layout;
	if (StreamingLayout.bIsValid && (StreamingLayout.NumEntries > 0 || StreamingLayout.PendingBytes > 0 || StreamingLayout.DroppedBytes > 0))
	{
		FCacheBarSection& Section = OutSections.AddDefaulted_GetRef();
		BuildStreamingCacheSection(StreamingLayout, Section);
		Section.bMemoryDropping = FPlatformTime::Seconds() < StreamingDropHighlightEndSeconds;
	}

	for (const FOnDemandInstallCacheUsage::FCasUsage& CasUsage : CacheUsage.InstallCache.CasUsage)
	{
		if (CasUsage.IsValid() && (CasUsage.TotalSize > 0 || CasUsage.PendingSize > 0))
		{
			BuildInstallCacheSection(CasUsage, OutSections.AddDefaulted_GetRef());
		}
	}
}

void FIoStoreOnDemandHudPanel::DrawCacheBarStrip(UCanvas* Canvas, APlayerController* PlayerController)
{
	const bool bWantsVisible = GIaxShowCacheBars;
	if (!bWantsVisible && !CacheBarStripFade.IsVisible())
	{
		CacheBarStripFade.Reset();
		return;
	}

	TArray<FCacheBarSection> CacheSections;
	GatherCacheBarSections(CacheSections);
	if (CacheSections.IsEmpty())
	{
		CacheBarStripFade.Reset();
		return;
	}

	const float ScaleFactor = float(FMath::Max(GIaxHudScale, 1)) / 100.0f;
	const UFont* Font = GEngine->GetSmallFont();
	const FHudLayoutMetrics Metrics = MakeHudLayoutMetrics(Font, ScaleFactor);

	const float BoxWidth = FMath::Max(
		float(Canvas->ClipX) - Metrics.Margin * 2.0f - HudConstants::CacheBarStripRightReserve,
		HudConstants::MinCacheBarWidth * ScaleFactor + Metrics.Padding * 2.0f);

	// The strip's top padding takes the place of the first row's gap.
	const float BoxHeight = Metrics.Padding * 2.0f + GetCacheSectionHeight(Metrics) * float(CacheSections.Num()) - Metrics.GraphGap;
	const FVector2D BoxPosition(Metrics.Margin, float(Canvas->ClipY) - Metrics.Margin - BoxHeight);
	const FVector2D BoxSize(BoxWidth, BoxHeight);

	const bool bMouseOverStrip = IsMouseOverHud(PlayerController, BoxPosition, BoxSize, Canvas->GetDPIScale());
	const float TargetHoverScale = bMouseOverStrip
		? float(FMath::Clamp(GIaxHudHoverOpacityScale, 0, 100)) / 100.0f
		: 1.0f;
	const float OpacityScale = CacheBarStripFade.Update(bWantsVisible, TargetHoverScale);
	const float TextScale = OpacityScale * float(FMath::Clamp(GIaxHudOpacityText, 0, 100)) / 100.0f;

	DrawHudBackground(Canvas, BoxPosition, BoxSize, OpacityScale);
	DrawCacheBarSections(
		Canvas,
		Font,
		CacheSections,
		FVector2D(BoxPosition.X + Metrics.Padding, BoxPosition.Y + Metrics.Padding - Metrics.GraphGap),
		double(BoxWidth - Metrics.Padding * 2.0f),
		Metrics,
		OpacityScale,
		TextScale);
}

void FIoStoreOnDemandHudPanel::OnDraw(UCanvas* Canvas, APlayerController* PlayerController)
{
	DrawCacheBarStrip(Canvas, PlayerController);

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
	const FHudLayoutMetrics Metrics = MakeHudLayoutMetrics(Font, ScaleFactor);
	const float LineHeight = Metrics.LineHeight;
	const float LineSpacing = Metrics.LineSpacing;
	const float Padding = Metrics.Padding;
	const float GraphGap = Metrics.GraphGap;
	const float LabelHeight = LineHeight;
	const float LabelGap = Metrics.LabelGap;
	const float GraphHeight = 120.0f * ScaleFactor;

	// While the cache bar strip is on, the bars are drawn there instead.
	TArray<FCacheBarSection> CacheSections;
	if (GIaxHudShowCacheLayout && !GIaxShowCacheBars)
	{
		GatherCacheBarSections(CacheSections);
	}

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

	for (const FCacheBarSection& Section : CacheSections)
	{
		MaxTextWidth = FMath::Max3(
			MaxTextWidth,
			MeasureCacheLabelWidth(Canvas, Font, Section.Summary) * ScaleFactor,
			MeasureCacheLabelWidth(Canvas, Font, Section.Legend) * ScaleFactor);
	}

	if (!CacheSections.IsEmpty())
	{
		MaxTextWidth = FMath::Max(MaxTextWidth, HudConstants::MinCacheBarWidth * ScaleFactor);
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

	const float DataRateHeight = GIaxHudShowDataRate ? GraphGap + LabelHeight + LabelGap + GraphHeight + LegendHeight : 0.0f;
	const float BoxHeight = Padding + TotalTextHeight + DataRateHeight + GetCacheSectionHeight(Metrics) * float(CacheSections.Num()) + Padding;

	const float ViewW = float(Canvas->ClipX);
	const float ViewH = float(Canvas->ClipY);
	const FVector2D BoxPosition = ResolveHudBoxPosition(GIaxHudPos, ViewW, ViewH, BoxWidth, BoxHeight, Metrics.Margin);
	const float BoxX = float(BoxPosition.X);
	const float BoxY = float(BoxPosition.Y);

	// Fade the whole HUD out while the cursor is over it, so it stops obscuring the UI behind it.
	const bool bMouseOverHud = IsMouseOverHud(PlayerController, BoxPosition, FVector2D(BoxWidth, BoxHeight), Canvas->GetDPIScale());
	const float TargetHoverScale = bMouseOverHud
		? float(FMath::Clamp(GIaxHudHoverOpacityScale, 0, 100)) / 100.0f
		: 1.0f;

	// The combined fade multiplies every element's alpha (background, border, text, graph) below.
	const float HudOpacityScale = Fade.Update(bWantsVisible, TargetHoverScale);

	// Text opacity is independent of the background opacity, but still fades with the rest of the HUD on hover.
	const float TextScale = HudOpacityScale * float(FMath::Clamp(GIaxHudOpacityText, 0, 100)) / 100.0f;

	// Semi-transparent background enclosing text + label + graph
	DrawHudBackground(Canvas, FVector2D(BoxX, BoxY), FVector2D(BoxWidth, BoxHeight), HudOpacityScale);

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

		const float GraphBackgroundAlpha = GetGraphBackgroundAlpha() * HudOpacityScale;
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

	DrawCacheBarSections(
		Canvas,
		Font,
		CacheSections,
		FVector2D(BoxX + Padding, BoxY + Padding + TotalTextHeight + DataRateHeight),
		double(BoxWidth - Padding * 2.0f),
		Metrics,
		HudOpacityScale,
		TextScale);
}

} // namespace UE::IoStore
