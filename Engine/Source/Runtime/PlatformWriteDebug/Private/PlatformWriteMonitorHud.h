// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Debug/DebugDrawerHandle.h"
#include "Delegates/IDelegateInstance.h"
#include "PlatformWriteMonitorModule.h"

#if !UE_BUILD_SHIPPING

class UCanvas;
class UFont;
class APlayerController;

class FPlatformWriteMonitorHud
{
public:
	FPlatformWriteMonitorHud();
	~FPlatformWriteMonitorHud();

private:
	// Draws the hud into the supplied debug canvas.
	void OnDraw(UCanvas* Canvas);

	// UDebugDrawService callback.
	void OnDebugDraw(UCanvas* Canvas, APlayerController* PlayerController);

	// One subscriber's color-coded contribution to a single minute slot.
	struct FStackedSegment
	{
		FLinearColor Color;
		uint64 Value = 0;
	};

	// One minute-wide slot of the stacked bar graph: every subscriber's contribution to that minute, bottom-up.
	struct FStackedSlot
	{
		int64 MinuteIndex = INDEX_NONE;
		TArray<FStackedSegment> Segments;
		uint64 Total = 0;
	};

	static void DrawTranslucentLine(UCanvas* Canvas, FVector2D Start, FVector2D End, float Thickness, const FLinearColor& Color);
	static void DrawTranslucentBox(UCanvas* Canvas, FVector2D Min, FVector2D Size, float Thickness, const FLinearColor& Color);
	static double SnapSlotEdgeX(double GraphLeft, double GraphWidth, int32 NumSlots, int32 SlotFromLeft);
	static FVector2D ResolveHudBoxPosition(int32 AnchorPos, float ViewWidth, float ViewHeight, float BoxWidth, float BoxHeight, float Margin);
	static FLinearColor GetSubscriberColor(const FString& SubscriberName);
	static void BuildStackedSlots(TConstArrayView<IPlatformWriteMonitorModule::FSubscriberDebugInfo> Subscribers, bool bBytes, TArray<FStackedSlot>& OutSlots, uint64& OutPeak);
	static bool AddUntrackedSegments(TArray<FStackedSlot>& Slots, TConstArrayView<IPlatformWriteMonitorModule::FMinuteSample> RawHistory, bool bBytes, uint64& OutPeak);
	static double ComputeAverageTotal(TConstArrayView<FStackedSlot> Slots);
	static void DrawStackedGraphBars(UCanvas* Canvas, FVector2D Origin, FVector2D Size, TConstArrayView<FStackedSlot> Slots, uint32 ScaleMax);
	static void DrawRateLine(UCanvas* Canvas, FVector2D Origin, FVector2D Size, double Value, uint32 ScaleMax, const FLinearColor& Color);
	static void DrawBannerLabel(UCanvas* Canvas, const UFont* Font, FVector2D TopRowOrigin, float GraphWidth, int32 QuarterIndex, const FString& Text, const FLinearColor& Color);
	static void DrawStackedGraph(UCanvas* Canvas, FVector2D Origin, FVector2D Size, TConstArrayView<FStackedSlot> Slots, uint32 ScaleMax, double LimitValue, double AdvisedValue);
	static void DrawMinuteMarkers(UCanvas* Canvas, const UFont* Font, float Scale, FVector2D Origin, float GraphWidth, TConstArrayView<FStackedSlot> Slots);
	static void WrapLegendEntries(UCanvas* Canvas, const UFont* Font, float Scale, float MaxWidth, TConstArrayView<FString> Names, TArray<TArray<int32>>& OutRows);
	static void DrawLegend(UCanvas* Canvas, const UFont* Font, float Scale, FVector2D TopLeft, TConstArrayView<FString> Names, TConstArrayView<TArray<int32>> Rows, float RowHeight);

	// Alpha applied to every bar except the newest (rightmost) minute which is drawn at full alpha.
	static constexpr float OldBarAlphaScale = 0.85f;

	FDebugDrawerHandle DebugDrawDelegateHandle;
};

#endif // !UE_BUILD_SHIPPING
