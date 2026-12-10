// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Batched CPU culling of the landscape tiles, landscape.EnableGPUCullingShadows 2

#include "LandscapeCullingPrivate.h"
#include "ConvexVolume.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "Tasks/Task.h"
#include "Stats/Stats.h"

namespace UE::Landscape::Culling
{

bool UseShadowCulling()
{
	return GCullingSystem.ShadowCullingMode >= 1 && GCullingSystem.ShadowCullingMode <= 2;
}

bool UseBatchedCpuCulling()
{
	return GCullingSystem.ShadowCullingMode == 2;
}

void UpdateShadowCullingMode(int32 ShadowCullingMode)
{
	GCullingSystem.ShadowCullingMode = ShadowCullingMode;
}

void ResetBatchedCpuCullingFrameData()
{
	// Unclaimed entries belong to shadows that were filtered out after the launch
	for (FCullingEntry& CullingEntry : GCullingSystem.Landscapes)
	{
		CullingEntry.PrelaunchedShadowSpans.Reset();
	}
	GCullingSystem.BatchDispatchIntermediates.Reset();
	GCullingSystem.BatchItemTileEntries.Reset();
}

// Appends all the tiles of a range, used when the range is fully inside the frustum
static uint32 AppendAllTilesCpu(uint32* TileData, uint32 NumVisibleTiles, uint32 BeginX, uint32 EndX, uint32 BeginY, uint32 EndY, uint32 SubsectionSizeTiles)
{
	for (uint32 TileY = BeginY; TileY < EndY; ++TileY)
	{
		for (uint32 TileX = BeginX; TileX < EndX; ++TileX)
		{
			const uint32 SubsectionX = TileX / SubsectionSizeTiles;
			const uint32 SubsectionY = TileY / SubsectionSizeTiles;
			const uint32 QuadX = (TileX - SubsectionSizeTiles * SubsectionX) * LANDSCAPE_TILE_QUADS;
			const uint32 QuadY = (TileY - SubsectionSizeTiles * SubsectionY) * LANDSCAPE_TILE_QUADS;
			TileData[NumVisibleTiles++] = (SubsectionY << 24u) | (SubsectionX << 16u) | (QuadY << 8u) | (QuadX << 0u);
		}
	}
	return NumVisibleTiles;
}

// Number of items the buffers of a CPU culling are created for: power of two up to 64 then multiple of 64,
// so the pooled buffers of the previous frames match (landscape.EnableGPUCullingShadows 2)
static uint32 GetCpuCullingBufferItems(uint32 NumCullingItems)
{
	if (NumCullingItems <= 64u)
	{
		return FMath::RoundUpToPowerOfTwo(FMath::Max(NumCullingItems, 1u));
	}
	return Align(NumCullingItems, 64u);
}

// Buffers only written by the CPU (landscape.EnableGPUCullingShadows 2): static and no UAV.
// On NVN a dynamic buffer would keep the memory each upload lock orphans in its own free list, a static buffer frees it after the GPU fence of the frame.
// The batch buffers are kept until the next view family (BatchDispatchIntermediates): a kept buffer is out of the RDG pool, so it is never locked again
// while the frame draws it. The buffers aren't transient either, RDG excludes the uploaded and non UAV buffers.
static void MakeCpuCullingBufferDesc(FRDGBufferDesc& Desc)
{
	EnumRemoveFlags(Desc.Usage, EBufferUsageFlags::UnorderedAccess);
}

// Writes the draw arguments of the items culled on the CPU
static void WriteCpuCullingIndirectArgs(void* Dest, const uint32* ItemNumVisibleTiles, uint32 NumCullingItems)
{
	FRHIDrawIndexedIndirectParameters* IndirectArgsParameters = static_cast<FRHIDrawIndexedIndirectParameters*>(Dest);
	for (uint32 ItemIdx = 0; ItemIdx < NumCullingItems; ++ItemIdx)
	{
		IndirectArgsParameters[ItemIdx] = FRHIDrawIndexedIndirectParameters{ LANDSCAPE_TILE_NUM_INDICES, ItemNumVisibleTiles[ItemIdx], 0u, 0u, 0u };
	}
}

// The views of a ViewState culled for one landscape in a batched launch (landscape.EnableGPUCullingShadows 2)
struct FCpuCullingBatchJob
{
	FCullingEntry* CullingEntry = nullptr;
	int32 ViewStateIdx = INDEX_NONE;
	// Views to register, can be empty when the caller registers the items itself
	TArray<const FSceneView*, TInlineAllocator<8>> Views;
	TArray<const FViewMatrices*, TInlineAllocator<8>> ViewMatrices;
	// Set by LaunchCpuCullingBatch: first item of the job in the batch buffers and in GCullingSystem.BatchItemTileEntries
	uint32 FirstItem = 0;
	uint32 FirstBatchItem = 0;
	// Buffers of the job items
	FRHIBuffer* IndirectArgsBufferRHI = nullptr;
	FRHIBuffer* TileDataBufferRHI = nullptr;
};

// View data read by the batched culling task
static void MakeCpuCullingViewData(const FViewMatrices& ViewMatrices, FCpuCullingViewData& ViewData)
{
	ViewData.TranslatedWorldToClip = ViewMatrices.GetTranslatedWorldToClip();
	ViewData.PreViewTranslation = ViewMatrices.GetPreViewTranslation();
}

// The row ranges are solved in double and the divisions round: the range is widened by a fraction of a tile before taking the integer tiles
constexpr static double CPU_CULLING_ROW_MARGIN = 1.0 / 64.0;

// Frustum planes of a clip matrix, scaled to a largest linear element of 1: GetViewFrustumBounds skips the planes with a normal shorter than UE_DELTA,
// a plane is only skipped when its normal is degenerate, not because the projection has small values (large ortho shadow views).
// The normals come from the first three rows, the translation row only sets the plane distances.
static void GetCpuCullingFrustum(FConvexVolume& Frustum, const FMatrix& ToClip, bool bNearClip)
{
	double MaxElement = 0.0;
	for (int32 Row = 0; Row < 3; ++Row)
	{
		for (int32 Column = 0; Column < 4; ++Column)
		{
			MaxElement = FMath::Max(MaxElement, FMath::Abs(ToClip.M[Row][Column]));
		}
	}
	GetViewFrustumBounds(Frustum, MaxElement > 0.0 ? ToClip * (1.0 / MaxElement) : ToClip, bNearClip, true);
}

// Culls one item of a batched launch with the frustum planes in section local space (FConvexVolume), like the renderer culls its primitives.
// Conservative like the clip space tests of BuildLandscapeTileDataCS: a tile touching the frustum is always kept.
// The whole section is tested as a box first. The tile boxes of a row are one box translated along the local X, so the test of each plane,
// Dot(Normal, Center) - W <= Dot(|Normal|, Extent), is affine in the tile X: the tiles of a row kept by all the planes form one range.
// The frustum is reused by the items of a task so its planes are only allocated once. Returns the number of visible tiles written to TileData.
static uint32 CullBatchedItemCpu(
	const FCpuCullingSection& Section,
	const FCpuCullingViewData& ViewData,
	FConvexVolume& Frustum,
	uint32* TileData,
	uint32 NumTilesSectionRow,
	uint32 SubsectionSizeTiles,
	bool bNearClip)
{
	// The near plane is only tested with near clipping (main views). The far plane of an infinite projection has no normal and is skipped by the extraction.
	// All the projections are reversed Z (FShadowProjectionMatrix included): GetViewFrustumBounds skips the near plane (z = 1, light side) for the shadow views,
	// their casters are clamped to it by the depth vertex shader (pancaking), and the far plane (z = 0) is tested like BoxCullFrustumOrtho does.
	GetCpuCullingFrustum(Frustum, Section.LocalToWorld.ConcatTranslation(ViewData.PreViewTranslation) * ViewData.TranslatedWorldToClip, bNearClip);

	// Boxes of the section and of a tile, padded in X and Y by the neighbor LOD extent like in BuildLandscapeTileDataCS.
	// Like BuildLandscapeTileDataCS, the height is the section bounds: a world position offset of the landscape material is not covered.
	// The landscape materials don't use world position offset, a material that did would need its displacement added to HalfHeight.
	const double TileHalfSize = LANDSCAPE_TILE_QUADS * 0.5;
	const double SectionHalfSize = NumTilesSectionRow * TileHalfSize;
	const double Pad = Section.NeighborLODExtent;
	const FVector TileExtent(TileHalfSize + Pad, TileHalfSize + Pad, Section.HalfHeight);
	bool bFullyContained = false;
	if (!Frustum.IntersectBox(FVector(SectionHalfSize, SectionHalfSize, Section.LocalZ), FVector(SectionHalfSize + Pad, SectionHalfSize + Pad, Section.HalfHeight), bFullyContained))
	{
		return 0;
	}
	if (bFullyContained)
	{
		return AppendAllTilesCpu(TileData, 0u, 0u, NumTilesSectionRow, 0u, NumTilesSectionRow, SubsectionSizeTiles);
	}

	// Plane test of the box of tile (0,0) and its steps along the tile X and Y
	struct FPlaneRange
	{
		double Distance00;
		double StepX;
		double StepY;
		double InvStepX;
	};
	TArray<FPlaneRange, TInlineAllocator<6>> PlaneRanges;
	for (const FPlane& Plane : Frustum.Planes)
	{
		FPlaneRange& Range = PlaneRanges.AddDefaulted_GetRef();
		Range.Distance00 = Plane.PlaneDot(FVector(TileHalfSize, TileHalfSize, Section.LocalZ)) - (Plane.GetAbs() | TileExtent);
		Range.StepX = Plane.X * LANDSCAPE_TILE_QUADS;
		Range.StepY = Plane.Y * LANDSCAPE_TILE_QUADS;
		Range.InvStepX = Range.StepX != 0.0 ? 1.0 / Range.StepX : 0.0;
	}

	uint32 NumVisibleTiles = 0;
	for (uint32 TileY = 0; TileY < NumTilesSectionRow; ++TileY)
	{
		// A plane keeps the tiles with Distance00 + StepY * TileY + StepX * TileX <= 0, RowMin only grows and RowMax only shrinks
		double RowMin = 0.0;
		double RowMax = static_cast<double>(NumTilesSectionRow - 1);
		for (const FPlaneRange& Range : PlaneRanges)
		{
			const double Distance = Range.Distance00 + Range.StepY * TileY;
			if (Range.StepX > 0.0)
			{
				RowMax = FMath::Min(RowMax, -Distance * Range.InvStepX);
			}
			else if (Range.StepX < 0.0)
			{
				RowMin = FMath::Max(RowMin, -Distance * Range.InvStepX);
			}
			else if (Distance > 0.0)
			{
				RowMax = -1.0;
			}
		}

		// Clamped on both sides: a plane almost parallel to the local X axis gives a huge bound, out of the int32 range
		const double RowBegin = FMath::Clamp(RowMin - CPU_CULLING_ROW_MARGIN, -1.0, static_cast<double>(NumTilesSectionRow));
		const double RowEnd = FMath::Clamp(RowMax + CPU_CULLING_ROW_MARGIN, -1.0, static_cast<double>(NumTilesSectionRow));
		if (RowBegin > RowEnd)
		{
			continue;
		}
		const int32 FirstX = FMath::Max(0, FMath::CeilToInt32(RowBegin));
		const int32 LastX = FMath::Min(static_cast<int32>(NumTilesSectionRow) - 1, FMath::FloorToInt32(RowEnd));
		if (FirstX <= LastX)
		{
			NumVisibleTiles = AppendAllTilesCpu(TileData, NumVisibleTiles, static_cast<uint32>(FirstX), static_cast<uint32>(LastX) + 1u, TileY, TileY + 1u, SubsectionSizeTiles);
		}
	}
	return NumVisibleTiles;
}

// One task and one pair of buffers for all the jobs, the items of the jobs follow each other in the buffers (landscape.EnableGPUCullingShadows 2).
// The task writes the visible tiles packed in a scratch reused frame to frame, the upload copies them to the range of each item.
// The range of an item is all the tiles of its section, the items whose section box is outside the view get none.
// The task, the uploads and the post execute callback share the scratch: no graph allocation is read by the task, so it stays valid if the graph is released
// without being executed, and no setup task is needed. The callback gives the scratch back once the graph is executed.
static void LaunchCpuCullingBatch(FRDGBuilder& GraphBuilder, TArrayView<FCpuCullingBatchJob> Jobs, bool bNearClip)
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_LandscapeCulling_LaunchBatch);

	const FCpuCullingScratchRef Scratch = GCullingSystem.FreeCpuCullingScratches.Num() > 0
		? GCullingSystem.FreeCpuCullingScratches.Pop(EAllowShrinking::No)
		: MakeShared<FCpuCullingScratch, ESPMode::ThreadSafe>();
	Scratch->Jobs.Reset();
	Scratch->Sections.Reset();
	Scratch->Views.Reset();
	Scratch->ItemTileEntries.Reset();

	uint32 NumCullingItems = 0;
	uint32 NumTileEntries = 0;
	uint32 MaxNumTilesSection = 1;
	for (FCpuCullingBatchJob& Job : Jobs)
	{
		const FCullingEntry& CullingEntry = *Job.CullingEntry;
		const FViewStateIntermediateData& ViewStateIntermediates = CullingEntry.IntermediateData[Job.ViewStateIdx];
		const uint32 NumCullingSections = ViewStateIntermediates.SectionRenderCoords.Num();
		const uint32 NumCullingViews = Job.ViewMatrices.Num();
		check(ViewStateIntermediates.CpuSections.Num() == (int32)NumCullingSections);

		FCpuCullingTaskJob& TaskJob = Scratch->Jobs.AddDefaulted_GetRef();
		TaskJob.SubsectionSizeTiles = CullingEntry.GetSubsectionSizeTiles();
		TaskJob.NumTilesSectionRow = CullingEntry.GetNumTilesSectionRow();
		TaskJob.NumTilesSection = CullingEntry.GetNumTilesSection();
		TaskJob.NumSections = NumCullingSections;
		TaskJob.NumViews = NumCullingViews;
		TaskJob.FirstItem = NumCullingItems;

		// The sections belong to the frame intermediates and the views to the caller, the task reads copies
		TaskJob.FirstSection = Scratch->Sections.Num();
		Scratch->Sections.Append(ViewStateIntermediates.CpuSections.GetData(), NumCullingSections);
		TaskJob.FirstView = Scratch->Views.Num();
		for (const FViewMatrices* ViewMatrices : Job.ViewMatrices)
		{
			MakeCpuCullingViewData(*ViewMatrices, Scratch->Views.AddDefaulted_GetRef());
		}

		Job.FirstItem = TaskJob.FirstItem;
		Job.FirstBatchItem = GCullingSystem.BatchItemTileEntries.Num() + TaskJob.FirstItem;
		NumCullingItems += NumCullingSections * NumCullingViews;
		MaxNumTilesSection = FMath::Max(MaxNumTilesSection, TaskJob.NumTilesSection);

		// Section box of CullBatchedItemCpu in translated world space: a section the task would keep is kept
		const double SectionHalfSize = TaskJob.NumTilesSectionRow * LANDSCAPE_TILE_QUADS * 0.5;
		FConvexVolume Frustum;
		for (const FCpuCullingViewData& ViewData : MakeArrayView(Scratch->Views.GetData() + TaskJob.FirstView, NumCullingViews))
		{
			GetCpuCullingFrustum(Frustum, ViewData.TranslatedWorldToClip, bNearClip);
			for (const FCpuCullingSection& Section : ViewStateIntermediates.CpuSections)
			{
				const FVector Center(SectionHalfSize, SectionHalfSize, Section.LocalZ);
				const FVector Extent(SectionHalfSize + Section.NeighborLODExtent, SectionHalfSize + Section.NeighborLODExtent, Section.HalfHeight);
				const FBox Box = FBox(Center - Extent, Center + Extent).TransformBy(Section.LocalToWorld).ShiftBy(ViewData.PreViewTranslation);
				if (Frustum.IntersectBox(Box.GetCenter(), Box.GetExtent()))
				{
					Scratch->ItemTileEntries.Add(NumTileEntries);
					NumTileEntries += TaskJob.NumTilesSection;
				}
				else
				{
					Scratch->ItemTileEntries.Add(CPU_CULLING_NO_TILES);
				}
			}
		}
	}
	GCullingSystem.BatchItemTileEntries.Append(Scratch->ItemTileEntries);

	// The tile data is sized by the task, packed tiles never go past the ranges of the items
	Scratch->ItemFirstTile.SetNumUninitialized(NumCullingItems, EAllowShrinking::No);
	Scratch->ItemNumVisibleTiles.SetNumUninitialized(NumCullingItems, EAllowShrinking::No);

	UE::Tasks::FTask CullingTask = UE::Tasks::Launch(TEXT("LandscapeCulling.CullOnCpuBatch"),
		[Scratch, bNearClip]()
		{
			QUICK_SCOPE_CYCLE_COUNTER(STAT_LandscapeCulling_CullBatchedTask);

			// Grows with the visible tiles, the memory is kept for the next frames
			TArray<uint32>& TileData = Scratch->TileData;
			TileData.Reset();
			FConvexVolume Frustum;
			uint32 NumWrittenTiles = 0;
			for (const FCpuCullingTaskJob& Job : Scratch->Jobs)
			{
				const uint32 NumJobItems = Job.NumSections * Job.NumViews;
				for (uint32 JobItemIdx = 0; JobItemIdx < NumJobItems; ++JobItemIdx)
				{
					const uint32 ItemIdx = Job.FirstItem + JobItemIdx;
					Scratch->ItemFirstTile[ItemIdx] = NumWrittenTiles;
					Scratch->ItemNumVisibleTiles[ItemIdx] = 0;
					if (Scratch->ItemTileEntries[ItemIdx] == CPU_CULLING_NO_TILES)
					{
						continue;
					}

					const FCpuCullingSection& Section = Scratch->Sections[Job.FirstSection + JobItemIdx % Job.NumSections];
					const FCpuCullingViewData& ViewData = Scratch->Views[Job.FirstView + JobItemIdx / Job.NumSections];
					if ((uint32)TileData.Num() < NumWrittenTiles + Job.NumTilesSection)
					{
						TileData.SetNumUninitialized(NumWrittenTiles + Job.NumTilesSection, EAllowShrinking::No);
					}
					const uint32 NumVisibleTiles = CullBatchedItemCpu(Section, ViewData, Frustum, TileData.GetData() + NumWrittenTiles,
						Job.NumTilesSectionRow, Job.SubsectionSizeTiles, bNearClip);

					Scratch->ItemNumVisibleTiles[ItemIdx] = NumVisibleTiles;
					NumWrittenTiles += NumVisibleTiles;
				}
			}

			// Gives back the memory of a peak after 30 launches in a row below a quarter of it (64 KB minimum): the scratches are shared by launches of different sizes
			if ((uint32)TileData.Max() <= FMath::Max(4u * NumWrittenTiles, 16384u))
			{
				Scratch->NumSmallLaunches = 0;
			}
			else if (++Scratch->NumSmallLaunches >= 30)
			{
				Scratch->NumSmallLaunches = 0;
				TileData.SetNumUninitialized(NumWrittenTiles, EAllowShrinking::No);
				TileData.Shrink();
			}
		}, UE::Tasks::ETaskPriority::High);

	// Rounded number of items
	const uint32 NumBufferItems = GetCpuCullingBufferItems(NumCullingItems);
	const uint32 NumBufferTileEntries = GetCpuCullingBufferItems(FMath::DivideAndRoundUp(NumTileEntries, MaxNumTilesSection)) * MaxNumTilesSection;
	FRDGBufferDesc IndirectArgsDesc = FRDGBufferDesc::CreateIndirectDesc(INDIRECT_ARGS_NUM_WORDS * NumBufferItems);
	FRDGBufferDesc TileDataDesc = FRDGBufferDesc::CreateByteAddressDesc(FMath::Max(NumBufferTileEntries, 1u) * TILE_DATA_ENTRY_NUM_BYTES);
	TileDataDesc.Usage |= BUF_VertexBuffer;
	MakeCpuCullingBufferDesc(IndirectArgsDesc);
	MakeCpuCullingBufferDesc(TileDataDesc);
	FRDGBufferRef IndirectArgsRDG = GraphBuilder.CreateBuffer(IndirectArgsDesc, TEXT("LandscapeCulling.DrawIndirectArgsBuffer"));
	FRDGBufferRef TileDataRDG = GraphBuilder.CreateBuffer(TileDataDesc, TEXT("LandscapeCulling.CulledTileDataBuffer"));

	GraphBuilder.QueueBufferUpload(IndirectArgsRDG, [CullingTask, Scratch, NumCullingItems](void* InData, uint32 InDataSize)
	{
		CullingTask.Wait();
		check(InDataSize >= NumCullingItems * sizeof(FRHIDrawIndexedIndirectParameters));
		WriteCpuCullingIndirectArgs(InData, Scratch->ItemNumVisibleTiles.GetData(), NumCullingItems);
	});
	GraphBuilder.QueueBufferUpload(TileDataRDG, [CullingTask, Scratch, NumCullingItems, NumTileEntries](void* InData, uint32 InDataSize)
	{
		CullingTask.Wait();
		check(InDataSize >= NumTileEntries * TILE_DATA_ENTRY_NUM_BYTES);
		// Only the visible tiles of each item range are written, the rest of the range is never read by the draws
		uint32* TileData = static_cast<uint32*>(InData);
		const uint32* PackedTileData = Scratch->TileData.GetData();
		for (uint32 ItemIdx = 0; ItemIdx < NumCullingItems; ++ItemIdx)
		{
			if (Scratch->ItemNumVisibleTiles[ItemIdx] > 0)
			{
				FMemory::Memcpy(TileData + Scratch->ItemTileEntries[ItemIdx], PackedTileData + Scratch->ItemFirstTile[ItemIdx],
					Scratch->ItemNumVisibleTiles[ItemIdx] * sizeof(uint32));
			}
		}
	});

	// Post execute callbacks run after the uploads, the uploads already waited for the task
	GraphBuilder.AddPostExecuteCallback([CullingTask, Scratch]()
	{
		CullingTask.Wait();
		// Only kept while mode 2 is on
		if (UseBatchedCpuCulling() && GCullingSystem.FreeCpuCullingScratches.Num() < MAX_FREE_CPU_CULLING_SCRATCHES)
		{
			GCullingSystem.FreeCpuCullingScratches.Add(Scratch);
		}
	});

	// Kept alive until the next view family, each job points to the buffers of the launch
	FDispatchIntermediates& DispatchIntermediates = GCullingSystem.BatchDispatchIntermediates.AddDefaulted_GetRef();
	DispatchIntermediates.IndirectArgsBuffer = ConvertToExternalAccessBuffer(GraphBuilder, IndirectArgsRDG, ERHIAccess::IndirectArgs);
	DispatchIntermediates.TileDataBuffer = ConvertToExternalAccessBuffer(GraphBuilder, TileDataRDG, ERHIAccess::VertexOrIndexBuffer);
	for (FCpuCullingBatchJob& Job : Jobs)
	{
		Job.IndirectArgsBufferRHI = DispatchIntermediates.IndirectArgsBuffer->GetRHI();
		Job.TileDataBufferRHI = DispatchIntermediates.TileDataBuffer->GetRHI();
	}
}

