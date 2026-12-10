// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Hash/ShaderHash.h"

struct FShaderPreloadMiss
{
	FShaderHash ShaderMapHash;
	FShaderHash ShaderHash;
	/** Wall time at least one thread waited for this shader: threads waiting on the same read count once, later reads add up. */
	float TotalWaitMs = 0.0f;
	/** Part of TotalWaitMs that may have stalled a frame (see FAllowPreloadWaitScope). */
	float CritWaitMs = 0.0f;
	/** True if CreateShader started the read itself for any recorded wait: nothing preloaded the shader, or an earlier read failed. */
	bool bCold = false;
};

struct FShaderPreloadMissStats
{
	/** Sorted by CritWaitMs, then TotalWaitMs, descending. */
	TArray<FShaderPreloadMiss> Misses;
	uint32 NumWaits = 0;
	uint32 NumColdWaits = 0;
	/** Part of NumWaits that may have stalled a frame (see FAllowPreloadWaitScope). */
	uint32 NumCritWaits = 0;
	/** Wall time at least one thread waited for a shader preload: overlapping waits count once. */
	float TotalWaitMs = 0.0f;
	/** Part of TotalWaitMs that may have stalled a frame (see FAllowPreloadWaitScope). */
	float CritWaitMs = 0.0f;
	float MaxWaitMs = 0.0f;
	/** Misses left out because the table was full: new ones not worse than any entry, and entries replaced by worse ones. */
	uint32 NumDroppedMisses = 0;
	/** r.ShaderCodeLibrary.PreloadMissStats is on. */
	bool bEnabled = false;
};

namespace UE::ShaderLibrary
{
	/**
	 * Snapshot of the stats recorded while r.ShaderCodeLibrary.PreloadMissStats is on, since the last call with bReset, which then clears them.
	 * Misses only list shaders created through shader maps. TotalWaitMs counts overlapping waits on different shaders once,
	 * so it can be smaller or larger than the sum of the misses. Misses holds the worst MaxMisses entries, sorted; none if MaxMisses <= 0.
	 */
	RENDERCORE_API void GetShaderPreloadMissStats(FShaderPreloadMissStats& OutStats, int32 MaxMisses, bool bReset);

	/** Merges Stats into Total, e.g. to sum several GetShaderPreloadMissStats windows: counters add up, misses are merged by shader map and shader hash and the worst ones are kept like the tracked table, the rest counted in NumDroppedMisses. */
	RENDERCORE_API void MergeShaderPreloadMissStats(FShaderPreloadMissStats& Total, const FShaderPreloadMissStats& Stats);

	/**
	 * Marks work that nothing on the frame waits for, such as PSO precache collection tasks. A shader preload wait counts as
	 * critical (it may stall a frame) unless it happens inside this scope or on the async loading thread or its parallel tasks. Waits inside the scope still
	 * count in the totals and the miss list, but they don't log the blocking wait warning.
	 * Loading-thread waits stay non-critical even while the game thread blocks on them in FlushAsyncLoading, so a flush undercounts critical time.
	 */
	class FAllowPreloadWaitScope
	{
	public:
		RENDERCORE_API FAllowPreloadWaitScope();
		RENDERCORE_API ~FAllowPreloadWaitScope();

		FAllowPreloadWaitScope(const FAllowPreloadWaitScope&) = delete;
		FAllowPreloadWaitScope& operator=(const FAllowPreloadWaitScope&) = delete;
	};
}
