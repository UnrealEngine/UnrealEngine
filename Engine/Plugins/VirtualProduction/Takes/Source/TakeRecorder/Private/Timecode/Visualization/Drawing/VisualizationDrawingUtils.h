// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EHitchDrawFlags.h"
#include "HAL/Platform.h"
#include "Math/Vector2D.h"

struct FGeometry;
class FSlateWindowElementList;

namespace UE::TakeRecorder
{
struct FHitchHoverInfo;
struct FScrubRangeToScreen;
struct FTimecodeHitchData;
	
/** Draws the top part (markers, etc.) of InData. */
int32 DrawTimeSliderArea(
	const FTimecodeHitchData& InData, const FHitchHoverInfo& InHoverInfo, const FScrubRangeToScreen& InRangeToScreen,
	const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 InLayerId,
	EHitchDrawFlags InFlags = EHitchDrawFlags::All
	);
	
/** Draws the bottom part (markers, etc.) of InData. */
int32 DrawTrackArea(
	const FTimecodeHitchData& InData, const FHitchHoverInfo& InHoverInfo, const FScrubRangeToScreen& InRangeToScreen,
	const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 InLayerId,
	EHitchDrawFlags InFlags = EHitchDrawFlags::All
	);


/** Determines the hovered geometry in the time slider area. */
FHitchHoverInfo ComputeHoverStateForTimeSliderArea(
	const FVector2f& InAbsoluteCursorPos,
	const FTimecodeHitchData& InData, const FScrubRangeToScreen& InRangeToScreen,
	const FGeometry& InAllottedGeometry, EHitchDrawFlags InFlags = EHitchDrawFlags::All
	);
}