// True when a shadow view has the matrices its prelaunched span was culled with
static bool HaveSameCullingMatrices(const FCpuCullingViewData& A, const FViewMatrices& B)
{
	return A.PreViewTranslation == B.GetPreViewTranslation() && A.TranslatedWorldToClip.Equals(B.GetTranslatedWorldToClip(), 0.0);
}

// No lock: only written on the render thread, before the passes reading them are set up
void RegisterViewArguments(
	FCullingEntry& CullingEntry,
	const FSceneView* View,
	TConstArrayView<const FSceneView*> FilteredViews,
	TConstArrayView<FIntPoint> SectionRenderCoords,
	uint32 FirstItem,
	TConstArrayView<uint32> ItemTileEntries,
	FRHIBuffer* IndirectArgsBufferRHI,
	FRHIBuffer* TileDataBufferRHI)
{
	const uint32 ViewStateKey = View->GetViewKey();
	const uint32 NumCullingSections = SectionRenderCoords.Num();
	const uint32 NumTilesSection = CullingEntry.GetNumTilesSection();
	check(ItemTileEntries.IsEmpty() || ItemTileEntries.Num() >= FilteredViews.Num() * (int32)NumCullingSections);

	// Create a map for each view+section combo to its draw args
	for (int32 ViewIdx = 0; ViewIdx < FilteredViews.Num(); ++ViewIdx)
	{
		const FSceneView* ViewPtr = FilteredViews[ViewIdx];
		TMap<FArgumentsKey, FArguments>& ArgumentsMap = GetArgumentsMap(CullingEntry, *ViewPtr);
		ArgumentsMap.Reserve(ArgumentsMap.Num() + NumCullingSections);

		for (uint32 SectionIdx = 0; SectionIdx < NumCullingSections; ++SectionIdx)
		{
			FIntPoint RenderCoord = SectionRenderCoords[SectionIdx];
			check(RenderCoord.X > INT32_MIN);
			const uint32 ItemIdx = ViewIdx * NumCullingSections + SectionIdx;
			FArguments& Args = ArgumentsMap.Add(FArgumentsKey{ ViewPtr, RenderCoord, ViewStateKey });
			Args.IndirectArgsBuffer = IndirectArgsBufferRHI;
			Args.TileDataVertexBuffer = TileDataBufferRHI;
			// offsets are in bytes
			Args.IndirectArgsOffset = (4u * INDIRECT_ARGS_NUM_WORDS) * (FirstItem + ItemIdx);
			// A culled item draws no instance, its offset is never read
			const uint32 TileEntry = ItemTileEntries.IsEmpty() ? NumTilesSection * ItemIdx : ItemTileEntries[ItemIdx];
			Args.TileDataOffset = TILE_DATA_ENTRY_NUM_BYTES * (TileEntry == CPU_CULLING_NO_TILES ? 0u : TileEntry);
		}
	}
}

