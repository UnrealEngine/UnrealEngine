// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/NameTypes.h"

struct FDynamicWindTracksAssetRow
{
	FName  AssetName;
	uint32 AssetId = 0;
	uint32 Committed = 0;
	uint32 MinCommitted = 0;
	uint32 Peak = INDEX_NONE;
	uint32 Unmet = 0;
	uint64 BoneStateBytes = 0;
};

struct FDynamicWindTracksSpan
{
	uint32 Offset = 0;
	uint32 Size = 0;
	bool bIsCardinal = false;
};

struct FDynamicWindTracksSnapshot
{
	uint32 Capacity = 0;
	uint32 TotalCommitted = 0;
	uint32 TotalUnmet = 0;
	uint32 BoneStateUsed = 0;
	uint32 BoneStateWatermark = 0;
	uint32 BoneStateCardinal = 0;
	uint32 BoneStateBytesPerElement = 0;
	uint32 BoneStateLargestFreeRun = 0;
	uint32 BoneStateFreeRunCount = 0;
	TArray<FDynamicWindTracksSpan> BoneStateSpans;
	TArray<FDynamicWindTracksAssetRow> Rows;
};

namespace DynamicWindTracksHUD
{
	/** Hooks the canvas callback. Called from the module's startup. */
	void Register();

	/** Releases the canvas callback and drops the retained snapshot. */
	void Unregister();

	/** True when the CVar asks for any tier of the readout. The provider checks this before building a
	 *  snapshot so a disabled HUD costs nothing beyond the branch. */
	bool IsEnabled();

	/** Hands the render thread's snapshot over for the game thread to draw. Safe to call every frame. */
	void Publish(FDynamicWindTracksSnapshot&& Snapshot);
}