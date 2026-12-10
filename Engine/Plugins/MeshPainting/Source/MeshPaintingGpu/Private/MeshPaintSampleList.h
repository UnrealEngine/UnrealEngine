// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "CoreTypes.h"
#include "Math/Box.h"
#include "Math/IntPoint.h"
#include "Math/Sphere.h"
#include "Math/Vector4.h"
#include "MeshPaintCullGrid.h"
#include "MeshPaintPositionSource.h"
#include "RenderGraphResources.h"
#include "Templates/RefCounting.h"

namespace UE::MeshPaintingGpu
{
	/** What the bake of a sample list hands over, see the members of FMeshPaintSampleList. */
	struct FMeshPaintSampleListData
	{
		FIntPoint Size = FIntPoint::ZeroValue;
		FBox3f LocalBounds = FBox3f(ForceInit);
		float LocalTexelWorldSize = 0.0f;
		int32 PageSize = GDefaultAtlasPageSize;
		TBitArray<> CoveredPages;
		TArray<uint32> PageTileOffsets;
		TArray<uint32> PageTiles;
		int32 NumSamples = 0;
		int32 NumBlocks = 0;
		int32 NumTexelsOverDepth = 0;
		FMeshPaintCullGrid ChunkGrid;
		TArray<uint32> ChunkPageOffsets;
		TArray<uint32> ChunkPages;
	};

	/**
	 * The surface points of the texels of a mesh UV layout that maps several surface points to a texel: mirrored halves that
	 * share their UVs, stacked shells, a double sided card. Each texel has a sample for each surface that maps to it, where an
	 * atlas keeps the first one only, so paint reaches the texel through any of them.
	 *
	 * The samples are sorted along a curve through space and cut into blocks of GSampleBlockSize, so a block holds points
	 * close together and a sphere around them is small. The game thread finds the chunks of blocks near a batch of dabs, the
	 * GPU drops the blocks no dab reaches, and the sample pass runs on the rest, one thread group per block. A texel takes
	 * the largest paint amount its samples get.
	 */
	class FMeshPaintSampleList final : public FMeshPaintPositionSourceBase
	{
	public:
		/**
		 * Blocks until the buffers exist. Game thread only.
		 * @param InSamples		A whole number of blocks, the last one padded with samples whose texel is GSamplePaddingTexel.
		 * @param InBlockBounds	One per block: the centre and the radius of a sphere around its samples, in local space.
		 */
		FMeshPaintSampleList(FMeshPaintSampleListData&& InData, TConstArrayView<FMeshPaintSurfaceSample> InSamples, TConstArrayView<FVector4f> InBlockBounds);

		//~ Begin IMeshPaintPositionSource Interface.
		virtual EMeshPaintPositionSourceKind GetKind() const override;
		virtual void FindPages(TConstArrayView<FSphere3f> InLocalSpheres, TBitArray<>& InOutPages) const override;
		virtual uint64 GetMemorySize() const override;
		//~ End IMeshPaintPositionSource Interface.

		/** Samples that stand for a surface point, without the padding of the last block. */
		int32 GetNumSamples() const
		{
			return NumSamples;
		}

		int32 GetNumBlocks() const
		{
			return NumBlocks;
		}

		int32 GetNumChunks() const
		{
			return ChunkGrid.GetNumItems();
		}

		/** Texels that had more than GMaxPointsPerTexel surface points and dropped the further ones. Paint doesn't reach them through those. */
		int32 GetNumTexelsOverDepth() const
		{
			return NumTexelsOverDepth;
		}

		/**
		 * Sets the bit of every chunk that has a sample inside any of the local space spheres, and may set others near them.
		 * InOutChunks has GetNumChunks() bits.
		 */
		void FindChunks(TConstArrayView<FSphere3f> InLocalSpheres, TBitArray<>& InOutChunks) const;

		/** Adds the blocks of the chunks. */
		void AppendBlocksOfChunks(TBitArray<> const& InChunks, TArray<uint32>& InOutBlocks) const;

		/** Sets the bit of every page a sample of the chunks writes to, with the layout of FindPages. */
		void AddPagesOfChunks(TBitArray<> const& InChunks, TBitArray<>& InOutPages) const;

		/** Structured buffer of FMeshPaintSurfaceSample, GetNumBlocks() * GSampleBlockSize of them. */
		TRefCountPtr<FRDGPooledBuffer> const& GetSampleBuffer() const
		{
			return SampleBuffer;
		}

		/** Structured buffer of a float4 per block: the centre and the radius of a sphere around its samples, in local space. */
		TRefCountPtr<FRDGPooledBuffer> const& GetBlockBoundsBuffer() const
		{
			return BlockBoundsBuffer;
		}

	private:
		int32 NumSamples = 0;
		int32 NumBlocks = 0;
		int32 NumTexelsOverDepth = 0;
		/** The chunks with a sample in each cell of a local space grid. */
		FMeshPaintCullGrid ChunkGrid;
		/** One more than the chunks. The pages chunk N writes to are ChunkPages[ChunkPageOffsets[N]] to ChunkPages[ChunkPageOffsets[N + 1] - 1]. */
		TArray<uint32> ChunkPageOffsets;
		TArray<uint32> ChunkPages;
		TRefCountPtr<FRDGPooledBuffer> SampleBuffer;
		TRefCountPtr<FRDGPooledBuffer> BlockBoundsBuffer;
	};
}
