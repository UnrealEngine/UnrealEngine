// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlatformWriteMonitorHud.h"

#include "PlatformWriteMonitorModule.h"
#include "PlatformWriteMonitorProvider.h"

#include "CanvasItem.h"
#include "Containers/ArrayView.h"
#include "Debug/DebugDrawService.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"

#if !UE_BUILD_SHIPPING

static bool GPlatformWriteShowDebugHud = false;
static FAutoConsoleVariableRef CVarPlatformWriteShowDebugHud(
	TEXT("PlatformWrite.Hud.Show"),
	GPlatformWriteShowDebugHud,
	TEXT("Show the platform write monitor debug hud (bytes/ops-per-minute graphs)."));

static int32 GPlatformWriteHudPos = 4;
static FAutoConsoleVariableRef CVarPlatformWriteHudPos(
	TEXT("PlatformWrite.Hud.Pos"),
	GPlatformWriteHudPos,
	TEXT("Position of the platform write debug hud. 0=centre, 1=top-left, 2=top-right, 3=bottom-left, 4=bottom-right."));

static int32 GPlatformWriteHudShowGraphs = 3;
static FAutoConsoleVariableRef CVarPlatformWriteHudShowGraphs(
	TEXT("PlatformWrite.Hud.ShowGraphs"),
	GPlatformWriteHudShowGraphs,
	TEXT("Which per-minute graph(s) to show in the platform write debug hud. 0=none, 1=bytes only, 2=ops only, 3=both."));

static bool GPlatformWriteHudShowLimit = true;
static FAutoConsoleVariableRef CVarPlatformWriteHudShowLimit(
	TEXT("PlatformWrite.Hud.ShowLimit"),
	GPlatformWriteHudShowLimit,
	TEXT("Show the platform's hard write-rate limit (ByteLimit/OpsLimit spread evenly across the tracking window) as a red line across the bytes/ops graphs."));

static bool GPlatformWriteHudShowAdvised = false;
static FAutoConsoleVariableRef CVarPlatformWriteHudShowAdvised(
	TEXT("PlatformWrite.Hud.ShowAdvised"),
	GPlatformWriteHudShowAdvised,
	TEXT("Show the platform's currently advised write rate as a dull yellow line across the bytes/ops graphs."));

static bool GPlatformWriteHudShowUntracked = true;
static FAutoConsoleVariableRef CVarPlatformWriteHudShowUntracked(
	TEXT("PlatformWrite.Hud.ShowUntracked"),
	GPlatformWriteHudShowUntracked,
	TEXT("Show an Untracked segment on each bar for platform-wide bytes/ops written that aren't attributed to any known subscriber."));

static bool GPlatformWriteHudShowAverage = false;
static FAutoConsoleVariableRef CVarPlatformWriteHudShowAverage(
	TEXT("PlatformWrite.Hud.ShowAverage"),
	GPlatformWriteHudShowAverage,
	TEXT("Show a green line at the average total across the graph's visible minutes."));


FPlatformWriteMonitorHud::FPlatformWriteMonitorHud()
{
	DebugDrawDelegateHandle = UDebugDrawService::Register(TEXT("Game"), FDebugDrawDelegate::CreateRaw(this, &FPlatformWriteMonitorHud::OnDebugDraw));
}


FPlatformWriteMonitorHud::~FPlatformWriteMonitorHud()
{
	UDebugDrawService::Unregister(DebugDrawDelegateHandle);
}


void FPlatformWriteMonitorHud::OnDebugDraw(UCanvas* Canvas, APlayerController*)
{
	OnDraw(Canvas);
}


