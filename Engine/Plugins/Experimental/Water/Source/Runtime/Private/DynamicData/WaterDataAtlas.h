// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "DynamicData/WaterDataAtlasStorage.h"
#include "DynamicData/WaterDataAtlasTypes.h"
#include "DynamicData/WaterRenderData.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FRDGBuilder;
class FRHIGPUBufferReadback;
class FSceneView;
class UWorld;
struct FWaterInputsCullData;

// One sparse paged data atlas. Agnostic of the data stored: the desc supplies naming, the page format and the ladder policy.
class FWaterDataAtlas
{
public:
	explicit FWaterDataAtlas(const FWaterDataAtlasDesc& InDesc);
	~FWaterDataAtlas() = default;

	// Sizes the allocation from one entry per persistent observer; empty keeps the current allocation. InMaxStackedZones (deepest XY
	// stacking of the registered zones' bounds) adds overlap headroom per zone stacked beyond the first.
	void UpdateForViews_RenderThread(TConstArrayView<FWaterAtlasViewParams> InViewParams, float InGeometryQuadEdgeLength, float InLOD0Distance, int32 InGeometryMaxLOD, int32 InMaxStackedZones, TWeakObjectPtr<UWorld> InDebugWorld);

	// Begins the atlas frame; InAnchorView anchors the frame's base ladder.
	void BeginFrame_RT(FRDGBuilder& GraphBuilder, const FSceneView& InAnchorView, bool bHasWaterInputs, double InAnchorWaterLevelZ, TConstArrayView<FWaterAtlasViewParams> InViewParams, const WaterAtlasLayout::FWaterAtlasSettings& InSettings);

	/** Prepare this writer's ladder and translation over the current shared atlas resources. */
	void PrepareView_RT(const FSceneView& View, double WaterLevelZ, const WaterAtlasLayout::FWaterAtlasSettings& Settings);
	const FWaterDataAtlasData* GetViewData_RT(uint32 ViewKey) const { return ViewData_RT.Find(ViewKey); }

	// Frustum page cull for one view and every zone in InZones (displacement kind).
	void PopulatePagesForView_RT(FRDGBuilder& GraphBuilder, const FSceneView& InView, TConstArrayView<FWaterZoneCullBounds> InZones);

	// Tight page cull for one view and one zone (normals kind); samples that zone's shape pages, so it must run after shape generation.
	void PopulatePagesForViewDeferred_RT(FRDGBuilder& GraphBuilder, const FWaterDataAtlasData& InShapeAtlasData, const FSceneView& InView, const FWaterZoneStaticInfo& InZoneStaticInfo, const FWaterZoneCullBounds& InZone);

	// Pre-populates pages for the registered requestors and records their positions in InOutCullData (displacement kind).
	// Must run after the view culls and before generation.
	void ProcessPageRequestors_RT(FRDGBuilder& GraphBuilder, FWaterInputsCullData& InOutCullData);

	// Page-count stats readback; enqueue once per frame after the page culls.
	void EnqueuePageCountReadback_RT(FRDGBuilder& GraphBuilder);

	// Debug page readback; no-op unless the debug cvars request it.
	void EnqueuePageDebugReadback_RT(FRDGBuilder& GraphBuilder);

	// Registration of systems that need pages pre-populated for their positions each frame. Null-safe (no-op).
	void AddPageRequestor_RT(IWaterDataAtlasPageRequestor* Requestor);
	void RemovePageRequestor_RT(IWaterDataAtlasPageRequestor* Requestor);
	bool HasPageRequestors_RT() const { return !PageRequestors_RT.IsEmpty(); }

	// This frame's atlas data; null when the atlas is not active this frame.
	const FWaterDataAtlasData* GetAtlasData_RT() const { return AtlasData_RT.IsSet() ? &AtlasData_RT.GetValue() : nullptr; }

	// Previous frame's layout constants; null when the previous frame data is not available.
	const FWaterDataAtlasPrevFrameData* GetPrevFrameData_RT() const;

	// SRVs of the previous frame's set; meaningful only while GetPrevFrameData_RT() is non-null.
	FWaterDataAtlasSRVs GetPrevFrameSRVs_RT() const { return Storage->GetPrevFrameSRVs_RenderThread(); }

