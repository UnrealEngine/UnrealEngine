// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreGlobals.h"
#include "CoreTypes.h"
#include "EngineDefines.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"

class FCanvas;
class UFont;

namespace UE::StatsHUD
{
	/** UFont::GetStringSize for text of the stats HUD. Measures from the glyph table when InCanvas is the canvas DrawStatsHUD draws to. */
	int32 GetStringSize(const FCanvas* InCanvas, const UFont* InFont, const TCHAR* Text);
}

#if UE_ENABLE_STATS_HUD

/**
 * Reserves room in the text batches of the stats HUD once per frame, from what DrawStatsHUD drew on the previous frame.
 * Used only for text drawn to the canvas that DrawStatsHUD marks (FCanvas::IsDrawingStatsHUD). Game thread only.
 */
struct FStatsHUDTextReserve
{
	/** Largest reserve of one batch, in vertices. */
	static constexpr int32 MaxNumVerticesExpected = 16384;
	/** Number of text batches tracked per frame. Further batches get no reserve. */
	static constexpr int32 MaxNumBatches = 4;

	/** True between Begin and End. Used by asserts only. */
	bool bActive = false;
	/** Value of stats.HUD.GlyphTable for the current DrawStatsHUD call. */
	bool bUseGlyphTable = true;
	/** Number of calls to Begin. Identifies the current DrawStatsHUD call. */
	uint32 FrameSerial = 0;
	/** Index of the current batch, counted from the first text batch of the frame. */
	int32 BatchIndex = INDEX_NONE;
	/** The current batch. Only compared. */
	const void* Batch = nullptr;
	/** Number of text vertices drawn into each batch on the previous frame. */
	int32 NumVerticesExpected[MaxNumBatches] = {};
	/** Number of text vertices drawn into each batch so far this frame. */
	int32 NumVerticesDrawn[MaxNumBatches] = {};

	void Begin()
	{
		check(IsInGameThread());
		bActive = true;
		++FrameSerial;
		BatchIndex = INDEX_NONE;
		Batch = nullptr;
		for (int32& NumVertices : NumVerticesDrawn)
		{
			NumVertices = 0;
		}
	}

	void End()
	{
		check(IsInGameThread());
		bActive = false;
		Batch = nullptr;
		for (int32 Index = 0; Index < MaxNumBatches; ++Index)
		{
			NumVerticesExpected[Index] = FMath::Min(NumVerticesDrawn[Index], MaxNumVerticesExpected);
		}
	}

	/**
	 * Counts the vertices a string is about to add to a batch.
	 * @return the number of vertices to reserve in the batch, this string included, or 0 to reserve as for any other text.
	 */
	int32 GetNumVerticesStillExpected(const void* InBatch, int32 NumVerticesForString)
	{
		if (InBatch != Batch)
		{
			Batch = InBatch;
			++BatchIndex;
		}
		if (BatchIndex >= MaxNumBatches)
		{
			return 0;
		}
		const int32 NumVerticesStillExpected = NumVerticesExpected[BatchIndex] - NumVerticesDrawn[BatchIndex];
		NumVerticesDrawn[BatchIndex] += NumVerticesForString;
		return NumVerticesStillExpected > NumVerticesForString ? NumVerticesStillExpected : 0;
	}

	/** Undoes the count of the last call to GetNumVerticesStillExpected, for a string that was not added to the batch. */
	void UncountVertices(int32 NumVerticesForString)
	{
		if (BatchIndex >= 0 && BatchIndex < MaxNumBatches)
		{
			NumVerticesDrawn[BatchIndex] -= NumVerticesForString;
		}
	}
};

extern FStatsHUDTextReserve GStatsHUDTextReserve;

#endif // UE_ENABLE_STATS_HUD
