// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/IntVector.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"

// Layouts the material cache field bake writes and the runtime reads.

inline constexpr uint32 GMaterialCacheFieldBlobMagic = 0x4C464D44u;

struct FMaterialCacheFieldBlobHeader
{
	/** Identifies a field blob */
	uint32 Magic = 0;

	/** Bytes of PF_G16R16 texels */
	uint32 PayloadBytes = 0;

	/** Moments blocks */
	uint32 BlockCount = 0;

	/** Moments records */
	uint32 MomentsCount = 0;

	/** Occupancy mip words */
	uint32 MipWords = 0;

	/** Sparse slot uint4s */
	uint32 LeafSlotUint4s = 0;

	/** Sparse record uint4s */
	uint32 LeafRecordUint4s = 0;

	/** Keeps the header at 32 bytes */
	uint32 Pad = 0;
};

inline constexpr uint32 GMaterialCacheFieldFootprintUVBits = 16u;
inline constexpr uint32 GMaterialCacheFieldFootprintUVMask = (1u << GMaterialCacheFieldFootprintUVBits) - 1u;
inline constexpr uint32 GMaterialCacheFieldFootprintMaskShift = 23u;
inline constexpr uint32 GMaterialCacheFieldFootprintMaskBits = 0xFFu;
inline constexpr uint32 GMaterialCacheFieldFootprintChildMask = (1u << GMaterialCacheFieldFootprintMaskShift) - 1u;
inline constexpr uint32 GMaterialCacheFieldFootprintMaxNodes = 1u << GMaterialCacheFieldFootprintMaskShift;
inline constexpr uint32 GMaterialCacheFieldFootprintCutBit = 1u << 31u;

namespace UE::MaterialCacheField
{

inline FIntVector GetFootprintLevelDims(const FIntVector& Splits, int32 Depth)
{
	return FIntVector(
		1 << FMath::Min(Depth, Splits.X),
		1 << FMath::Min(Depth, Splits.Y),
		1 << FMath::Min(Depth, Splits.Z)
	);
}

inline FIntVector GetFootprintChildCoord(const FIntVector& Splits, int32 Depth, const FIntVector& Coord, int32 Child)
{
	const FIntVector Bit(Child & 1, (Child >> 1) & 1, Child >> 2);

	return FIntVector(
		Depth < Splits.X ? 2 * Coord.X + Bit.X : Coord.X,
		Depth < Splits.Y ? 2 * Coord.Y + Bit.Y : Coord.Y,
		Depth < Splits.Z ? 2 * Coord.Z + Bit.Z : Coord.Z
	);
}

inline uint32 PackFootprintUV(uint16 U, uint16 V)
{
	return static_cast<uint32>(U) | (static_cast<uint32>(V) << GMaterialCacheFieldFootprintUVBits);
}

inline FVector2f UnpackFootprintUV(uint32 Packed)
{
	return FVector2f(static_cast<float>(Packed & GMaterialCacheFieldFootprintUVMask), static_cast<float>(Packed >> GMaterialCacheFieldFootprintUVBits));
}

} // namespace UE::MaterialCacheField

inline constexpr int32 GMaterialCacheFieldLeafTreeOctants = 8;

struct FMaterialCacheFieldLeafTreeRegion
{
	/** Depth of the cell */
	int32 Depth = 0;

	/** Cell coordinate at Depth */
	FIntVector Cell = FIntVector::ZeroValue;
};

namespace UE::MaterialCacheField
{

inline FMaterialCacheFieldLeafTreeRegion LeafTreeChildOf(const FMaterialCacheFieldLeafTreeRegion& Region, int32 Octant)
{
	FMaterialCacheFieldLeafTreeRegion Child;
	Child.Depth = Region.Depth + 1;
	Child.Cell  = Region.Cell * 2 + FIntVector(Octant >> 2, (Octant >> 1) & 1, Octant & 1);

	return Child;
}

} // namespace UE::MaterialCacheField
