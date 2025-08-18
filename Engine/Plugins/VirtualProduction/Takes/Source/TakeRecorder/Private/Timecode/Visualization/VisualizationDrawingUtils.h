// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SequencerTimeSliderController.h"
#include "Containers/Array.h"
#include "Misc/FrameTime.h"

struct FGeometry;
class FSlateWindowElementList;

namespace UE::TakeRecorder
{
struct FTimecodeHitchData;

struct FScrubRangeToScreen : FSequencerTimeSliderController::FScrubRangeToScreen
{
	const FFrameRate FrameRate;
	
	explicit FScrubRangeToScreen(const FFrameRate& InFrameRate, const TRange<double>& InViewInput, const FVector2D& InWidgetSize)
		: FSequencerTimeSliderController::FScrubRangeToScreen(InViewInput, InWidgetSize)
		, FrameRate(InFrameRate)
	{}

	/** FrameTime -> local Widget Space */
	float FrameToLocalX(const FFrameTime& InFrameTime) const
	{
		const double Seconds = InFrameTime.FrameNumber / FrameRate; 
		return InputToLocalX(Seconds);
	}
};

enum class EHitchDrawFlags : uint8
{
	None = 0,
	
	DrawSkippedTimecodeMarkers = 1 << 0,
	DrawRepeatedTimecodeMarkers = 1 << 1,
	DrawCatchupRanges = 1 << 2,
	
	All = DrawSkippedTimecodeMarkers | DrawRepeatedTimecodeMarkers | DrawCatchupRanges
};
ENUM_CLASS_FLAGS(EHitchDrawFlags);
	
/** Draws the top part (markers, etc.) of InData. */
int32 DrawTimeSliderArea(
	const FTimecodeHitchData& InData, const FScrubRangeToScreen& InRangeToScreen,
	const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 InLayerId,
	EHitchDrawFlags InFlags = EHitchDrawFlags::All
	);
	
/** Draws the bottom part (markers, etc.) of InData. */
int32 DrawTrackArea(
	const FTimecodeHitchData& InData, const FScrubRangeToScreen& InRangeToScreen,
	const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 InLayerId,
	EHitchDrawFlags InFlags = EHitchDrawFlags::All
	);
}
