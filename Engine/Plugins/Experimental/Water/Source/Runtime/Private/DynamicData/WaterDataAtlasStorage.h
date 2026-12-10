// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "CoreMinimal.h"

#include "DynamicData/WaterDataAtlasTypes.h"
#include "DynamicData/WaterRenderData.h"

class FRDGBuilder;
class FSceneView;
class FRHIGPUBufferReadback;
struct FWaterZoneStaticInfo;
struct FWaterDataAtlasResourceNames;

// Hash-table-based page storage for one data atlas: owns the atlas texture, hash table and slot-mapping
// buffers. Page kind, naming, ladder policy and stats come from the FWaterDataAtlasDesc.
// Views share one atlas pool, but page keys include the owning view, so overlapping views allocate separate pages.
// Atlas pages are allocated densely from a pool counter, so page index != hash slot: SlotToAtlasPage/AtlasPageToSlot map between them.
class FWaterDataAtlasStorage
{
public:
	explicit FWaterDataAtlasStorage(const FWaterDataAtlasDesc& InDesc);

	// Everything that determines an atlas allocation, snapshotted by Initialize().
	struct FAllocationParams
	{
		// Page resolution in texels, including gutter. Must be a multiple of 8.
		uint32 PageResTotal = 0;

		// This atlas's gutter texels (WATER_SHAPE_PAGE_GUTTER or WATER_NORMALS_PAGE_GUTTER).
		uint32 GutterTexels = 0;

		// Page format. Requires typed UAV stores, plus loads for displacement compositing; no alternative format is substituted.
		EPixelFormat Format = PF_FloatRGBA;

		// Snapshotted so render-thread ladder math stays consistent with this allocation.
		float MinShapeTexelSize = 0.0f;

		// Water geometry LOD0 distance; anchors the ladder's texel-size thresholds.
		float LOD0Distance = 0.0f;

		// Water quadtree's coarsest LOD; caps the shape extent ladder. -1 until a mesh reports.
		int32 GeometryMaxLOD = -1;

		// Scales atlas page capacity: narrow FOVs see fewer tiles, so the atlas can be smaller.
		float TanHalfFovH = 1.0f;

		// Sizes the page pool; the physical ceiling on the per-frame ladder.
		WaterAtlasLayout::FLadderConfig LadderReservation;

		// Total allocated page capacity, summed over the persistent observers; the atlas texture height and hash table size derive from this.
		// 0 falls back to the single-view capacity of LadderReservation.
		uint32 PageCapacity = 0;

		// Allocates a second atlas/hash/slot set so the previous frame's data survives regeneration.
		bool bDoubleBuffer = false;

		// Capacity multiplier for zones overlapping in XY (>= 1). Applied to the per-frame summed capacity too, so the active pool keeps the headroom.
		float ZoneOverlapScale = 1.0f;
	};

	// (Re)allocates atlas storage. Call whenever any of the allocation params change.
	void Initialize_RenderThread(const FAllocationParams& InParams);

	// Creates this atlas's per-frame data: transient RDG resources, the view-derived ladder and the
	// hash table clear. WaterZ: water surface height at the primary view. ViewParams: per-view page
	// demand inputs; may be empty.
	FWaterDataAtlasData Init_RenderThread(FRDGBuilder& InGraphBuilder, const FSceneView& InView, double WaterZ, TConstArrayView<FWaterAtlasViewParams> ViewParams, const WaterAtlasLayout::FWaterAtlasSettings& InSettings);

	// Immediate frustum cull: registers the pages visible to InView for every zone in InZones, culling against each zone's inputs' whole Z band. One dispatch for all zones.
	void PopulatePagesForView_RenderThread(FRDGBuilder& InGraphBuilder, const FWaterDataAtlasData& InAtlasData, const FSceneView& InView, TConstArrayView<FWaterZoneCullBounds> InZones);

	// Deferred tight cull of one zone: samples that zone's generated shape pages (InShapeAtlasData) at each candidate page's
	// center to cull against the actual displaced surface, placed with the zone's water info. Must run after shape generation.
	void PopulatePagesForViewDeferred_RenderThread(FRDGBuilder& InGraphBuilder, const FWaterDataAtlasData& InAtlasData, const FWaterDataAtlasData& InShapeAtlasData, const FSceneView& InView, const FWaterZoneStaticInfo& InZoneStaticInfo, const FWaterZoneCullBounds& InZone);

	// Registers pages for InNumPositions XY positions (float4.xy) in the atlas snapshot's translated world space, each under the zone in float4.z.
	// Must run after all view cull passes but before generation.
	void PopulatePagesForPositions_RenderThread(FRDGBuilder& InGraphBuilder, const FWaterDataAtlasData& InAtlasData, FRDGBufferSRVRef InPositionsSRV, uint32 InNumPositions);

	// Enqueues the page-count stats readback. Call once per frame, after all page-cull passes.
	void EnqueuePageCountReadback_RenderThread(FRDGBuilder& InGraphBuilder, const FWaterDataAtlasData& InAtlasData);

	// Atlas texture dimensions in pages. Width is fixed; height comes from the render-thread params (RT).
	uint32 GetAtlasWidthPages() const;
	uint32 GetAtlasHeightPages() const;

	// Allocation parameters match the live GPU resources.
	const FAllocationParams& GetAllocationParams_RT() const { return AllocatedParams_RT; }

