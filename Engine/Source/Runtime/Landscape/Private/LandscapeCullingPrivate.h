// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "LandscapeCulling.h"
#include "RenderGraphResources.h"
#include "SceneView.h"

// Types of the landscape culling shared by LandscapeCulling.cpp and the batched CPU culling of landscape.EnableGPUCullingShadows 2 (LandscapeCullingCpu.cpp)
namespace UE::Landscape::Culling
{

constexpr static uint32 LANDSCAPE_TILE_QUADS = 4u;
constexpr static uint32 MIN_SECTION_SIZE_QUADS = 31u;
constexpr static uint32 INDIRECT_ARGS_NUM_WORDS = 5u;
constexpr static uint32 TILE_DATA_ENTRY_NUM_BYTES = 4u;
constexpr static uint32 LANDSCAPE_TILE_NUM_INDICES = LANDSCAPE_TILE_QUADS * LANDSCAPE_TILE_QUADS * 6u;
// Tile data entry of an item culled at setup, it has no range in the tile data
constexpr static uint32 CPU_CULLING_NO_TILES = MAX_uint32;

// Section data used by the CPU culling
struct FCpuCullingSection
{
	FMatrix LocalToWorld;
	float LocalZ;
	float HalfHeight;
	float NeighborLODExtent;
};

// Per view data copied for the culling task so it doesn't depend on the view matrices lifetime (landscape.EnableGPUCullingShadows 2)
struct FCpuCullingViewData
{
	FMatrix TranslatedWorldToClip;
	FVector PreViewTranslation;
};

// Items of one shadow view and landscape in the buffers of a batched prelaunch (landscape.EnableGPUCullingShadows 2), claimed by the shadow view with the same matrices
struct FPrelaunchedShadowSpan
{
	int32 ViewStateIdx;
	bool bClaimed;
	FCpuCullingViewData ViewData;
	FRHIBuffer* IndirectArgsBufferRHI;
	FRHIBuffer* TileDataBufferRHI;
	uint32 FirstItem;
	uint32 FirstBatchItem;
};

// Copy of a job of a batched launch read by the culling task and the uploads, its sections and views are in the scratch of the launch (landscape.EnableGPUCullingShadows 2)
struct FCpuCullingTaskJob
{
	uint32 FirstSection;
	uint32 FirstView;
	uint32 NumSections;
	uint32 NumViews;
	uint32 FirstItem;
	uint32 NumTilesSectionRow;
	uint32 SubsectionSizeTiles;
	uint32 NumTilesSection;
};

// Memory of a batched launch, reused frame to frame instead of graph allocations (landscape.EnableGPUCullingShadows 2).
// Shared by the culling task, the uploads and the post execute callback: the task keeps it alive until it ends even if the graph is released without being executed.
// The visible tiles of the items are packed, the upload copies them to the range of each item.
struct FCpuCullingScratch
{
	TArray<FCpuCullingTaskJob> Jobs;
	TArray<FCpuCullingSection> Sections;
	TArray<FCpuCullingViewData> Views;
	// First tile data entry of each item, CPU_CULLING_NO_TILES when culled at setup
	TArray<uint32> ItemTileEntries;
	TArray<uint32> TileData;
	TArray<uint32> ItemFirstTile;
	TArray<uint32> ItemNumVisibleTiles;
	uint32 NumSmallLaunches = 0;
};

using FCpuCullingScratchRef = TSharedRef<FCpuCullingScratch, ESPMode::ThreadSafe>;

// Max number of scratches kept for the next frames, one per batched launch of a frame: main views, prelaunched shadows and late shadows
constexpr static int32 MAX_FREE_CPU_CULLING_SCRATCHES = 3;

struct FViewStateIntermediateData
{
	FRDGBufferRef SectionsBufferRDG;
	TArray<FIntPoint, TInlineAllocator<8>> SectionRenderCoords;
	TArray<FCpuCullingSection> CpuSections;
};

struct FDispatchIntermediates
{
	TRefCountPtr<FRDGPooledBuffer> IndirectArgsBuffer;
	TRefCountPtr<FRDGPooledBuffer> TileDataBuffer;
};

struct FArgumentsKey
{
	const void* ViewPtr;
	FIntPoint RenderCoord;
	uint32 ViewStateKey;

	bool operator==(const FArgumentsKey& Other) const
	{
		return ViewPtr == Other.ViewPtr && RenderCoord == Other.RenderCoord && ViewStateKey == Other.ViewStateKey;
	}
};

inline uint32 GetTypeHash(const FArgumentsKey& Key)
{
	uint32 Hash = PointerHash(Key.ViewPtr);
	Hash = HashCombine(Hash, GetTypeHash(Key.RenderCoord));
	Hash = HashCombine(Hash, ::GetTypeHash(Key.ViewStateKey));
	return Hash;
}

struct FCullingEntry
{
	uint32 LandscapeKey;
	int32 ReferenceCount;
	uint32 NumSubsections;
	uint32 SubsectionSizeQuads;

