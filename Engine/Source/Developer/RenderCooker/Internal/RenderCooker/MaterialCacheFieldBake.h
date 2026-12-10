// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "MaterialCache/MaterialCacheField.h"
#include "Math/IntVector.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"

class FArchive;

#define UE_API RENDERCOOKER_API

struct FMaterialCacheFieldSource
{
	struct FMoments
	{
		/** Surface area in the leaf */
		double Area = 0.0;

		/** Area weighted position sum */
		double Sum[3] = { 0.0, 0.0, 0.0 };

		/** Area weighted upper triangle of the position scatter */
		double Scatter[6] = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };

		/** Open edge length in the leaf */
		double EdgeLength = 0.0;

		/** Length weighted open edge position sum */
		double EdgeSum[3] = { 0.0, 0.0, 0.0 };

		/** Length weighted upper triangle of the open edge scatter */
		double EdgeScatter[6] = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };
	};

	struct FLeaf
	{
		/** Depth below the root cell */
		int32 Depth = 0;

		/** Cell coordinate at its own depth */
		int32 Cell[3] = { 0, 0, 0 };

		/** Corner value indices, x major */
		int32 Corners[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };

		/** Geometry moments of the leaf */
		FMoments Moments;
	};

	/** Min corner of the root box */
	FVector3d PMin = FVector3d::ZeroVector;

	/** Cells per unit at the root */
	double Scale = 0.0;

	/** Root grid resolution */
	int32 Res = 0;

	/** Leaves of the sparse cell hierarchy */
	TConstArrayView<FLeaf> Leaves;

	/** Corner values indexed by FLeaf::Corners */
	TConstArrayView<FVector2f> CornerValues;
};

struct FMaterialCacheFieldBakeSettings
{
	/** Upper bound on lattice cells per axis */
	int32 MaxCellCount = 512;

	/** Dense volume budget for one field */
	int32 MaxAtlasBytes = 16 * 1024 * 1024;

	/** Lattice table budget for one field */
	int32 MaxTableBytes = 8 * 1024 * 1024;

	/** Sparse storage competes with the dense volume on bytes */
	bool bAllowSparse = true;
};

struct FMaterialCacheFieldBakedData
{
	UE_API void Serialize(FArchive& Ar);
	UE_API static FGuid GetVersionKey();

	/** Residency and dedup identity */
	FGuid Guid;

	/** Shape of the field */
	FMaterialCacheFieldDesc Desc;

	/** PF_G16R16 texels of the dense volume */
	TArray<uint8> Payload;

	/** One block per 4x4x4 cells of Desc.CellGrid */
	TArray<FMaterialCacheFieldMomentsBlock> MomentsBlocks;

	/** One record per cell with moments */
	TArray<FMaterialCacheFieldMomentsRecord> Moments;

	/** Cell occupancy bits, finest level first */
	TArray<uint32> OccupancyMips;

	/** Sparse lattice table and extension slots */
	TArray<FUintVector4> LeafSlots;

	/** Sparse corner records */
	TArray<FUintVector4> LeafRecords;
};

struct FMaterialCacheFieldLeafTreeLattice
{
	/** Source depth one cell spans */
	int32 Depth = 0;

	/** Lattice cell at the cell grid's min corner */
	FIntVector Origin = FIntVector::ZeroValue;

	/** Cells per axis */
	FIntVector CellGrid = FIntVector::ZeroValue;
};

struct FMaterialCacheFieldLeafTreeBake
{
	/** Lattice table and extension slots */
	TArray<FUintVector4> Slots;

	/** Corner records of every leaf */
	TArray<FUintVector4> Records;

	/** Channel values clamped into [0, 1] */
	int32 OutOfRangeCount = 0;
};

inline uint16 QuantizeMaterialCacheFieldChannel(float Value, int32& InOutOutOfRangeCount)
{
	if (Value < 0.0f || Value > 1.0f)
	{
		InOutOutOfRangeCount++;
	}

	const float Clamped = FMath::Clamp(Value, 0.0f, 1.0f);

	return static_cast<uint16>(FMath::RoundToInt(Clamped * static_cast<float>(MATERIAL_CACHE_FIELD_MAX_VALUE)));
}

UE_API bool BuildMaterialCacheFieldData(
	const FMaterialCacheFieldSource& Source,
	const FMaterialCacheFieldBakeSettings& Settings,
	FMaterialCacheFieldBakedData& OutData
);

/** Writes a bake into the field, with its blob and footprint */
UE_API void SetMaterialCacheFieldFromBake(UMaterialCacheField& Field, const FMaterialCacheFieldBakedData& Data);

void WriteMaterialCacheFieldBlob(const FMaterialCacheFieldBakedData& Data, TArray<uint8>& OutBytes);

bool BuildMaterialCacheFieldFootprint(const FMaterialCacheFieldDesc& Desc, const FMaterialCacheFieldBlobView& Blob, FMaterialCacheFieldFootprint& OutFootprint);

bool BuildMaterialCacheFieldLeafTree(const FMaterialCacheFieldSource& Source, const FMaterialCacheFieldLeafTreeLattice& Lattice, FMaterialCacheFieldLeafTreeBake& OutBake);

#undef UE_API