// Registers the shadow views whose culling was launched in PreLaunchShadowViews and returns the others (landscape.EnableGPUCullingShadows 2)
static void ClaimPrelaunchedShadowSpans(
	FCullingEntry& CullingEntry,
	int32 ViewStateIdx,
	const FSceneView* View,
	TConstArrayView<const FSceneView*> FilteredViews,
	TConstArrayView<const FViewMatrices*> FilteredViewMatrices,
	TArray<const FSceneView*, TInlineAllocator<8>>& OutUnclaimedViews,
	TArray<const FViewMatrices*, TInlineAllocator<8>>& OutUnclaimedViewMatrices)
{
	for (int32 ViewIdx = 0; ViewIdx < FilteredViews.Num(); ++ViewIdx)
	{
		const FViewMatrices& ViewMatrices = *FilteredViewMatrices[ViewIdx];
		FPrelaunchedShadowSpan* Span = CullingEntry.PrelaunchedShadowSpans.FindByPredicate([ViewStateIdx, &ViewMatrices](const FPrelaunchedShadowSpan& Other)
		{
			return !Other.bClaimed && Other.ViewStateIdx == ViewStateIdx && HaveSameCullingMatrices(Other.ViewData, ViewMatrices);
		});

		if (Span == nullptr)
		{
			OutUnclaimedViews.Add(FilteredViews[ViewIdx]);
			OutUnclaimedViewMatrices.Add(FilteredViewMatrices[ViewIdx]);
			continue;
		}

		// One view per span, its items are the sections of the view
		Span->bClaimed = true;
		RegisterViewArguments(CullingEntry, View, FilteredViews.Slice(ViewIdx, 1), CullingEntry.IntermediateData[ViewStateIdx].SectionRenderCoords,
			Span->FirstItem, MakeArrayView(GCullingSystem.BatchItemTileEntries).Mid(Span->FirstBatchItem), Span->IndirectArgsBufferRHI, Span->TileDataBufferRHI);
	}
}

