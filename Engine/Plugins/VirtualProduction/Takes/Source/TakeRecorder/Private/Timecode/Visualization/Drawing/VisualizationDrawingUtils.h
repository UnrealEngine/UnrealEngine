// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EHitchDrawFlags.h"
#include "HAL/Platform.h"

struct FGeometry;
class FSlateWindowElementList;

namespace UE::TakeRecorder
{
struct FScrubRangeToScreen;
struct FTimecodeHitchData;
	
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
