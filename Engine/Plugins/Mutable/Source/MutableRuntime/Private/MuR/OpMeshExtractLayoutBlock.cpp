// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuR/OpMeshExtractLayoutBlock.h"

#include "MuR/MeshPrivate.h"
#include "MuR/OpMeshRemove.h"

namespace UE::Mutable::Private
{
	void MeshExtractLayoutBlock(FMesh* Result, const FMesh* Source, uint32 LayoutIndex, TArrayView<uint64> BlockIds, bool& bOutSuccess)
	{
		check(Source);
		bOutSuccess = true;

		// TODO: Optimise
		Result->CopyFrom(*Source);

		UntypedMeshBufferIteratorConst ItBlocks(Source->GetVertexBuffers(), EMeshBufferSemantic::LayoutBlock, LayoutIndex);

		if (ItBlocks.GetFormat() != EMeshBufferFormat::None)
		{
			int32 ResultVertices = 0;

			TBitArray<> VerticesToCull;
			VerticesToCull.SetNumUninitialized(Source->GetVertexCount());

			if (ItBlocks.GetFormat() == EMeshBufferFormat::UInt16)
			{
				TArrayView<const uint16> VertexBlockIdsView(reinterpret_cast<const uint16*>(ItBlocks.ptr()), Source->GetVertexCount());

				const uint64 AbsoluteVertexBlockIdHighBits = uint64(Source->MeshIDPrefix) << 32;
				for (int32 VertexIndex = VertexBlockIdsView.Num() - 1; VertexIndex >= 0; --VertexIndex)
				{
					const uint64 AbsoluteVertexBlockId = AbsoluteVertexBlockIdHighBits | VertexBlockIdsView[VertexIndex];
					VerticesToCull[VertexIndex] = BlockIds.Find(AbsoluteVertexBlockId) == INDEX_NONE;
				}
			}
			else if (ItBlocks.GetFormat() == EMeshBufferFormat::UInt64)
			{
				TArrayView<const uint64> VertexBlockIdsView(reinterpret_cast<const uint64*>(ItBlocks.ptr()), Source->GetVertexCount());
				for (int32 VertexIndex = VertexBlockIdsView.Num() - 1; VertexIndex >= 0; --VertexIndex)
				{
					VerticesToCull[VertexIndex] = BlockIds.Find(VertexBlockIdsView[VertexIndex]) == INDEX_NONE;
				}
			}
			else
			{
				check(false);
			}

			constexpr bool bRemoveIfAllVerticesCulled = true;
			MeshRemoveVerticesWithCullSet(Result, VerticesToCull, bRemoveIfAllVerticesCulled); 
		}
	}

	void MeshExtractLayoutBlock(FMesh* Result, const FMesh* Source, uint32 LayoutIndex, bool& bOutSuccess)
	{
		check(Source);
		bOutSuccess = true;

		// TODO: Optimise
		Result->CopyFrom(*Source);

		UntypedMeshBufferIteratorConst ItBlocks(Source->GetVertexBuffers(), EMeshBufferSemantic::LayoutBlock, LayoutIndex);

		if (ItBlocks.GetFormat() != EMeshBufferFormat::None)
		{
			int32 ResultVertices = 0;

			TBitArray<> VerticesToCull;
			VerticesToCull.SetNumUninitialized(Source->GetVertexCount());

			if (ItBlocks.GetFormat() == EMeshBufferFormat::UInt16)
			{
				TArrayView<const uint16> VertexBlockIdsView(reinterpret_cast<const uint16*>(ItBlocks.ptr()), Source->GetVertexCount());

				for (int32 VertexIndex = VertexBlockIdsView.Num() - 1; VertexIndex >= 0; --VertexIndex)
				{
					VerticesToCull[VertexIndex] = VertexBlockIdsView[VertexIndex] == std::numeric_limits<uint16>::max();
				}
			}
			else if (ItBlocks.GetFormat() == EMeshBufferFormat::UInt64)
			{
				TArrayView<const uint64> VertexBlockIdsView(reinterpret_cast<const uint64*>(ItBlocks.ptr()), Source->GetVertexCount());
				for (int32 VertexIndex = VertexBlockIdsView.Num() - 1; VertexIndex >= 0; --VertexIndex)
				{
					VerticesToCull[VertexIndex] = VertexBlockIdsView[VertexIndex] == std::numeric_limits<uint64>::max();
				}
			}
			else
			{
				check(false);
			}

			constexpr bool bRemoveIfAllVerticesCulled = true;
			MeshRemoveVerticesWithCullSet(Result, VerticesToCull, bRemoveIfAllVerticesCulled); 
		}
	}

}