// Mode 2 DispatchCulling: one batched launch for all the ViewStates and landscapes, the shadow views claim their prelaunched span first
void DispatchCullingBatched(
	FRDGBuilder& GraphBuilder,
	TConstArrayView<const FSceneView*> CullingViews,
	TConstArrayView<const FViewMatrices*> CullingViewMatrices,
	bool bMainViews)
{
	TArray<FCpuCullingBatchJob, TInlineAllocator<4>> Jobs;
	for (int32 ViewStateIdx = 0; ViewStateIdx < GCullingSystem.Views.Num(); ++ViewStateIdx)
	{
		const FSceneView* View = GCullingSystem.Views[ViewStateIdx];

		TArray<const FSceneView*, TInlineAllocator<8>> FilteredViews;
		TArray<const FViewMatrices*, TInlineAllocator<8>> FilteredViewMatrices;
		for (int32 CullingViewIdx = 0; CullingViewIdx < CullingViews.Num(); ++CullingViewIdx)
		{
			if (GetCullingOwnerView(*CullingViews[CullingViewIdx]) == View)
			{
				FilteredViews.Add(CullingViews[CullingViewIdx]);
				FilteredViewMatrices.Add(CullingViewMatrices[CullingViewIdx]);
			}
		}
		if (FilteredViews.Num() == 0)
		{
			continue;
		}

		for (int32 LandscapeIdx = 0; LandscapeIdx < GCullingSystem.Landscapes.Num(); ++LandscapeIdx)
		{
			FCullingEntry& CullingEntry = GCullingSystem.Landscapes[LandscapeIdx];
			if (!CullingEntry.IntermediateData.IsValidIndex(ViewStateIdx) || CullingEntry.IntermediateData[ViewStateIdx].SectionRenderCoords.Num() == 0)
			{
				continue;
			}

			FCpuCullingBatchJob& Job = Jobs.AddDefaulted_GetRef();
			Job.CullingEntry = &CullingEntry;
			Job.ViewStateIdx = ViewStateIdx;
			if (bMainViews)
			{
				Job.Views = FilteredViews;
				Job.ViewMatrices = FilteredViewMatrices;
			}
			else
			{
				ClaimPrelaunchedShadowSpans(CullingEntry, ViewStateIdx, View, FilteredViews, FilteredViewMatrices, Job.Views, Job.ViewMatrices);
				if (Job.Views.Num() == 0)
				{
					Jobs.Pop(EAllowShrinking::No);
				}
			}
		}
	}

	if (Jobs.Num() == 0)
	{
		return;
	}

	// Main views are near clipped, shadow views are not. Each job points to the buffers of the launch
	LaunchCpuCullingBatch(GraphBuilder, Jobs, bMainViews);
	for (const FCpuCullingBatchJob& Job : Jobs)
	{
		RegisterViewArguments(*Job.CullingEntry, GCullingSystem.Views[Job.ViewStateIdx], Job.Views, Job.CullingEntry->IntermediateData[Job.ViewStateIdx].SectionRenderCoords,
			Job.FirstItem, MakeArrayView(GCullingSystem.BatchItemTileEntries).Mid(Job.FirstBatchItem), Job.IndirectArgsBufferRHI, Job.TileDataBufferRHI);
	}
}