void FPlatformWriteMonitorHud::OnDraw(UCanvas* Canvas)
{
	if (!GPlatformWriteShowDebugHud)
	{
		return;
	}

	const FPlatformWriteInfo Info = IPlatformWriteMonitorModule::Get().GetLatestWriteInfo();

	const bool bShowBytesGraph = (GPlatformWriteHudShowGraphs & 1) != 0 && (Info.ByteLimit != 0); // bytes not tracked on this platform -> nothing to show
	const bool bShowOpsGraph   = (GPlatformWriteHudShowGraphs & 2) != 0 && (Info.OpsLimit != 0);  // ops not tracked on this platform -> nothing to show
	if (!bShowBytesGraph && !bShowOpsGraph)
	{
		return;
	}

	IPlatformWriteMonitorModule::FDebugInfo DebugInfo;
	IPlatformWriteMonitorModule::Get().GetDebugInfo(DebugInfo);
	const TArray<IPlatformWriteMonitorModule::FSubscriberDebugInfo>& Subscribers = DebugInfo.Subscribers;

	TArray<FStackedSlot> BytesSlots, OpsSlots;
	uint64 BytesPeak = 0, OpsPeak = 0;
	if (bShowBytesGraph)
	{
		BuildStackedSlots(Subscribers, /*bBytes=*/true, BytesSlots, BytesPeak);
	}
	if (bShowOpsGraph)
	{
		BuildStackedSlots(Subscribers, /*bBytes=*/false, OpsSlots, OpsPeak);
	}

	bool bAnyUntracked = false;
	if (GPlatformWriteHudShowUntracked)
	{
		if (bShowBytesGraph)
		{
			bAnyUntracked |= AddUntrackedSegments(BytesSlots, DebugInfo.TotalPerMinuteHistory, /*bBytes=*/true, BytesPeak);
		}
		if (bShowOpsGraph)
		{
			bAnyUntracked |= AddUntrackedSegments(OpsSlots, DebugInfo.TotalPerMinuteHistory, /*bBytes=*/false, OpsPeak);
		}
	}

	// The platform's raw hard limit as a per-minute rate (ByteLimit/OpsLimit spread across WindowMS)
	const double WindowMinutes = (Info.WindowMS > 0) ? double(Info.WindowMS) / 60000.0 : 0.0;
	const double HardLimitBytesPerMinute = (WindowMinutes > 0.0) ? double(Info.ByteLimit) / WindowMinutes : 0.0;
	const double HardLimitOpsPerMinute   = (WindowMinutes > 0.0) ? double(Info.OpsLimit)  / WindowMinutes : 0.0;

	// The currently advised (throttled) rate, already pulled below the hard limit as usage nears exhaustion.
	const double AdvisedBytesPerMinute = (Info.AdvisedBytesPerSec != MAX_uint64) ? double(Info.AdvisedBytesPerSec) * 60.0 : 0.0;
	const double AdvisedOpsPerMinute   = double(Info.AdvisedOpsPerMin);

	// Y-axis max: whichever is larger, the historical peak or 1.5x the limit, so the red line has headroom above it.
	const uint64 BytesScaleReference = (HardLimitBytesPerMinute > 0.0) ? uint64(HardLimitBytesPerMinute * 1.5) : 0;
	const uint32 ScaleMaxBytes = uint32(FMath::Min<uint64>(FMath::Max(BytesPeak, BytesScaleReference), MAX_uint32));

	const uint64 OpsScaleReference = (HardLimitOpsPerMinute > 0.0) ? uint64(HardLimitOpsPerMinute * 1.5) : 0;
	const uint32 ScaleMaxOps = uint32(FMath::Min<uint64>(FMath::Max(OpsPeak, OpsScaleReference), MAX_uint32));

	// legend: every subscriber contributing to at least one visible minute, sorted for stable presentation
	TArray<FString> LegendNames;
	for (const IPlatformWriteMonitorModule::FSubscriberDebugInfo& Subscriber : Subscribers)
	{
		for (const IPlatformWriteMonitorModule::FMinuteSample& Sample : Subscriber.PerMinuteHistory)
		{
			if (Sample.BytesWritten > 0 || Sample.OpsCount > 0)
			{
				LegendNames.Add(Subscriber.Name);
				break;
			}
		}
	}
	if (bAnyUntracked)
	{
		LegendNames.Add(TEXT("Untracked"));
	}
	LegendNames.Sort();

	const UFont* Font = GEngine->GetMediumFont();
	const float LineHeight = Font->GetMaxCharHeight();
	const float Padding = 6.0f;
	const float GraphGap = 6.0f;
	const float LabelHeight = LineHeight;
	const float LabelGap = 4.0f;
	const float GraphHeight = 80.0f;
	const float Margin = 30.0f;
	const float BoxWidth = 260.0f;
	const float LegendScale = 0.85f; // still smaller than the main medium-font labels, but readable
	const float LegendRowHeight = FMath::Max(8.0f * LegendScale, LineHeight * LegendScale) + 2.0f;
	const float MinuteMarkerHeight = LineHeight * LegendScale + LabelGap;

	const float GraphInnerWidth = BoxWidth - Padding * 2.0f;

	TArray<TArray<int32>> LegendRows;
	if (LegendNames.Num() > 0)
	{
		WrapLegendEntries(Canvas, Font, LegendScale, GraphInnerWidth, LegendNames, LegendRows);
	}
	const float LegendHeight = LegendRows.Num() > 0 ? (float(LegendRows.Num()) * LegendRowHeight + LabelGap) : 0.0f;

	float BoxHeight = Padding;
	if (bShowBytesGraph)
	{
		BoxHeight += LabelHeight + LabelGap + GraphHeight + MinuteMarkerHeight + GraphGap; 
	}
	if (bShowOpsGraph)
	{
		BoxHeight += LabelHeight + LabelGap + GraphHeight + MinuteMarkerHeight + GraphGap;
	}
	BoxHeight += LegendHeight;
	BoxHeight += Padding;

	const float ViewW = float(Canvas->ClipX);
	const float ViewH = float(Canvas->ClipY);
	const FVector2D BoxPosition = ResolveHudBoxPosition(GPlatformWriteHudPos, ViewW, ViewH, BoxWidth, BoxHeight, Margin);
	const float BoxX = float(BoxPosition.X);
	const float BoxY = float(BoxPosition.Y);

	// hud background panel
	FCanvasTileItem Background(FVector2D(BoxX, BoxY), FVector2D(BoxWidth, BoxHeight), FLinearColor(0.08f, 0.08f, 0.08f, 0.82f));
	Background.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Background);

	// hud border
	DrawTranslucentBox(Canvas, FVector2D(BoxX, BoxY), FVector2D(BoxWidth, BoxHeight), 1.0f, FLinearColor::Black);

	float CursorY = BoxY + Padding;

	if (bShowBytesGraph)
	{
		// current total, in MiB
		DrawBannerLabel(Canvas, Font, FVector2D(BoxX + Padding, CursorY), GraphInnerWidth, 0, FString::Printf(TEXT("MiB: %.1f"), double(BytesPeak > 0 ? BytesSlots.Last().Total : 0) / (1024.0 * 1024.0)), FLinearColor(0.65f, 0.65f, 0.65f, 1.0f));

		// advised rate, in MiB
		if (GPlatformWriteHudShowAdvised)
		{
			DrawBannerLabel(Canvas, Font, FVector2D(BoxX + Padding, CursorY), GraphInnerWidth, 1, FString::Printf(TEXT("Adv: %.1f"), AdvisedBytesPerMinute / (1024.0 * 1024.0)), FLinearColor(0.75f, 0.68f, 0.15f, 0.95f));
		}

		// average total across all slots, in MiB
		if (GPlatformWriteHudShowAverage)
		{
			DrawBannerLabel(Canvas, Font, FVector2D(BoxX + Padding, CursorY), GraphInnerWidth, 2, FString::Printf(TEXT("Avg: %.1f"), ComputeAverageTotal(BytesSlots) / (1024.0 * 1024.0)), FLinearColor(0.25f, 0.95f, 0.25f, 0.95f));
		}

		// hard limit, in MiB
		if (GPlatformWriteHudShowLimit)
		{
			DrawBannerLabel(Canvas, Font, FVector2D(BoxX + Padding, CursorY), GraphInnerWidth, 3, FString::Printf(TEXT("limit %.1f"), HardLimitBytesPerMinute / (1024.0 * 1024.0)), FLinearColor(1.0f, 0.25f, 0.25f, 0.95f));
		}
		CursorY += LabelHeight + LabelGap;

		// stacked bar graph of bytes written per minute
		DrawStackedGraph(Canvas, FVector2D(BoxX + Padding, CursorY), FVector2D(GraphInnerWidth, GraphHeight), BytesSlots, ScaleMaxBytes, HardLimitBytesPerMinute, AdvisedBytesPerMinute);
		CursorY += GraphHeight;

		// minute tick marks under the graph
		DrawMinuteMarkers(Canvas, Font, LegendScale, FVector2D(BoxX + Padding, CursorY), GraphInnerWidth, BytesSlots);
		CursorY += MinuteMarkerHeight + GraphGap;
	}

	if (bShowOpsGraph)
	{
		// current total, in ops
		DrawBannerLabel(Canvas, Font, FVector2D(BoxX + Padding, CursorY), GraphInnerWidth, 0, FString::Printf(TEXT("Ops: %llu"), OpsPeak > 0 ? OpsSlots.Last().Total : 0), FLinearColor(0.65f, 0.65f, 0.65f, 1.0f));

		// advised rate, in ops
		if (GPlatformWriteHudShowAdvised)
		{
			DrawBannerLabel(Canvas, Font, FVector2D(BoxX + Padding, CursorY), GraphInnerWidth, 1, FString::Printf(TEXT("Adv: %.0f"), AdvisedOpsPerMinute), FLinearColor(0.75f, 0.68f, 0.15f, 0.95f));
		}

		// average total across all slots, in ops
		if (GPlatformWriteHudShowAverage)
		{
			DrawBannerLabel(Canvas, Font, FVector2D(BoxX + Padding, CursorY), GraphInnerWidth, 2, FString::Printf(TEXT("Avg: %.0f"), ComputeAverageTotal(OpsSlots)), FLinearColor(0.25f, 0.95f, 0.25f, 0.95f));
		}

		// hard limit, in ops
		if (GPlatformWriteHudShowLimit)
		{
			DrawBannerLabel(Canvas, Font, FVector2D(BoxX + Padding, CursorY), GraphInnerWidth, 3, FString::Printf(TEXT("limit %.0f"), HardLimitOpsPerMinute), FLinearColor(1.0f, 0.25f, 0.25f, 0.95f));
		}
		CursorY += LabelHeight + LabelGap;

		// stacked bar graph of ops written per minute
		DrawStackedGraph(Canvas, FVector2D(BoxX + Padding, CursorY), FVector2D(GraphInnerWidth, GraphHeight), OpsSlots, ScaleMaxOps, HardLimitOpsPerMinute, AdvisedOpsPerMinute);
		CursorY += GraphHeight;

		// minute tick marks under the graph
		DrawMinuteMarkers(Canvas, Font, LegendScale, FVector2D(BoxX + Padding, CursorY), GraphInnerWidth, OpsSlots);
		CursorY += MinuteMarkerHeight + GraphGap;
	}

	// subscriber name/color key
	if (LegendRows.Num() > 0)
	{
		DrawLegend(Canvas, Font, LegendScale, FVector2D(BoxX + Padding, CursorY), LegendNames, LegendRows, LegendRowHeight);
	}
}


