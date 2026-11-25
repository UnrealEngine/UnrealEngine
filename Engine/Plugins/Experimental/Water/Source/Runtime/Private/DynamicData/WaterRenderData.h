// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/StaticArray.h"
#include "CoreMinimal.h"
#include "PixelFormat.h"
#include "RenderGraphFwd.h"
#include "RHI.h"
#include "ShaderParameterMacros.h"
#include "Templates/SharedPointer.h"
#include "WaterViewDataDefinitions.h"

enum class EWaterPageKind : uint32
{
	Shape = WATER_PAGE_KIND_SHAPE,
	Normals = WATER_PAGE_KIND_NORMALS,
};

// Atlas layout constants; the shared C++/shader ones live in WaterViewDataDefinitions.h.
namespace WaterAtlasLayout
{
	static constexpr EPixelFormat DisplacementAtlasFormat = PF_FloatRGBA;
	static constexpr EPixelFormat NormalsAtlasFormat = PF_A2B10G10R10;

	// Requires an initialized RHI. Displacement compositing needs typed UAV loads/stores; resolved normals only need stores.
	bool IsAtlasFormatSupported(EPixelFormat InFormat);

	// MaxLODCount must cover the shape rings for FarDistance plus the normals ladder offset below them.
	static constexpr uint32 MaxLODCount = 15;
	// Provisional capacity heuristic; revisit during atlas sizing validation.
	static constexpr float  AllocateProportion = 0.8f;

	// Displacement atlas page resolution including gutter, sized so the LOD0 shape ring reaches LOD0Distance.
	// Game thread only - render-thread code must use the value snapshotted at Initialize().
	int32 GetDisplacementPageResTotal(float MinShapeTexelSize, float LOD0Distance);

	// Minimum LOD0 page extent: MinShapeTexelSize * usable texels.
	float GetMinShapePageExtent(uint32 PageResTotal, float MinShapeTexelSize);

	// Height-derived LOD0 page extent. Steps in powers of two on the geometry LOD ladder: texel size = quad edge * 2^k while height is within LOD0Distance * 2^k,
	// capped at the geometry's coarsest LOD (GeometryMaxLOD; -1 = not yet reported).
	float GetShapePageExtentLOD0(double ObserverZ, double WaterZ, uint32 PageResTotal, float MinShapeTexelSize, float LOD0Distance, int32 GeometryMaxLOD);

	// Number of active shape LODs needed to cover FarDistance with the given PageExtentLOD0, clamped to MaxLODs.
	uint32 ComputeNumActiveShapeLODs(float PageExtentLOD0, float FarDistance, uint32 MaxNumLODs);

	// Ring ladder configuration of one data atlas for one view: ring-0 page extent, pages per ring side, and ring count. Zeroed when the atlas's pages are off.
	struct FLadderConfig
	{
		float  AnchorPageExtent = 0.0f;  // ring-0 page extent (cm); rings double outward from it
		uint32 ClipmapRes = 0;  // pages per ring side
		uint32 NumRings   = 0;  // rings to cover FarDistance from the anchor

		bool IsEnabled() const { return AnchorPageExtent > 0.0f && ClipmapRes > 0 && NumRings > 0; }
		uint32 GetTheoreticalPageCount() const { return IsEnabled() ? ClipmapRes * ClipmapRes + (NumRings - 1u) * 3u * ClipmapRes * ClipmapRes / 4u : 0u; }
		bool operator==(const FLadderConfig& Other) const { return AnchorPageExtent == Other.AnchorPageExtent && ClipmapRes == Other.ClipmapRes && NumRings == Other.NumRings; }
		bool operator!=(const FLadderConfig& Other) const { return !(*this == Other); }
	};

	// Capture of current settings that impact the atlas to ensure consistency between GT and RT.
	struct FWaterAtlasSettings
	{
		float NormalsPixelsPerTexel = 0.0f;
		float FarDistance = 0.0f;
		bool  bNormalsPagesEnabled = false;
	};

	// Inputs to a per-view ladder derivation: the view, the atlas allocation snapshots, and the frame's settings latch.
	struct FLadderContext
	{
		double ObserverZ = 0.0;
		double WaterLevelZ = 0.0;         // water surface height under the view
		float  ScreenWidth = 0.0f;
		float  TanHalfFovH = 1.0f;
		uint32 PageResTotal = 0;          // allocated page resolution including gutter
		float  MinShapeTexelSize = 0.0f;  // allocation-time snapshot
		float  LOD0Distance = 0.0f;
		int32  GeometryMaxLOD = -1;       // water quadtree's coarsest LOD; -1 until a mesh reports
		FWaterAtlasSettings Settings;
	};

