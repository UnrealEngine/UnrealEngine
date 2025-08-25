// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/Optional.h"
#include "HAL/Platform.h"

namespace UE::TakeRecorder
{
/**
 * Information about which hitch visualization geometry is hovered.
 * Only one of the optionals is set at any time.
 */
struct FHitchHoverInfo
{
	/** Index to the FTimecodeHitchData::SkippedTimecodeMarkers that should be drawn as set. */
	TOptional<int32> SkippedMarkerIndex;
	
	/** Index to the FTimecodeHitchData::RepeatedTimecodeMarkers that should be drawn as set. */
	TOptional<int32> RepeatedMarkerIndex;

	/** Index to the FTimecodeHitchData::RepeatedTimecodeMarkers that should be drawn as hovered. */
	TOptional<int32> CatchupTimeIndex;

	/** Clears the hover state. */
	void Reset()
	{
		SkippedMarkerIndex.Reset();
		RepeatedMarkerIndex.Reset();
		CatchupTimeIndex.Reset();
	}

	/** @return Whether anything is hovered */
	bool IsHovered() const { return SkippedMarkerIndex || RepeatedMarkerIndex || CatchupTimeIndex; }
	/** @return Whether anything is hovered */
	operator bool() const { return IsHovered(); }

	friend bool operator==(const FHitchHoverInfo& Left, const FHitchHoverInfo& Right)
	{
		return Left.SkippedMarkerIndex == Right.SkippedMarkerIndex
			&& Left.RepeatedMarkerIndex == Right.RepeatedMarkerIndex
			&& Left.CatchupTimeIndex == Right.CatchupTimeIndex;
	}

	friend bool operator!=(const FHitchHoverInfo& Left, const FHitchHoverInfo& Right)
	{
		return !(Left == Right);
	}
};
}