void FPlatformWriteMonitorHud::DrawTranslucentLine(UCanvas* Canvas, FVector2D Start, FVector2D End, float Thickness, const FLinearColor& Color)
{
	const FVector2D Min(FMath::Min(Start.X, End.X), FMath::Min(Start.Y, End.Y));
	const FVector2D Size(
		FMath::Max(FMath::Abs(End.X - Start.X), Thickness),
		FMath::Max(FMath::Abs(End.Y - Start.Y), Thickness));

	FCanvasTileItem Line(Min, Size, Color);
	Line.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(Line);
}


void FPlatformWriteMonitorHud::DrawTranslucentBox(UCanvas* Canvas, FVector2D Min, FVector2D Size, float Thickness, const FLinearColor& Color)
{
	const FVector2D Max = Min + Size;
	DrawTranslucentLine(Canvas, FVector2D(Min.X, Min.Y), FVector2D(Max.X, Min.Y), Thickness, Color);
	DrawTranslucentLine(Canvas, FVector2D(Min.X, Max.Y), FVector2D(Max.X, Max.Y), Thickness, Color);
	DrawTranslucentLine(Canvas, FVector2D(Min.X, Min.Y), FVector2D(Min.X, Max.Y), Thickness, Color);
	DrawTranslucentLine(Canvas, FVector2D(Max.X, Min.Y), FVector2D(Max.X, Max.Y), Thickness, Color);
}


