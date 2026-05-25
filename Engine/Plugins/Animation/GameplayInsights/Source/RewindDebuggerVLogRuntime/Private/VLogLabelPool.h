// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VisualLogger/VisualLoggerDefines.h"

#if UE_DEBUG_RENDERING_ENABLED

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "DebugDraw.h"
#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "Templates/Tuple.h"

#include <atomic>

namespace UE::RewindDebugger::VLog
{

/**
 * One pending label entry in the FLabelPool.
 *
 * Description is captured inline (no FString, no heap) so the sink hot path is allocation-free.
 * Strings longer than InlineDescriptionMax-1 are truncated.
 */
struct FLabelEntry
{
	// Anchor formula matches the replay-side FVisualLogEntryRenderer per shape.
	FVector WorldLocation = FVector::ZeroVector;
	FColor Color = FColor::White;
	int32 DescriptionLen = 0;
	// Per-entry footprint depends on TCHAR width: 512 B on Windows (TCHAR = wchar_t = 2 B), 1024 B on Linux (TCHAR = wchar_t = 4 B).
	// Sizing notes in VLogLabelPool.cpp ("~528 B each") use the Windows figure.
	static constexpr int32 InlineDescriptionMax = 256;
	TCHAR Description[InlineDescriptionMax] = {};
};

/**
 * Lock-free label pool for the FVisualLogger immediate-render path. Mirrors UE::DebugDraw::FLinePool.
 *
 * Per-frame lifecycle:
 *
 * Add() (sink hot path, any thread):
 *   - Reserves a slot via atomic fetch_add and memcpys the description inline.
 *
 * EndFrameSnapshot() (game thread):
 *   - Cull pipeline: distance sanity guard, frustum cull, top-N keep-nearest. The frustum cull prevents behind-camera labels
 *     from starving visible far labels out of the top-N cap.
 *   - WriteCursor reset deferred to DrainViaShaderText (Staging holds indices into Storage).
 *
 * DrainViaShaderText() (game thread):
 *   - Emits each survivor via UE::DebugDraw::Text.
 *
 * AutoGrowIfNeeded() (game thread, after Drain):
 *   - Called by the runtime module when the previous EndFrameSnapshot reported overflow. Resizes Storage to fit demand
 *     up to MaxPoolSize; idempotent if no growth is needed. Must run after Drain (Staging indices into Storage must be done).
 */
class FLabelPool
{
public:
	void Init(int32 MaxLabels);
	void Reset();

	/**
	 * Sink hot path. Thread-safe. Description is copied inline.
	 * FrustumCullPolicy=Skip tells EndFrameSnapshot and UE::DebugDraw::Text to bypass their own IsInFrustum check for this entry,
	 * sidestepping CaptureFrameContext's racing publish from multiple view families.
	 * Use when the caller has already filtered against a known-correct view (e.g. an editor canvas's FSceneView).
	 */
	void Add(const FVector& WorldLocation, const FColor& Color, FStringView Description, DebugDraw::EFrustumCullPolicy FrustumCullPolicy = DebugDraw::EFrustumCullPolicy::Apply);

	/**
	 * MaxLabelsKept <= 0 disables the top-N cap.
	 * FrameContext.TextMaxDistance <= 0 disables the distance guard.
	 * FrameContext is a single acquire-load snapshot of the view origin / frustum / text knobs so distance + frustum culls operate on the same RT publish.
	 * Entries added with EFrustumCullPolicy::Skip bypass the IsInFrustum check but still compete for the top-N cap.
	 * bOutOverflowed reports and consumes the over-cap flag from the previous frame.
	 */
	void EndFrameSnapshot(const DebugDraw::FFrameContext& FrameContext,
		int32 MaxLabelsKept,
		bool& bOutOverflowed);

	/**
	 * Owns the WriteCursor reset that EndFrameSnapshot deferred.
	 * ScreenSizePx selects the body text height; 9 px matches GEngine->GetSmallFont().
	 */
	void DrainViaShaderText(float ScreenSizePx = 9.0f);

	/**
	 * Grows Storage to fit ObservedDemand if it currently overflows.
	 * Clamped to MaxPoolSize.
	 * @return the new capacity, or 0 if no growth was needed.
 	 * @note Must run AFTER DrainViaShaderText (Storage indices in Staging must be done).
	 */
	int32 AutoGrowIfNeeded(int32 ObservedDemand);

	int32 GetLastFrameDemand() const
	{
		return LastFrameDemand;
	}

	int32 GetLastFrameKept() const
	{
		// Captured in EndFrameSnapshot; Staging.Num() here would always read 0 (DrainViaShaderText resets it before the OnEndFrame caller reads stats).
		return LastFrameKept;
	}

	int32 GetCapacity() const
	{
		return Storage.Num();
	}

private:
	TArray<FLabelEntry> Storage;

	/**
	 * Parallel to Storage.
	 * Non-zero means the producer pre-culled this entry; EndFrameSnapshot and UE::DebugDraw::Text skip their IsInFrustum check for it.
	 * Cleared alongside WriteCursor in DrainViaShaderText so recycled slots don't carry a stale flag into the next frame.
	 * Stored out-of-band rather than as a field on FLabelEntry; rationale documented in VLogLabelPool.cpp.
	 */
	TArray<uint8> PreCulledFlags;

	/** WriteCursor anchors a cache line; bOverflowed sits on the same line (rarely written, no real false sharing). */
	alignas(PLATFORM_CACHE_LINE_SIZE) std::atomic<int32> WriteCursor{ 0 };
	std::atomic<int32> bOverflowed{ 0 };

	/** (DistSq, StorageIndex) pairs so the sort moves 16 B records instead of full FLabelEntry copies. */
	TArray<TPair<double, int32>> Staging;

	int32 LastFrameDemand = 0;

	/** Survivor count captured at the end of EndFrameSnapshot. Reported to GetLastFrameKept after DrainViaShaderText resets Staging. */
	int32 LastFrameKept = 0;
};

/** Shared by the CVar registration and the runtime-module fallback so the two cannot drift. */
inline constexpr int32 GDefaultMaxLabelSlots = 8192;

FLabelPool& GetLabelPool();

/** Returns true if vislog.LabelPool.LogStats is non-zero. Reads the module-private CVar-bound int directly; no IConsoleManager lookup. */
bool IsLabelPoolLogStatsEnabled();

} // UE::RewindDebugger::VLog

#endif // UE_DEBUG_RENDERING_ENABLED