	// Shape ladder derivation for one view: height-driven anchor, fixed ClipmapRes, rings to cover FarDistance.
	FLadderConfig GetShapeLadderConfig(const FLadderContext& Context);

	// Normals ladder derivation for one view. The anchor is driven purely by the PixelsPerTexel target, quantized to a fixed rung ladder for stability:
	// each frame rebuilds its table against its own ladder, including when the anchor changes.
	FLadderConfig GetNormalsLadderConfig(const FLadderContext& Context);

	// Per-LOD observer grid anchors computed in double/int64. PerLOD[L].xy = grid center in translated world space,
	// PerLOD[L].zw = asfloat(int2 ObserverTile) where ObserverTile = floor(ObserverXY / (AnchorPageExtent * 2^L)).
	struct FWaterLadderGridAnchors
	{
		TStaticArray<FVector4f, WATER_MAX_ANCHOR_LODS> PerLOD = MakeUniformStaticArray<FVector4f, WATER_MAX_ANCHOR_LODS>(FVector4f(0.0f, 0.0f, 0.0f, 0.0f));
		// Per-LOD grid center in world space, exact in double: (ObserverTile & ~1) * PageExtent. Changes only when the observer crosses a 2x-extent boundary.
		TStaticArray<FVector2d, WATER_MAX_ANCHOR_LODS> GridCenterWorld = MakeUniformStaticArray<FVector2d, WATER_MAX_ANCHOR_LODS>(FVector2d(0.0, 0.0));
		FVector2f ObserverTranslatedSpace = FVector2f::ZeroVector;
		uint32 NumLODs = 0;  // active rings; 0 = ladder disabled
	};
	static_assert(MaxLODCount + 1 <= WATER_MAX_ANCHOR_LODS);

	FWaterLadderGridAnchors ComputeWaterLadderGridAnchors(const FVector2d& ObserverXY, const FVector3d& PreViewTranslation, const FLadderConfig& Ladder);
}

// Loose-uniform mirror of one ladder's grid anchors for compute passes ("InLadderGridAnchors" / "InLadderObserverTranslated" in HLSL).
BEGIN_SHADER_PARAMETER_STRUCT(FWaterLadderGridAnchorParameters, )
	SHADER_PARAMETER_ARRAY(FVector4f, InLadderGridAnchors, [WATER_MAX_ANCHOR_LODS])
	SHADER_PARAMETER(FVector4f, InLadderObserverTranslated)  // xy = observer (translated world), z = active LOD count
END_SHADER_PARAMETER_STRUCT()

void SetWaterLadderGridAnchorParameters(FWaterLadderGridAnchorParameters& OutParameters, const WaterAtlasLayout::FWaterLadderGridAnchors& InGridAnchors);

namespace WaterAtlasLayout
{
	// Page capacity for one atlas's ladder, rounded up to full columns; 0 when the ladder is disabled.
	// Ring 0 pages are visible from any direction so they are unscaled; outer rings scale by TanHalfFovH (full capacity at 90 degrees, linear below).
	uint32 ComputeActivePageCapacity(const FLadderConfig& Ladder, float TanHalfFovH = 1.f);

	// Hash table size for a given atlas page capacity (~2x for ~50% load factor).
	uint32 ComputeActiveHashTableSize(uint32 ActiveAtlasPageCapacity);

	// Rounds a page count up to whole atlas rows (at least one row).
	uint32 RoundUpToAtlasRows(uint32 PageCount);
}

// Render-thread registry shared by one atlas frame's view snapshots. Indices never move or get reused within that frame.
class FWaterAtlasViewIndices
{
public:
	// Returns the existing/new compact index, or UINT32_MAX when the packed key's writer capacity is exhausted. Render thread only.
	uint32 Add(uint32 ViewKey);

	// Returns UINT32_MAX for an unregistered writer; readers must not create new writers. Render thread only.
	uint32 Find(uint32 ViewKey) const;

private:
	TArray<uint32, TInlineAllocator<4>> ViewKeys;
};

// Per-frame atlas resources and layout. Per-view copies retain the shared resources and writer registry.
struct FWaterDataAtlasData
{
	// Persistent writer identity; query consumers use the primary writer snapshot.
	uint32 OwnerViewKey = 0;

	// Shared by this frame's view snapshots. New frames get fresh registries; retained snapshots keep their original mapping.
	TSharedRef<FWaterAtlasViewIndices> ViewIndices = MakeShared<FWaterAtlasViewIndices>();

	// Bind with this snapshot's anchors/buffers for page lookups. Preserve the index with previous-frame sampling constants.
	uint32 GetOwnerViewIndex() const { return ViewIndices->Find(OwnerViewKey); }