double FPlatformWriteMonitorHud::SnapSlotEdgeX(double GraphLeft, double GraphWidth, int32 NumSlots, int32 SlotFromLeft)
{
	return FMath::RoundToDouble(GraphLeft + double(SlotFromLeft) * GraphWidth / double(NumSlots));
}


FVector2D FPlatformWriteMonitorHud::ResolveHudBoxPosition(int32 AnchorPos, float ViewWidth, float ViewHeight, float BoxWidth, float BoxHeight, float Margin)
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


FLinearColor FPlatformWriteMonitorHud::GetSubscriberColor(const FString& SubscriberName)
{
	static const FLinearColor Palette[] = {
		FLinearColor(0.23f, 0.51f, 0.96f, 1.0f), // blue
		FLinearColor(0.55f, 0.36f, 0.96f, 1.0f), // purple
		FLinearColor(0.96f, 0.62f, 0.04f, 1.0f), // gold
		FLinearColor(0.93f, 0.28f, 0.60f, 1.0f), // pink/magenta
		FLinearColor(0.13f, 0.77f, 0.37f, 1.0f), // green
		FLinearColor(0.78f, 0.64f, 0.78f, 1.0f), // lilac
		FLinearColor(0.94f, 0.27f, 0.27f, 1.0f), // red
		FLinearColor(0.94f, 0.35f, 0.15f, 1.0f), // orange
	};

	const uint32 Hash = GetTypeHash(SubscriberName);
	return Palette[Hash % UE_ARRAY_COUNT(Palette)];
}


