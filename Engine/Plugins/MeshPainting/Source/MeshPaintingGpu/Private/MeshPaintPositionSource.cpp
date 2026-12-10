// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintPositionSource.h"

#include "Misc/AssertionMacros.h"

namespace UE::MeshPaintingGpu
{
	FIntPoint FMeshPaintPositionSourceBase::GetSize() const
	{
		return Size;
	}

	FBox3f FMeshPaintPositionSourceBase::GetLocalBounds() const
	{
		return LocalBounds;
	}

	float FMeshPaintPositionSourceBase::GetLocalTexelWorldSize() const
	{
		return LocalTexelWorldSize;
	}

	int32 FMeshPaintPositionSourceBase::GetPageSize() const
	{
		return PageSize;
	}

	void FMeshPaintPositionSourceBase::GetCoveredPages(TBitArray<>& OutPages) const
	{
		OutPages = CoveredPages;
	}

	void FMeshPaintPositionSourceBase::AppendTilesOfPages(TBitArray<> const& InPages, TArray<uint32>& InOutTiles) const
	{
		if (!ensure(InPages.Num() == CoveredPages.Num()))
		{
			return;
		}
		for (TConstSetBitIterator<> PageIt(InPages); PageIt; ++PageIt)
		{
			const int32 Page = PageIt.GetIndex();
			InOutTiles.Append(&PageTiles.GetData()[PageTileOffsets[Page]], (int32)(PageTileOffsets[Page + 1] - PageTileOffsets[Page]));
		}
	}

	FRHITexture* FMeshPaintPositionSourceBase::GetTileBoundsTexture() const
	{
		return TileBoundsTexture;
	}

	uint64 FMeshPaintPositionSourceBase::GetBaseMemorySize() const
	{
		const uint64 NumTiles = TileBoundsTexture.IsValid() ? (uint64)FMath::DivideAndRoundUp(Size.X, GAtlasTileSize) * (uint64)FMath::DivideAndRoundUp(Size.Y, GAtlasTileSize) : 0;
		return NumTiles * sizeof(FVector4f) + CoveredPages.GetAllocatedSize() + PageTileOffsets.GetAllocatedSize() + PageTiles.GetAllocatedSize();
	}
}