	/** Args for dispatch that populates the atlas. First value is the page-pool counter. */
	FRDGBufferRef ArgsBuffer = nullptr;

	// World-space origin of the primary view this frame's data was built from.
	FVector3d ObserverPositionWorldSpace;

	FVector3d PreViewTranslation = FVector3d::ZeroVector;

	// Grid anchors for Ladder around ObserverPositionWorldSpace, in PreViewTranslation's translated space.
	WaterAtlasLayout::FWaterLadderGridAnchors LadderGridAnchors;

	// This atlas's active page pool. Sizes the hash table and the AtlasPageToSlot buffer.
	uint32 AtlasPageCapacity = 0;

	// Includes gutter. Use this for shader dispatch - matches atlas allocation.
	uint32 PageResTotal = 0;

	// Usable texels per page: PageResTotal minus this atlas's gutter.
	uint32 UsableRes = 0;

	// Ring ladder for this frame (zeroed when this atlas's pages are disabled). Payload LODs are ring indices off AnchorPageExtent: extent = anchor * 2^LOD.
	WaterAtlasLayout::FLadderConfig Ladder;

	uint32 GetMaxTheoreticalPageCount() const { return Ladder.GetTheoreticalPageCount(); }
	uint32 GetHashTableSize() const { return WaterAtlasLayout::ComputeActiveHashTableSize(AtlasPageCapacity); }

	// Finest texel size (world units) for this view at ring 0. Detail finer than this can't be represented.
	float GetTexelSizeLOD0() const { return UsableRes > 0 ? Ladder.AnchorPageExtent / (float)UsableRes : 0.0f; }

	uint32 AtlasNumCols = 16;
	uint32 AtlasNumRows = 16;

	// Storage allocation epoch this data was built against; a mismatch means the GPU resources were replaced since.
	uint32 AllocationEpoch = 0;

	FRDGTextureRef AtlasRDGTexture = nullptr;
	FRDGTextureUAVRef AtlasRDGTextureUAV = nullptr;

	// Graph-local handles to persistent pooled buffers. The current frame's contents are rebuilt; double-buffered keys and slot mappings retain history.
	FRDGBufferRef HashTableBuffer = nullptr;           // Buffer<uint>  [GetHashTableSize()]
	FRDGBufferUAVRef HashTableUAV = nullptr;
	FRDGBufferRef HashTablePayloadBuffer = nullptr;    // StructuredBuffer<uint4> [GetHashTableSize()] - tile identity per slot
	FRDGBufferUAVRef HashTablePayloadUAV = nullptr;
	FRDGBufferRef AtlasPageToSlotBuffer = nullptr;     // Buffer<uint>            [AtlasPageCapacity] - atlas page index -> slot
	FRDGBufferUAVRef AtlasPageToSlotUAV = nullptr;
	FRDGBufferRef SlotToAtlasPageBuffer = nullptr;     // Buffer<uint>            [GetHashTableSize()] - slot -> atlas page index
	FRDGBufferUAVRef SlotToAtlasPageUAV = nullptr;
	FRDGBufferSRVRef SlotToAtlasPageSRV = nullptr;

	// Per-zone page bookkeeping, appended by every insertion that receives an atlas page (view culls, deferred cull, page requests).
	// Pages of all zones share one pool; these lists let per-zone consumers walk only their own zone's pages. Transient RDG, cleared per frame.
	FRDGBufferRef ZonePageCountBuffer = nullptr;       // Buffer<uint>            [WATER_MAX_ZONES] - raw atomic counter per zone index
	FRDGBufferUAVRef ZonePageCountUAV = nullptr;
	FRDGBufferRef ZonePageListBuffer = nullptr;        // Buffer<uint>            [WATER_MAX_ZONES * GetZonePageListStride()] - atlas page indices
	FRDGBufferUAVRef ZonePageListUAV = nullptr;

	// One zone can at most hold every page of the pool.
	uint32 GetZonePageListStride() const { return AtlasPageCapacity; }
};

// Static water info of one zone. Slices are per-view windows within this zone.
struct FWaterZoneStaticInfo
{
	FTextureRHIRef TextureArray = nullptr;
	// Per-slice XY coverage window (MinX, MinY, MaxX, MaxY) in world space; with local-only tessellation each slice is a sliding window around its view.
	FVector4d SliceAABBs[WATER_INFO_MAX_SLICES] = { FVector4d(0, 0, 0, 0), FVector4d(0, 0, 0, 0), FVector4d(0, 0, 0, 0), FVector4d(0, 0, 0, 0) };
	int32 NumSlices = 0;
	FVector2f HeightExtents = FVector2f::ZeroVector;
};
