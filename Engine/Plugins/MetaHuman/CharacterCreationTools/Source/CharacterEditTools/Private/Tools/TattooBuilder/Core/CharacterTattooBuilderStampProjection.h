// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "Internationalization/Text.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Tools/TattooBuilder/Compositor/ICharacterTattooBuilderCompositor.h"

struct FCharacterTattooBuilderLayer;
struct FCharacterTattooBuilderSkinSnapshot;
struct FCharacterTattooBuilderStamp;

/** Prototype Patch, split per surface (multi_surface RegionPatch). */
struct FCharacterTattooBuilderProjectedPatch
{
	/** Index = snapshot surface; null = none. */
	TArray<TSharedPtr<const FCharacterTattooBuilderStampPatch>> PerSurface;
	/** Per surface (GPU mode input). */
	TArray<TArray<int32>> ConnectedTriangles;
	/** All clipped candidates (GPU mode input). */
	TSharedPtr<const FCharacterTattooBuilderStampOccluders> Occluders;
	FCharacterTattooBuilderStampProjector Projector;
	/** Retained cache geometry count, including GPU occluder fan triangles. */
	int32 NumTriangles = 0;
};

/** CPU reference of the stamp projection (prototype surface_stamp.project_steps + multi_surface). Stateless; thread-safe. */
class FCharacterTattooBuilderStampProjection
{
public:
	/**
	 * project_steps port on a snapshot. Scope PrimarySurface: only the anchor surface's adjacency (occlusion still uses all).
	 * Errors (prototype texts): "Stamp touches an ambiguous non-manifold surface edge", "Stamp touches an ambiguous body UV0 overlap",
	 * "Stamp touches degenerate rendered skin UV0", "Stamp projection exceeds its geometry budget".
	 * InCancel is polled every 32 candidate faces / 16 triangles (prototype checkpoints).
	 * bInBuildPatches = false skips the per-surface patches; bInExactOcclusion = false skips the occluder subtraction (GPU mode input).
	 */
	static bool Project(const FCharacterTattooBuilderSkinSnapshot& InSnapshot, const FCharacterTattooBuilderLayer& InStampLayer, int32 InMaxTriangles,
		bool bInBuildPatches, bool bInExactOcclusion, TFunctionRef<bool()> InCancel, FCharacterTattooBuilderProjectedPatch& OutPatch, FText& OutError);

	/** Projection identity: geometry fields only (version, size, rotation, depth, min facing, anchor, scope) + snapshot revision (stamp_cache.geometry_key). */
	static FString MakeKey(const FCharacterTattooBuilderStamp& InStamp, const FString& InSnapshotRevision);
};

/** stamp_cache: LRU by key, bounded by entries and triangles; hidden/zero-opacity stamps never insert (test_skin_routing hidden rules). Thread-safe. */
class FCharacterTattooBuilderProjectionCache
{
public:
	/** Hit/miss/eviction counters (Tool.StampCache). */
	struct FStats
	{
		int32 Hits = 0;
		int32 Misses = 0;
		int32 Evictions = 0;
	};

	/** Bounds: at most InMaxEntries patches and InMaxTriangles triangles in total (config Quality.ProjectionCache*). */
	FCharacterTattooBuilderProjectionCache(int32 InMaxEntries, int32 InMaxTriangles);

	/** The cached patch of InKey (refreshes its LRU position), or null (counted as a miss). */
	TSharedPtr<const FCharacterTattooBuilderProjectedPatch> Find(const FString& InKey);

	/** Inserts or replaces InKey, then evicts least recently used entries over the bounds. */
	void Add(const FString& InKey, TSharedPtr<const FCharacterTattooBuilderProjectedPatch> InPatch);

	/** Drops every entry (snapshot change) and keeps the stats. */
	void Reset();

	FStats GetStats() const;

private:
	mutable FCriticalSection Mutex;
	int32 MaxEntries = 32;
	int32 MaxTriangles = 100000;
	/** Most recently used last. */
	TArray<FString> Order;
	TMap<FString, TSharedPtr<const FCharacterTattooBuilderProjectedPatch>> Entries;
	int32 NumTriangles = 0;
	FStats Stats;
};
