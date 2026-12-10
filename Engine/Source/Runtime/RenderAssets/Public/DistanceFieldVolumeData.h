// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/StaticArray.h"
#include "Math/Box.h"
#include "Math/IntVector.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "PixelFormat.h"
#include "ProfilingDebugging/ResourceSize.h"
#include "RenderDeferredCleanup.h"
#include "Serialization/BulkData.h"
#include "UObject/NameTypes.h"

class UObject;

#define UE_API RENDERASSETS_API

// Change DDC key when modifying these (or any DF encoding logic)
namespace DistanceField
{
	// One voxel border around object for handling gradient
	inline constexpr int32 MeshDistanceFieldObjectBorder = 1;
	inline constexpr int32 UniqueDataBrickSize = 7;
	// Half voxel border around brick for trilinear filtering
	inline constexpr int32 BrickSize = 8;
	// Trade off between SDF memory and number of steps required to find intersection
	inline constexpr int32 BandSizeInVoxels = 4;
	inline constexpr int32 NumMips = 3;
	inline constexpr uint32 InvalidBrickIndex = 0xFFFFFFFF;
	inline constexpr EPixelFormat DistanceFieldFormat = PF_G8;

	// Must match LoadDFAssetData
	inline constexpr uint32 MaxIndirectionDimension = 1024;
};

class FSparseDistanceFieldMip
{
public:

	FSparseDistanceFieldMip() :
		IndirectionDimensions(FInt32Vector::ZeroValue),
		NumDistanceFieldBricks(0),
		VolumeToVirtualUVScale(FVector3f::ZeroVector),
		VolumeToVirtualUVAdd(FVector3f::ZeroVector),
		DistanceFieldToVolumeScaleBias(FVector2f::ZeroVector),
		BulkOffset(0),
		BulkSize(0)
	{}

	FInt32Vector IndirectionDimensions;
	int32 NumDistanceFieldBricks;
	FVector3f VolumeToVirtualUVScale;
	FVector3f VolumeToVirtualUVAdd;
	FVector2f DistanceFieldToVolumeScaleBias;
	uint32 BulkOffset;
	uint32 BulkSize;

	friend FArchive& operator<<(FArchive& Ar,FSparseDistanceFieldMip& Mip)
	{
		Ar << Mip.IndirectionDimensions << Mip.NumDistanceFieldBricks << Mip.VolumeToVirtualUVScale << Mip.VolumeToVirtualUVAdd << Mip.DistanceFieldToVolumeScaleBias << Mip.BulkOffset << Mip.BulkSize;
		return Ar;
	}

	SIZE_T GetResourceSizeBytes() const
	{
		FResourceSizeEx ResSize;
		GetResourceSizeEx(ResSize);
		return ResSize.GetTotalMemoryBytes();
	}

	void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) const
	{
		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(sizeof(*this));
	}
};

/** Distance field data payload and output of the mesh build process. */
class FDistanceFieldVolumeData : public FDeferredCleanupInterface
{
public:

	/** Local space bounding box of the distance field volume. */
	FBox3f LocalSpaceMeshBounds;

	/** Whether most of the triangles in the mesh used a two-sided material. */
	bool bMostlyTwoSided;

	bool bAsyncBuilding;

	TStaticArray<FSparseDistanceFieldMip, DistanceField::NumMips> Mips;

	// Lowest resolution mip is always loaded so we always have something
	TArray<uint8> AlwaysLoadedMip;

	// Remaining mips are streamed
	FByteBulkData StreamableMips;

	uint64 Id;

	// For stats
	FName AssetName;

	UE_API FDistanceFieldVolumeData();

	void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) const
	{
		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(sizeof(*this));

		for (const FSparseDistanceFieldMip& Mip : Mips)
		{
			Mip.GetResourceSizeEx(CumulativeResourceSize);
		}

		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(AlwaysLoadedMip.GetAllocatedSize());
	}

	SIZE_T GetResourceSizeBytes() const
	{
		FResourceSizeEx ResSize;
		GetResourceSizeEx(ResSize);
		return ResSize.GetTotalMemoryBytes();
	}

	bool IsValid() const
	{
		return Mips[0].IndirectionDimensions.GetMax() > 0;
	}

	UE_API void Serialize(FArchive& Ar, UObject* Owner);

	uint64 GetId() const { return Id; }
};

#undef UE_API