	TArray<FViewStateIntermediateData, TInlineAllocator<2>> IntermediateData;
	TArray<FDispatchIntermediates, TInlineAllocator<2>> DispatchIntermediateData;
	TMap<FArgumentsKey, FArguments> CullingArguments;
	// Arguments for snapshot views (shadow depth views), written after the main views while main pass setup may read CullingArguments
	TMap<FArgumentsKey, FArguments> ShadowCullingArguments;
	TArray<FPrelaunchedShadowSpan> PrelaunchedShadowSpans;

	uint32 GetSubsectionSizeTiles() const
	{
		return FMath::DivideAndRoundUp(SubsectionSizeQuads, LANDSCAPE_TILE_QUADS);
	}

	uint32 GetNumTilesSectionRow() const
	{
		return GetSubsectionSizeTiles() * NumSubsections;
	}

	uint32 GetNumTilesSection() const
	{
		return FMath::Square(GetNumTilesSectionRow());
	}
};

// Derived views (shadow raster views) use the sections of the view they were created from
inline const FSceneView* GetCullingOwnerView(const FSceneView& View)
{
	return View.GetOriginView() ? View.GetOriginView() : &View;
}

// Only the orthographic shadow views (directional light cascades) are culled, the perspective ones get no arguments and render all the tiles
inline bool IsCulledShadowView(const FViewMatrices& ShadowViewMatrices)
{
	return !ShadowViewMatrices.IsPerspectiveProjection();
}

// Derived views (shadow raster views) have their own map, CullingArguments is not resized while the main passes read it
inline TMap<FArgumentsKey, FArguments>& GetArgumentsMap(FCullingEntry& CullingEntry, const FSceneView& View)
{
	return View.GetOriginView() ? CullingEntry.ShadowCullingArguments : CullingEntry.CullingArguments;
}

inline const TMap<FArgumentsKey, FArguments>& GetArgumentsMap(const FCullingEntry& CullingEntry, const FSceneView& View)
{
	return View.GetOriginView() ? CullingEntry.ShadowCullingArguments : CullingEntry.CullingArguments;
}

struct FCullingSystem
{
	TArray<FCullingEntry> Landscapes;
	TArray<const FSceneView*, TInlineAllocator<2>> Views;
	// landscape.EnableGPUCullingShadows, latched for the frame in InitMainViews
	int32 ShadowCullingMode = 0;
	// Buffers of the batched launches, kept alive until the next view family (landscape.EnableGPUCullingShadows 2)
	TArray<FDispatchIntermediates> BatchDispatchIntermediates;
	// ItemTileEntries of the batched launches of the view family, read when the arguments are registered
	TArray<uint32> BatchItemTileEntries;
	// Scratch memory of the culling tasks not in use, given back by the graph once executed (landscape.EnableGPUCullingShadows 2)
	TArray<FCpuCullingScratchRef> FreeCpuCullingScratches;
};

extern FCullingSystem GCullingSystem;

// Modes 1 and 2: the shadow views are culled
bool UseShadowCulling();

// Mode 2: batched CPU culling launches, no culling compute pass
bool UseBatchedCpuCulling();

// landscape.EnableGPUCullingShadows 2, implemented in LandscapeCullingCpu.cpp
void UpdateShadowCullingMode(int32 ShadowCullingMode);
void ResetBatchedCpuCullingFrameData();
void DispatchCullingBatched(FRDGBuilder& GraphBuilder, TConstArrayView<const FSceneView*> CullingViews, TConstArrayView<const FViewMatrices*> CullingViewMatrices, bool bMainViews);

// Fills the arguments maps for the views culled for one landscape of a ViewState, implemented in LandscapeCullingCpu.cpp.
// The items are view major from FirstItem, the tile data of an item starts at its ItemTileEntries entry, or without them at a fixed range of the section tiles.
void RegisterViewArguments(
	FCullingEntry& CullingEntry,
	const FSceneView* View,
	TConstArrayView<const FSceneView*> FilteredViews,
	TConstArrayView<FIntPoint> SectionRenderCoords,
	uint32 FirstItem,
	TConstArrayView<uint32> ItemTileEntries,
	FRHIBuffer* IndirectArgsBufferRHI,
	FRHIBuffer* TileDataBufferRHI);

} // namespace UE::Landscape::Culling
