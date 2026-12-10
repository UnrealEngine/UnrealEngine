// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "HAL/UnrealMemory.h"

struct UE_EXPERIMENTAL(6.0, "Render asset streaming stats are experimental and the API is subject to change.") FRenderAssetStreamingStats
{
	FRenderAssetStreamingStats() { Reset(); }

	void Reset() { FMemory::Memzero(this, sizeof(FRenderAssetStreamingStats)); }

	void Apply();

	int64 RenderAssetPool;		// Streaming pool size in bytes given by RHI, usally some percentage of available VRAM
	// int64 StreamingPool;
	int64 UsedStreamingPool;	// Estimated memory in bytes the streamer actually use

	int64 SafetyPool;			// Memory margin in bytes we want to left unused
	int64 TemporaryPool;		// Pool size in bytes for staging resources
	int64 StreamingPool;		// Estimated memory in bytes available for streaming after subtracting non-streamable memory and safety pool
	int64 NonStreamingMips;		// Estimated memory in bytes the streamer deemed non-streamable

	int64 RequiredPool;			// Estimated memory in bytes the streamer would use if there was no limit
#if WITH_EDITOR
	int64 RequiredPool_Editor;	// Estimated memory in bytes used by the Editor
#endif
	int64 VisibleMips;			// Estimated memory in bytes used by visible assets
	int64 HiddenMips;			// Estimated memory in bytes used by hidden (e.g. culled by view frustum or occlusion) assets
	int64 ForcedMips;			// Estimated memory in bytes used by forced-fully-load assets
	int64 UnkownRefMips;		// Estimated memory in bytes used by unknown-ref-heuristic assets
	int64 CachedMips;			// Estimated memory in bytes used by the streamer for caching

	int64 WantedMips;			// Estimated memory in bytes would be resident if there was no caching
	int64 NewRequests;			// Estimated memory in bytes required by new requests (TODO)
	int64 PendingRequests;		// Estimated memory in bytes waiting to be loaded for previous requests
	int64 MipIOBandwidth;		// Estimated IO bandwidth in bytes/sec

	int64 OverBudget;			// RequiredPool - StreamingPool

	double Timestamp;			// Last time point these stats are updated in seconds

	volatile int32 CallbacksCycles;
	int32 SetupAsyncTaskCycles;
	int32 UpdateStreamingDataCycles;
	int32 StreamRenderAssetsCycles; // CPU cycles used to process Mip/LOD load and unload requests

	int32 NumStreamedMeshes;	// Number of meshes managed by the streamer
	float AvgNumStreamedLODs;	// Average number of mesh LODs that can be streamed
	float AvgNumResidentLODs;	// Average number of mesh LODs resident
	float AvgNumEvictedLODs;	// Average number of mesh LODs evicted
	int64 StreamedMeshMem;		// Total memory in bytes of mesh LODs that can be streamed
	int64 ResidentMeshMem;		// Total memory in bytes of resident mesh LODs
	int64 EvictedMeshMem;		// Total memory in bytes of evicted mesh LODs

	int32 NumTextures;					// Number of textures managed by the streamer

	int64 VirtualTexturePool;			// Pool size used for virtual texture budget
	int32 NumVirtualTextures;			// Number of virtual textures managed by the streamer
	int64 RequiredVirtualTexturePool;	// Estimated memory in bytes the streamer would use if there was no limit
	int64 UsedVirtualTexturePool;		// Estimated memory in bytes the streamer actually use

	static constexpr int32 MaxMissingMipsBucket = 5;

	// Residency tally, shared by every render asset type (mips for textures, LODs for meshes).
	struct FResidencyTally
	{
		// Counts assets with WantedMips > 0, measured against each asset's own WantedMips (its desired mip for the
		// current scene), so they are cumulative: NumAtWanted <= NumWithinOne <= NumWithinTwo <= NumWanted.
		int32 NumWanted;			// Assets the streamer is asking for (WantedMips > 0) - the denominator
		int32 NumAtWanted;			// ResidentMips >= WantedMips      (at desired)
		int32 NumWithinOne;			// ResidentMips >= WantedMips - 1  (within 1 mip of desired)
		int32 NumWithinTwo;			// ResidentMips >= WantedMips - 2  (within 2 mips of desired)
		int32 NumBudgetLimited;		// BudgetedMips < VisibleWantedMips: target trimmed by the budget, not IO

		// Missing-mip tally over all assets, measured against BudgetedMips rather than WantedMips: WantedMips can be a
		// partial (visible-only) target, while BudgetedMips is the mip the streamer intends to have resident.
		int32 NumMissingMips;								// Sum of BudgetedMips - ResidentMips
		int32 NumAssetsMissingMips[MaxMissingMipsBucket];	// [N-1] = assets missing N mips; the last bucket is N or more
	};

	FResidencyTally TextureResidency;			// Non-virtual textures
	FResidencyTally StaticMeshResidency;		// LOD-streamed static meshes
	FResidencyTally SkeletalMeshResidency;		// LOD-streamed skeletal meshes
};
