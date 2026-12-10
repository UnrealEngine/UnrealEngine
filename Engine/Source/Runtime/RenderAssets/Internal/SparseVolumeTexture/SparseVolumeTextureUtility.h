// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"

#define UE_API RENDERASSETS_API

namespace UE
{
namespace SVT
{
	// We are using this instead of GMaxVolumeTextureDimensions to be independent of the platform that
	// the asset is imported on. 2048 should be a safe value that should be supported by all our platforms.
	static constexpr int32 MaxVolumeTextureDim = 2048;
	static constexpr int64 MaxResourceSize = 2048LL * 1024LL * 1024LL;
	static constexpr int32 NumVoxelsPerTile = SPARSE_VOLUME_TILE_RES * SPARSE_VOLUME_TILE_RES * SPARSE_VOLUME_TILE_RES;
	static constexpr int32 NumVoxelsPerPaddedTile = SPARSE_VOLUME_TILE_RES_PADDED * SPARSE_VOLUME_TILE_RES_PADDED * SPARSE_VOLUME_TILE_RES_PADDED;
	static constexpr int32 NumOccupancyWordsPerPaddedTile = (NumVoxelsPerPaddedTile + 31) / 32;
	static constexpr int32 OccupancyBitsSizePerPaddedTile = NumOccupancyWordsPerPaddedTile * sizeof(uint32);

	UE_API uint32 PackX11Y11Z10(const FIntVector3& Value);
	UE_API uint32 PackPageTableEntry(const FIntVector3& Coord);
	UE_API FIntVector3 UnpackPageTableEntry(uint32 Packed);
	UE_API FVector4f ReadVoxel(int64 VoxelIndex, const uint8* TileData, EPixelFormat Format);
	UE_API void WriteVoxel(int64 VoxelIndex, uint8* TileData, EPixelFormat Format, const FVector4f& Value, int32 DstComponent = -1);
	UE_API bool IsSupportedFormat(EPixelFormat Format);
	// Returns true if Point >= Min && Point < Max for all components
	UE_API bool IsInBounds(const FIntVector3& Point, const FIntVector3& Min, const FIntVector3& Max);
	// Computes Max(Value >> ShiftBy, MinValue)
	UE_API FIntVector3 ShiftRightAndMax(const FIntVector3& Value, uint32 ShiftBy, int32 MinValue);

namespace Private
{
	// SVT_TODO: This really should be a shared function.
	template <typename Y, typename T>
	void SerializeEnumAs(FArchive& Ar, T& Target)
	{
		Y Buffer = static_cast<Y>(Target);
		Ar << Buffer;
		if (Ar.IsLoading())
		{
			Target = static_cast<T>(Buffer);
		}
	}
} // Private

} // SVT
} // UE

#undef UE_API