void FPlatformWriteMonitorHud::BuildStackedSlots(
	TConstArrayView<IPlatformWriteMonitorModule::FSubscriberDebugInfo> Subscribers,
	bool bBytes,
	TArray<FStackedSlot>& OutSlots,
	uint64& OutPeak)
{
	OutSlots.SetNum(IPlatformWriteMonitorModule::DebugHistoryMinutes);
	OutPeak = 0;

	const int64 CurrentMinuteIndex = int64((FPlatformTime::Seconds() - GStartTime) / 60.0);

	for (int32 SlotFromLeft = 0; SlotFromLeft < IPlatformWriteMonitorModule::DebugHistoryMinutes; ++SlotFromLeft)
	{
		const int32 MinuteOffset = IPlatformWriteMonitorModule::DebugHistoryMinutes - 1 - SlotFromLeft; // 0 = current minute, drawn rightmost
		FStackedSlot& Slot = OutSlots[SlotFromLeft];
		Slot.MinuteIndex = CurrentMinuteIndex - MinuteOffset;

		for (const IPlatformWriteMonitorModule::FSubscriberDebugInfo& Subscriber : Subscribers)
		{
			for (const IPlatformWriteMonitorModule::FMinuteSample& Sample : Subscriber.PerMinuteHistory)
			{
				if (Sample.MinuteIndex != Slot.MinuteIndex)
				{
					continue;
				}

				const uint64 Value = bBytes ? Sample.BytesWritten : uint64(Sample.OpsCount);
				if (Value > 0)
				{
					Slot.Segments.Add(FStackedSegment{ GetSubscriberColor(Subscriber.Name), Value });
					Slot.Total += Value;
				}
				break;
			}
		}

		OutPeak = FMath::Max(OutPeak, Slot.Total);
	}
}