	uint32 GetPageResTotal() const { return AllocatedParams_RT.PageResTotal; }

	// Register current sampling resources with the consuming graph.
	FWaterDataAtlasRDGSRVs GetRDGSRVs_RenderThread(FRDGBuilder& GraphBuilder) const;

	// SRVs of the previous frame's set; fallbacks when single-buffered (RT).
	// Allocated SRVs do not imply valid history. Before sampling, callers must verify that the previous set was populated under the current allocation epoch.
	FWaterDataAtlasSRVs GetPrevFrameSRVs_RenderThread() const;

	// Flips the write set so the other set holds the previous frame; no-op when single-buffered (RT).
	void FlipSets_RenderThread();

	bool IsDoubleBuffered_RenderThread() const { return NumAllocatedSets_RT == 2; }

	// Bumps on every allocate/free, so per-frame data can be matched against the live GPU resources (RT).
	uint32 GetAllocationEpoch_RenderThread() const { return AllocationEpoch_RT; }

	// Returns true if the atlas has been initialized and GPU resources are currently allocated.
	bool IsAllocated() const { return AtlasTextures[0] != nullptr; }

	// Frees main GPU resources and resets allocation params. Fallback SRVs remain valid for view binding.
	void Deinitialize_RenderThread();

	// Per-view ladder from the desc's policy, clamped elementwise to the allocation-time reservation.
	WaterAtlasLayout::FLadderConfig ComputeViewLadder(double ObserverZ, double WaterZ, float ScreenWidth, float TanHalfFovH, const WaterAtlasLayout::FWaterAtlasSettings& InSettings) const;

private:
	// Builds the frame's layout and RDG bindings, and clears page tables and counters before population.
	FWaterDataAtlasData GetData(FRDGBuilder& InGraphBuilder, const FSceneView& InView, double WaterZ, TConstArrayView<FWaterAtlasViewParams> ViewParams, const WaterAtlasLayout::FWaterAtlasSettings& InSettings);

	// Updates memory and layout stats for this atlas; page occupancy is reported separately by GPU readback.
	void SetStats(const FWaterDataAtlasData& Data) const;

private:
	const FWaterDataAtlasDesc Desc;

	// GPU resource names derived from Desc.Label, in a static slab: RHI/RDG descs and pooled buffers hold the raw TCHAR pointers indefinitely.
	const FWaterDataAtlasResourceNames& Names;

	// Updated synchronously with allocation and deallocation on the render thread.
	FAllocationParams AllocatedParams_RT;

	// Main GPU resources - freed by Deinitialize_RenderThread(). The atlas, hash keys and slot map are per set: set
	// CurrentSetIndex_RT is written this frame, the other holds the previous frame. Set 1 exists only with bDoubleBuffer.
	FTextureRHIRef AtlasTextures[2];
	FShaderResourceViewRHIRef AtlasSRVs[2];
	EPixelFormat AtlasFormat = PF_FloatRGBA;                    // AllocatedParams_RT.Format

	TRefCountPtr<FRDGPooledBuffer> PageHashTablesPooled[2];     // Buffer<uint>  [HashTableSize]
	FShaderResourceViewRHIRef PageHashTableSRVs[2];
	TRefCountPtr<FRDGPooledBuffer> PageHashTablePayloadPooled;  // StructuredBuffer<uint4> [HashTableSize] - tile identity per slot
	TRefCountPtr<FRDGPooledBuffer> AtlasPageToSlotPooled;       // Buffer<uint>            [AtlasPageCapacity] - atlas page index -> slot
	TRefCountPtr<FRDGPooledBuffer> SlotToAtlasPagesPooled[2];   // Buffer<uint>            [HashTableSize] - slot -> atlas page index
	FShaderResourceViewRHIRef SlotToAtlasPageSRVs[2];

	// Set written this frame; the other set holds the previous frame (RT).
	uint32 CurrentSetIndex_RT = 0;
	uint32 NumAllocatedSets_RT = 1;
	uint32 AllocationEpoch_RT = 0;

	// Zero-filled fallback resources - created once in the first Initialize() render command, never freed.
	// Used when previous-frame sampling has no allocated history set.
	FTextureRHIRef FallbackAtlasTexture = nullptr;
	FShaderResourceViewRHIRef FallbackAtlasSRV = nullptr;
	TRefCountPtr<FRDGPooledBuffer> FallbackHashTablePooled;
	FShaderResourceViewRHIRef FallbackHashTableSRV = nullptr;
	TRefCountPtr<FRDGPooledBuffer> FallbackSlotToAtlasPagePooled;
	FShaderResourceViewRHIRef FallbackSlotToAtlasPageSRV = nullptr;

	// Reads the GPU page-pool counter back asynchronously for active-page and atlas-usage stats.
	TSharedPtr<FRHIGPUBufferReadback, ESPMode::ThreadSafe> PageCountReadback;

	// Capacities of the pending sample; the allocation can change before its readback completes.
	uint32 PageCountReadbackActiveCapacity = 0;
	uint32 PageCountReadbackAllocatedCapacity = 0;

	// Reads per-zone page counts back asynchronously to report occupied zones and pages outside the largest zone.
	TSharedPtr<FRHIGPUBufferReadback, ESPMode::ThreadSafe> ZonePageCountReadback;
};
