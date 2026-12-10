// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintSampleList.h"

#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "RHIResources.h"

namespace UE::MeshPaintingGpu
{
	FMeshPaintSampleList::FMeshPaintSampleList(FMeshPaintSampleListData&& InData, TConstArrayView<FMeshPaintSurfaceSample> InSamples, TConstArrayView<FVector4f> InBlockBounds)
		: NumSamples(InData.NumSamples)
		, NumBlocks(InData.NumBlocks)
		, NumTexelsOverDepth(InData.NumTexelsOverDepth)
		, ChunkGrid(MoveTemp(InData.ChunkGrid))
		, ChunkPageOffsets(MoveTemp(InData.ChunkPageOffsets))
		, ChunkPages(MoveTemp(InData.ChunkPages))
	{
		check(IsInGameThread());
		check(InSamples.Num() == NumBlocks * GSampleBlockSize && InBlockBounds.Num() == NumBlocks);

		Size = InData.Size;
		LocalBounds = InData.LocalBounds;
		LocalTexelWorldSize = InData.LocalTexelWorldSize;
		PageSize = InData.PageSize;
		CoveredPages = MoveTemp(InData.CoveredPages);
		PageTileOffsets = MoveTemp(InData.PageTileOffsets);
		PageTiles = MoveTemp(InData.PageTiles);

		ENQUEUE_RENDER_COMMAND(MeshPaintCreateSampleList)([this, InSamples, InBlockBounds](FRHICommandListImmediate& RHICmdList)
		{
			SampleBuffer = AllocatePooledBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FMeshPaintSurfaceSample), InSamples.Num()), TEXT("MeshPaint.Samples"));
			BlockBoundsBuffer = AllocatePooledBuffer(FRDGBufferDesc::CreateStructuredDesc(sizeof(FVector4f), InBlockBounds.Num()), TEXT("MeshPaint.SampleBlockBounds"));

			FRDGBuilder GraphBuilder(RHICmdList);
			// The arrays outlive the graph: the caller waits for this command.
			GraphBuilder.QueueBufferUpload(GraphBuilder.RegisterExternalBuffer(SampleBuffer), InSamples.GetData(), (uint64)InSamples.Num() * sizeof(FMeshPaintSurfaceSample), ERDGInitialDataFlags::NoCopy);
			GraphBuilder.QueueBufferUpload(GraphBuilder.RegisterExternalBuffer(BlockBoundsBuffer), InBlockBounds.GetData(), (uint64)InBlockBounds.Num() * sizeof(FVector4f), ERDGInitialDataFlags::NoCopy);
			GraphBuilder.Execute();
		});
		FlushRenderingCommands();
	}

	EMeshPaintPositionSourceKind FMeshPaintSampleList::GetKind() const
	{
		return EMeshPaintPositionSourceKind::SampleList;
	}

	void FMeshPaintSampleList::FindPages(TConstArrayView<FSphere3f> InLocalSpheres, TBitArray<>& InOutPages) const
	{
		TBitArray<> Chunks(false, ChunkGrid.GetNumItems());
		FindChunks(InLocalSpheres, Chunks);
		AddPagesOfChunks(Chunks, InOutPages);
	}

	void FMeshPaintSampleList::FindChunks(TConstArrayView<FSphere3f> InLocalSpheres, TBitArray<>& InOutChunks) const
	{
		ChunkGrid.FindItems(InLocalSpheres, InOutChunks);
	}

	void FMeshPaintSampleList::AppendBlocksOfChunks(TBitArray<> const& InChunks, TArray<uint32>& InOutBlocks) const
	{
		if (!ensure(InChunks.Num() == ChunkGrid.GetNumItems()))
		{
			return;
		}
		for (TConstSetBitIterator<> ChunkIt(InChunks); ChunkIt; ++ChunkIt)
		{
			const int32 FirstBlock = ChunkIt.GetIndex() * GSampleChunkBlocks;
			const int32 NumChunkBlocks = FMath::Min(FirstBlock + GSampleChunkBlocks, NumBlocks) - FirstBlock;
			uint32* Blocks = &InOutBlocks[InOutBlocks.AddUninitialized(NumChunkBlocks)];
			for (int32 Index = 0; Index < NumChunkBlocks; ++Index)
			{
				Blocks[Index] = (uint32)(FirstBlock + Index);
			}
		}
	}

	void FMeshPaintSampleList::AddPagesOfChunks(TBitArray<> const& InChunks, TBitArray<>& InOutPages) const
	{
		if (!ensure(InChunks.Num() == ChunkGrid.GetNumItems() && InOutPages.Num() == CoveredPages.Num()))
		{
			return;
		}
		for (TConstSetBitIterator<> ChunkIt(InChunks); ChunkIt; ++ChunkIt)
		{
			const int32 Chunk = ChunkIt.GetIndex();
			for (uint32 Index = ChunkPageOffsets[Chunk]; Index < ChunkPageOffsets[Chunk + 1]; ++Index)
			{
				InOutPages[(int32)ChunkPages[Index]] = true;
			}
		}
	}

	uint64 FMeshPaintSampleList::GetMemorySize() const
	{
		return (uint64)NumBlocks * (uint64)(GSampleBlockSize * sizeof(FMeshPaintSurfaceSample) + sizeof(FVector4f)) + GetBaseMemorySize()
			+ ChunkGrid.GetMemorySize() + ChunkPageOffsets.GetAllocatedSize() + ChunkPages.GetAllocatedSize();
	}
}