bool FPlatformWriteMonitorHud::AddUntrackedSegments(TArray<FStackedSlot>& Slots, TConstArrayView<IPlatformWriteMonitorModule::FMinuteSample> RawHistory, bool bBytes, uint64& OutPeak)
{
	bool bAnyUntracked = false;
	OutPeak = 0;

	for (FStackedSlot& Slot : Slots)
	{
		for (const IPlatformWriteMonitorModule::FMinuteSample& Sample : RawHistory)
		{
			if (Sample.MinuteIndex != Slot.MinuteIndex)
			{
				continue;
			}

			const uint64 RawValue = bBytes ? Sample.BytesWritten : uint64(Sample.OpsCount);
			if (RawValue > Slot.Total)
			{
				const uint64 UntrackedValue = RawValue - Slot.Total;
				Slot.Segments.Add(FStackedSegment{ GetSubscriberColor(TEXT("Untracked")), UntrackedValue });
				Slot.Total += UntrackedValue;
				bAnyUntracked = true;
			}
			break;
		}

		OutPeak = FMath::Max(OutPeak, Slot.Total);
	}

	return bAnyUntracked;
}


double FPlatformWriteMonitorHud::ComputeAverageTotal(TConstArrayView<FStackedSlot> Slots)
{
	uint64 Sum = 0;
	int32 NumElapsedSlots = 0;
	for (const FStackedSlot& Slot : Slots)
	{
		if (Slot.MinuteIndex < 0)
		{
			continue; // predates engine start, don't count it towards the average
		}
		Sum += Slot.Total;
		++NumElapsedSlots;
	}

	if (NumElapsedSlots == 0)
	{
		return 0.0;
	}
	return double(Sum) / double(NumElapsedSlots);
}


void FPlatformWriteMonitorHud::DrawStackedGraphBars(UCanvas* Canvas, FVector2D Origin, FVector2D Size, TConstArrayView<FStackedSlot> Slots, uint32 ScaleMax)
{
	const int32 NumSlots = Slots.Num();
	const double MaxValue = double(FMath::Max(ScaleMax, 1u));

	const double BarSlotWidth = Size.X / NumSlots;
	const double BarFillRatio = 0.85;
	const double BarGap = FMath::Max(1.0, FMath::RoundToDouble(BarSlotWidth * (1.0 - BarFillRatio)));
	const double LeftInset = FMath::FloorToDouble(BarGap * 0.5);
	const double RightInset = BarGap - LeftInset;
	const double Bottom = Origin.Y + Size.Y;

	for (int32 SlotFromLeft = 0; SlotFromLeft < NumSlots; ++SlotFromLeft)
	{
		const FStackedSlot& Slot = Slots[SlotFromLeft];
		if (Slot.Segments.Num() == 0)
		{
			continue;
		}

		const double SlotLeft = SnapSlotEdgeX(Origin.X, Size.X, NumSlots, SlotFromLeft);
		const double SlotRight = SnapSlotEdgeX(Origin.X, Size.X, NumSlots, SlotFromLeft + 1);
		const double BarLeft = SlotLeft + LeftInset;
		const double BarWidth = FMath::Max(1.0, (SlotRight - RightInset) - BarLeft);

		// Slot NumSlots-1 is the current minute (rightmost)
		const float AgeAlphaScale = (SlotFromLeft == NumSlots - 1) ? 1.0f : OldBarAlphaScale;

		double RunningTop = Bottom;
		for (const FStackedSegment& Segment : Slot.Segments)
		{
			const double SegmentHeight = Size.Y * double(Segment.Value) / MaxValue;
			const double SegmentTop = RunningTop - SegmentHeight;

			FLinearColor FadedColor = Segment.Color;
			FadedColor.A *= AgeAlphaScale;

			FCanvasTileItem Bar(FVector2D(BarLeft, SegmentTop), FVector2D(BarWidth, SegmentHeight), FadedColor);
			Bar.BlendMode = SE_BLEND_Translucent;
			Canvas->DrawItem(Bar);

			RunningTop = SegmentTop;
		}
	}
}


