// Copyright Epic Games, Inc. All Rights Reserved.

#include "VisualizationDrawingUtils.h"

#include "Misc/FrameTime.h"
#include "Rendering/DrawElementTypes.h"
#include "ScrubRangeToScreen.h"
#include "TakeRecorderStyle.h"
#include "Timecode/Visualization/HitchAnalysis.h"

namespace UE::TakeRecorder
{
namespace Private
{
const FVector2f MarkerBrushOffset{ 4.f, 4.f };
	
struct FDrawArgs
{
	const FScrubRangeToScreen& RangeToScreen;
	const FGeometry& AllottedGeometry;
	int32 LayerId;
	
	FSlateWindowElementList& OutDrawElements;

	explicit FDrawArgs(const FScrubRangeToScreen& RangeToScreen, const FGeometry& AllottedGeometry, int32 LayerId, FSlateWindowElementList& OutDrawElements)
		: RangeToScreen(RangeToScreen)
		, AllottedGeometry(AllottedGeometry)
		, LayerId(LayerId)
		, OutDrawElements(OutDrawElements)
	{}
};

static FGeometry MakeMarkerIconGeometry(
	const FFrameTime& InTime, const FScrubRangeToScreen& InRangeToScreen, const FGeometry& InAllottedGeometry
	)
{
	const float MarkerPos = InRangeToScreen.FrameToLocalX(InTime);
	const FVector2f Position = FVector2f(MarkerPos, 0) + MarkerBrushOffset;
	const FSlateBrush* Brush = FTakeRecorderStyle::Get().GetBrush("Hitching.MarkerWarningBrush");
	const FVector2f Size = Brush->GetImageSize();
	return InAllottedGeometry.MakeChild(Size, FSlateLayoutTransform(Position));
}

/**
 * @return The frame at which to paint the range's right vertical line.
 * 
 * The line should be drawn at the beginning of the first frame after the range. Suppose we had a catchup range consisting of a single frame.
 * Then StartTime and EndTime would be equal ... we wouldn't want to draw the left and right vertical lines at the same spot, i.e. a single line.
 */
static FFrameTime GetCatchupRangeLastVerticalLineFrame(const FCatchupTimeRange& InTimeRange)
{
	return InTimeRange.FirstOkFrame ? *InTimeRange.FirstOkFrame : InTimeRange.EndTime;
}

static FGeometry MakeCatchupZoneGeometry(
	const FCatchupTimeRange& InTimeRange, const FScrubRangeToScreen& InRangeToScreen, const FGeometry& InAllottedGeometry
	)
{
	const float Left = InRangeToScreen.FrameToLocalX(InTimeRange.StartTime);
	const float Right = InRangeToScreen.FrameToLocalX(GetCatchupRangeLastVerticalLineFrame(InTimeRange));
	const FVector2f Position(Left, 0);
	const FVector2f Size(Right - Left, InAllottedGeometry.GetLocalSize().Y);
	return InAllottedGeometry.MakeChild(Size, FSlateLayoutTransform(Position));
}
	
static void DrawVerticalLine(
	const FFrameTime& InFrameTime, const FDrawArgs& InDrawArgs,
	const FLinearColor& InColor
	)
{
	const float LinePos = InDrawArgs.RangeToScreen.FrameToLocalX(InFrameTime);
	
	TArray<FVector2D> LinePoints;
	LinePoints.AddUninitialized(2);
	LinePoints[0] = FVector2D(LinePos, 0.0f);
	LinePoints[1] = FVector2D(LinePos, FMath::FloorToFloat(InDrawArgs.AllottedGeometry.Size.Y));

	// Avoid painting over the tree view on the left, or the dockable tabs on the right.
	const bool bOutOfBounds = LinePos < 0.f || LinePos >= InDrawArgs.AllottedGeometry.Size.X;
	if (bOutOfBounds)
	{
		return;
	}
	
	FSlateDrawElement::MakeLines(
		InDrawArgs.OutDrawElements,
		InDrawArgs.LayerId,
		InDrawArgs.AllottedGeometry.ToPaintGeometry(),
		LinePoints,
		ESlateDrawEffect::None,
		InColor,
		false,
		1.f
	);
}
	
static void DrawVerticalLines(TConstArrayView<FSkippedTimecodeMarker> InMarkers, const FDrawArgs& InDrawArgs)
{
	const FLinearColor& Color = FTakeRecorderStyle::Get().GetColor("Hitching.ErrorColor");
	for (const FSkippedTimecodeMarker& Marker : InMarkers)
	{
		DrawVerticalLine(Marker.Frame, InDrawArgs, Color);
	}
}

static void DrawVerticalLines(TConstArrayView<FCatchupTimeRange> InTimes, const FDrawArgs& InDrawArgs)
{
	const FLinearColor& Color = FTakeRecorderStyle::Get().GetColor("Hitching.WarningColor");
	for (const FCatchupTimeRange& CatchupRange : InTimes)
	{
		DrawVerticalLine(CatchupRange.StartTime, InDrawArgs, Color);
		DrawVerticalLine(GetCatchupRangeLastVerticalLineFrame(CatchupRange), InDrawArgs, Color);
	}
}
	
static void DrawMarkerWarningIcons(TConstArrayView<FSkippedTimecodeMarker> InMarkers, const FDrawArgs& InDrawArgs)
{
	for (const FSkippedTimecodeMarker& Marker : InMarkers)
	{
		const FSlateBrush* Brush = FTakeRecorderStyle::Get().GetBrush("Hitching.MarkerWarningBrush");
		FSlateDrawElement::MakeBox(
			InDrawArgs.OutDrawElements,
			InDrawArgs.LayerId,
			MakeMarkerIconGeometry(Marker.Frame, InDrawArgs.RangeToScreen, InDrawArgs.AllottedGeometry).ToPaintGeometry(),
			Brush,
			ESlateDrawEffect::None,
			FTakeRecorderStyle::Get().GetColor("Hitching.ErrorColor")
			);
	}
}

static void DrawCatchupZones(TConstArrayView<FCatchupTimeRange> InTimes, const FDrawArgs& InDrawArgs)
{
	for (const FCatchupTimeRange& CatchupRange : InTimes)
	{
		FSlateDrawElement::MakeBox(
			InDrawArgs.OutDrawElements,
			InDrawArgs.LayerId,
			MakeCatchupZoneGeometry(CatchupRange, InDrawArgs.RangeToScreen, InDrawArgs.AllottedGeometry).ToPaintGeometry(),
			FTakeRecorderStyle::Get().GetBrush("Hitching.CatchUpZoneBrush"),
			ESlateDrawEffect::None,
			FTakeRecorderStyle::Get().GetColor("Hitching.WarningColor")
			);
	}
}
}
	
int32 DrawTimeSliderArea(
	const FTimecodeHitchData& InData, const FScrubRangeToScreen& InRangeToScreen,
	const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 InLayerId,
	EHitchDrawFlags InFlags
	)
{
	using namespace Private;
	const FDrawArgs InDrawArgs(InRangeToScreen, InAllottedGeometry, InLayerId, OutDrawElements);
	
	if (EnumHasAnyFlags(InFlags, EHitchDrawFlags::DrawCatchupRanges))
	{
		DrawVerticalLines(InData.CatchupTimes, InDrawArgs);
		DrawCatchupZones(InData.CatchupTimes, InDrawArgs);
	}

	if (EnumHasAnyFlags(InFlags, EHitchDrawFlags::DrawSkippedTimecodeMarkers))
	{
		DrawVerticalLines(InData.SkippedTimecodeMarkers, InDrawArgs);
		DrawMarkerWarningIcons(InData.SkippedTimecodeMarkers, InDrawArgs);
	}
	
	if (EnumHasAnyFlags(InFlags, EHitchDrawFlags::DrawRepeatedTimecodeMarkers))
	{
		DrawVerticalLines(InData.RepeatedTimecodeMarkers, InDrawArgs);
		DrawMarkerWarningIcons(InData.RepeatedTimecodeMarkers, InDrawArgs);
	}
	
	return InLayerId + 1;
}

int32 DrawTrackArea(
	const FTimecodeHitchData& InData, const FScrubRangeToScreen& InRangeToScreen,
	const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 InLayerId,
	EHitchDrawFlags InFlags
	)
{
	using namespace Private;
	const FDrawArgs InDrawArgs(InRangeToScreen, InAllottedGeometry, InLayerId, OutDrawElements);
	
	if (EnumHasAnyFlags(InFlags, EHitchDrawFlags::DrawCatchupRanges))
	{
		DrawVerticalLines(InData.CatchupTimes, InDrawArgs);
	}
	
	if (EnumHasAnyFlags(InFlags, EHitchDrawFlags::DrawSkippedTimecodeMarkers))
	{
		DrawVerticalLines(InData.SkippedTimecodeMarkers, InDrawArgs);
	}

	if (EnumHasAnyFlags(InFlags, EHitchDrawFlags::DrawRepeatedTimecodeMarkers))
	{
		DrawVerticalLines(InData.RepeatedTimecodeMarkers, InDrawArgs);
	}
	
	return InLayerId + 1;
}
}