	// Ring count the atlas was physically sized for; conservative coverage bound.
	uint32 GetAllocatedNumRings_RT() const { return Storage->GetAllocationParams_RT().LadderReservation.NumRings; }

	FWaterDataAtlasRDGSRVs GetRDGSRVs_RT(FRDGBuilder& GraphBuilder) const { return Storage->GetRDGSRVs_RenderThread(GraphBuilder); }

	// Read-only storage access: allocation snapshots and per-view ladder derivation.
	const FWaterDataAtlasStorage& GetStorage_RT() const { return Storage.Get(); }

	// Decoded debug readback of the hash table.
	struct FPageDebugSnapshot
	{
		struct FPageData
		{
			FVector2D CenterXY = FVector2D::ZeroVector;
			float Extent = 0.0f;      // world extent (cm)
			uint32 OwnerViewKey = 0;
			uint32 FineLOD = 0;       // payload LOD: ring index off this atlas's anchor
			uint32 Kind = 0;          // WATER_PAGE_KIND_* (0 shape, 1 normals)
			uint32 Zone = 0;          // water zone index the page belongs to
			bool bHasAtlasPage = false;
		};

		TArray<FPageData> Pages;
		TMap<uint32, WaterAtlasLayout::FLadderConfig> WriterLadders;
		FVector Observer = FVector::ZeroVector;
		double WaterZ = 0.0;
		WaterAtlasLayout::FLadderConfig Ladder;
		uint32 HashTableSize = 0;
		uint32 AtlasPageCapacity = 0;
		// Usable texels per page of this atlas kind, so the draw can show a page's texel extent (Extent / UsableRes).
		uint32 UsableRes = 0;
	};

	// Polls the debug readback and dispatches the game-thread draw/dump.
	void PollPageDebugReadback_RT();

private:
	const FWaterDataAtlasDesc Desc;

	// Copied from the game-thread snapshot; resolved only by game-thread debug drawing.
	TWeakObjectPtr<UWorld> PageDebugWorld;

	struct FPageDebugReadback
	{
		TSharedPtr<FRHIGPUBufferReadback, ESPMode::ThreadSafe> Keys;
		TSharedPtr<FRHIGPUBufferReadback, ESPMode::ThreadSafe> Payloads;
		TSharedPtr<FRHIGPUBufferReadback, ESPMode::ThreadSafe> Slots;
		FPageDebugSnapshot Constants;  // frame constants captured at enqueue; Pages left empty until decode
#if !NO_LOGGING
		uint32 DumpRequestSerial = 0;
#endif
	};
	TOptional<FPageDebugReadback> PageDebugReadback_RT;

	// Frozen page snapshot for the freeze debug mode; cleared when the mode changes.
	TSharedPtr<FPageDebugSnapshot> FrozenPageDebugSnapshot_RT;

#if !NO_LOGGING
	// Last DumpPages request serial this atlas served; a newer serial triggers one dump per atlas instance.
	uint32 LastDumpedPagesSerial_RT = 0;
#endif

	// Water level under the anchor view, for the debug snapshot (RT).
	double WaterLevelZ_RT = 0.0;

	TSharedRef<FWaterDataAtlasStorage, ESPMode::ThreadSafe> Storage;

	TOptional<WaterAtlasLayout::FWaterDataAtlasParams> LastAtlasParams;

	// Atlas page row count of the current allocation.
	uint32 LastAllocatedRows = 0;

	// This frame's atlas data (RT).
	TOptional<FWaterDataAtlasData> AtlasData_RT;
	TMap<uint32, FWaterDataAtlasData, TInlineSetAllocator<4>> ViewData_RT;

	// Previous frame's layout constants.
	TOptional<FWaterDataAtlasPrevFrameData> PrevFrameData_RT;

	// Render frame of the last set flip, so extra scene renders in one frame do not re-flip (RT).
	uint32 LastSetFlipFrame_RT = MAX_uint32;

	// Systems that get pages pre-populated for their positions each frame (displacement kind).
	TArray<IWaterDataAtlasPageRequestor*> PageRequestors_RT;
};