void FPlatformWriteMonitorHud::DrawRateLine(UCanvas* Canvas, FVector2D Origin, FVector2D Size, double Value, uint32 ScaleMax, const FLinearColor& Color)
{
	if (Value <= 0.0)
	{
		return;
	}

	const double MaxValue = double(FMath::Max(ScaleMax, 1u));
	const double Y = Origin.Y + Size.Y * (1.0 - FMath::Min(Value / MaxValue, 1.0));
	DrawTranslucentLine(Canvas, FVector2D(Origin.X, Y), FVector2D(Origin.X + Size.X, Y), 1.0f, Color);
}


void FPlatformWriteMonitorHud::DrawBannerLabel(UCanvas* Canvas, const UFont* Font, FVector2D TopRowOrigin, float GraphWidth, int32 QuarterIndex, const FString& Text, const FLinearColor& Color)
{
	const float QuarterWidth = GraphWidth * 0.25f;
	const float QuarterLeft = float(TopRowOrigin.X) + QuarterWidth * float(QuarterIndex);

	float TextWidth = 0.0f, TextHeight = 0.0f;
	Canvas->TextSize(Font, Text, TextWidth, TextHeight);

	FCanvasTextItem Label(FVector2D(QuarterLeft + (QuarterWidth - TextWidth) * 0.5f, TopRowOrigin.Y), FText::FromString(Text), Font, Color);
	Canvas->DrawItem(Label);
}


void FPlatformWriteMonitorHud::DrawStackedGraph(UCanvas* Canvas, FVector2D Origin, FVector2D Size, TConstArrayView<FStackedSlot> Slots, uint32 ScaleMax, double LimitValue, double AdvisedValue)
{
	FCanvasTileItem GraphBg(Origin, Size, FLinearColor(0.03f, 0.05f, 0.05f, 0.85f));
	GraphBg.BlendMode = SE_BLEND_Translucent;
	Canvas->DrawItem(GraphBg);

	DrawTranslucentBox(Canvas, Origin, Size, 1.0f, FLinearColor(0.25f, 0.25f, 0.25f, 0.4f));

	DrawStackedGraphBars(Canvas, Origin, Size, Slots, ScaleMax);

	if (GPlatformWriteHudShowLimit)
	{
		DrawRateLine(Canvas, Origin, Size, LimitValue, ScaleMax, FLinearColor(1.0f, 0.25f, 0.25f, 0.95f));
	}
	if (GPlatformWriteHudShowAdvised)
	{
		DrawRateLine(Canvas, Origin, Size, AdvisedValue, ScaleMax, FLinearColor(0.75f, 0.68f, 0.15f, 0.85f)); // dull yellow
	}
	if (GPlatformWriteHudShowAverage)
	{
		DrawRateLine(Canvas, Origin, Size, ComputeAverageTotal(Slots), ScaleMax, FLinearColor(0.25f, 0.95f, 0.25f, 0.85f)); // green
	}
}