// Mode 2 only: one batched launch for all the orthographic shadow views and landscapes, a span per shadow view and landscape so InitShadowViews can claim them one by one
void PreLaunchShadowViews(FRDGBuilder& GraphBuilder, TConstArrayView<const FSceneView*> ShadowDependentViews, TConstArrayView<FViewMatrices> ShadowViewMatrices)
{
	if (!UseBatchedCpuCulling() || !UseShadowViewsCulling())
	{
		return;
	}

	QUICK_SCOPE_CYCLE_COUNTER(STAT_LandscapeCulling_PreLaunchShadowViews);

	TArray<FCpuCullingBatchJob, TInlineAllocator<4>> Jobs;
	for (int32 ShadowIdx = 0; ShadowIdx < ShadowDependentViews.Num(); ++ShadowIdx)
	{
		if (!IsCulledShadowView(ShadowViewMatrices[ShadowIdx]))
		{
			continue;
		}

		const int32 ViewStateIdx = GCullingSystem.Views.IndexOfByKey(ShadowDependentViews[ShadowIdx]);
		if (ViewStateIdx == INDEX_NONE)
		{
			continue;
		}

		for (int32 LandscapeIdx = 0; LandscapeIdx < GCullingSystem.Landscapes.Num(); ++LandscapeIdx)
		{
			FCullingEntry& CullingEntry = GCullingSystem.Landscapes[LandscapeIdx];
			if (!CullingEntry.IntermediateData.IsValidIndex(ViewStateIdx) || CullingEntry.IntermediateData[ViewStateIdx].SectionRenderCoords.Num() == 0)
			{
				continue;
			}

			// The views are registered when the spans are claimed
			FCpuCullingBatchJob& Job = Jobs.AddDefaulted_GetRef();
			Job.CullingEntry = &CullingEntry;
			Job.ViewStateIdx = ViewStateIdx;
			Job.ViewMatrices.Add(&ShadowViewMatrices[ShadowIdx]);
		}
	}

	if (Jobs.Num() == 0)
	{
		return;
	}

	// Shadow views are not near clipped, each span points to the buffers of the launch
	LaunchCpuCullingBatch(GraphBuilder, Jobs, false);
	for (const FCpuCullingBatchJob& Job : Jobs)
	{
		const FViewMatrices& ViewMatrices = *Job.ViewMatrices[0];
		FPrelaunchedShadowSpan& Span = Job.CullingEntry->PrelaunchedShadowSpans.AddDefaulted_GetRef();
		Span.ViewStateIdx = Job.ViewStateIdx;
		Span.bClaimed = false;
		MakeCpuCullingViewData(ViewMatrices, Span.ViewData);
		Span.IndirectArgsBufferRHI = Job.IndirectArgsBufferRHI;
		Span.TileDataBufferRHI = Job.TileDataBufferRHI;
		Span.FirstItem = Job.FirstItem;
		Span.FirstBatchItem = Job.FirstBatchItem;
	}
}

} // namespace UE::Landscape::Culling