void FPlatformWriteMonitorHud::DrawMinuteMarkers(UCanvas* Canvas, const UFont* Font, float Scale, FVector2D Origin, float GraphWidth, TConstArrayView<FStackedSlot> Slots)
{
	const int32 NumSlots = Slots.Num();
	const FLinearColor LabelColor(0.55f, 0.55f, 0.55f, 1.0f);
	for (int32 SlotFromLeft = 0; SlotFromLeft < NumSlots; ++SlotFromLeft)
	{
		if (Slots[SlotFromLeft].MinuteIndex < 0)
		{
			continue; // predates engine start, leave this slot's tick blank
		}

		const FString LabelText = FString::Printf(TEXT("%d"), int32(Slots[SlotFromLeft].MinuteIndex));

		const double SlotLeft = SnapSlotEdgeX(Origin.X, GraphWidth, NumSlots, SlotFromLeft);
		const double SlotRight = SnapSlotEdgeX(Origin.X, GraphWidth, NumSlots, SlotFromLeft + 1);
		const double SlotCenterX = (SlotLeft + SlotRight) * 0.5;

		float TextWidth = 0.0f, TextHeight = 0.0f;
		Canvas->TextSize(Font, LabelText, TextWidth, TextHeight);

		FCanvasTextItem Label(FVector2D(SlotCenterX - double(TextWidth) * Scale * 0.5, Origin.Y), FText::FromString(LabelText), Font, LabelColor);
		Label.Scale = FVector2D(Scale, Scale);
		Canvas->DrawItem(Label);
	}
}


void FPlatformWriteMonitorHud::WrapLegendEntries(UCanvas* Canvas, const UFont* Font, float Scale, float MaxWidth, TConstArrayView<FString> Names, TArray<TArray<int32>>& OutRows)
{
	const float SwatchSize = 8.0f * Scale;
	const float SwatchGap = 4.0f * Scale;
	const float EntryGap = 12.0f * Scale;

	TArray<int32> CurrentRow;
	float CurrentX = 0.0f;
	for (int32 Index = 0; Index < Names.Num(); ++Index)
	{
		float TextWidth = 0.0f, TextHeight = 0.0f;
		Canvas->TextSize(Font, Names[Index], TextWidth, TextHeight);
		const float EntryWidth = SwatchSize + SwatchGap + TextWidth * Scale;

		if (CurrentRow.Num() > 0 && CurrentX + EntryWidth > MaxWidth)
		{
			OutRows.Add(CurrentRow);
			CurrentRow.Reset();
			CurrentX = 0.0f;
		}

		CurrentRow.Add(Index);
		CurrentX += EntryWidth + EntryGap;
	}
	if (CurrentRow.Num() > 0)
	{
		OutRows.Add(CurrentRow);
	}
}


void FPlatformWriteMonitorHud::DrawLegend(UCanvas* Canvas, const UFont* Font, float Scale, FVector2D TopLeft, TConstArrayView<FString> Names, TConstArrayView<TArray<int32>> Rows, float RowHeight)
{
	const float SwatchSize = 8.0f * Scale;
	const float SwatchGap = 4.0f * Scale;
	const float EntryGap = 12.0f * Scale;

	float RowY = float(TopLeft.Y);
	for (const TArray<int32>& Row : Rows)
	{
		float RowX = float(TopLeft.X);
		for (int32 Index : Row)
		{
			const FLinearColor Color = GetSubscriberColor(Names[Index]);

			FCanvasTileItem Swatch(FVector2D(RowX, RowY + (RowHeight - SwatchSize) * 0.5f), FVector2D(SwatchSize, SwatchSize), Color);
			Swatch.BlendMode = SE_BLEND_Translucent;
			Canvas->DrawItem(Swatch);

			float TextWidth = 0.0f, TextHeight = 0.0f;
			Canvas->TextSize(Font, Names[Index], TextWidth, TextHeight);

			FCanvasTextItem TextItem(FVector2D(RowX + SwatchSize + SwatchGap, RowY), FText::FromString(Names[Index]), Font, FLinearColor::White);
			TextItem.Scale = FVector2D(Scale, Scale);
			Canvas->DrawItem(TextItem);

			RowX += SwatchSize + SwatchGap + TextWidth * Scale + EntryGap;
		}
		RowY += RowHeight;
	}
}

#endif // !UE_BUILD_SHIPPING
