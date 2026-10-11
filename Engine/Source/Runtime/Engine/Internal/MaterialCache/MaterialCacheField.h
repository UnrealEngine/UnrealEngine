// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "MaterialCache/MaterialCacheFieldFootprint.h"
#include "Math/Box.h"
#include "Math/IntVector.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"
#include "Serialization/BulkData.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "MaterialCacheDefinitions.h"
#include "MaterialCacheField.generated.h"

class FArchive;
class FMaterialCacheFieldBulkSource;
struct FMaterialCacheFieldBlobView;

#define UE_API ENGINE_API

UENUM()
enum class EMaterialCacheFieldPayload : uint8
{
	UV
};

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
	/** Upper bound on bricks per axis */
	int32 MaxBrickCount = 512;

	/** Atlas budget for one field */
	int32 MaxAtlasBytes = 16 * 1024 * 1024;

	/** Brick table budget for one field */
	int32 MaxBrickTableBytes = 8 * 1024 * 1024;
};

USTRUCT()
struct FMaterialCacheFieldBrickSlot
{
	GENERATED_BODY()

	friend UE_API FArchive& operator<<(FArchive& Ar, FMaterialCacheFieldBrickSlot& Slot);

	/** Atlas texel origin, ten bits per axis */
	UPROPERTY()
	uint32 Origin = MATERIAL_CACHE_FIELD_EMPTY_BRICK;

	/** Cell count shift, sharing flag and packed normal */
	UPROPERTY()
	uint32 Meta = 0;
};

USTRUCT()
struct FMaterialCacheFieldBrickMomentsRecord
{
	GENERATED_BODY()

	friend UE_API FArchive& operator<<(FArchive& Ar, FMaterialCacheFieldBrickMomentsRecord& Record);

	/** Packed surface mean and in-plane variances */
	UPROPERTY()
	uint32 Moments = 0;

	/** Packed boundary plane */
	UPROPERTY()
	uint32 Boundary = 0;
};

USTRUCT()
struct FMaterialCacheFieldBrickBlock
{
	GENERATED_BODY()

	friend UE_API FArchive& operator<<(FArchive& Ar, FMaterialCacheFieldBrickBlock& Block);

	/** Bricks 0 to 31 of the block carrying moments */
	UPROPERTY()
	uint32 MaskLow = 0;

	/** Bricks 32 to 63 of the block carrying moments */
	UPROPERTY()
	uint32 MaskHigh = 0;

	/** First moments record of the block */
	UPROPERTY()
	uint32 First = 0;

	/** Keeps the block at one uint4 */
	UPROPERTY()
	uint32 Pad = 0;
};

USTRUCT()
struct FMaterialCacheFieldDesc
{
	GENERATED_BODY()

	/** Min corner of the field box in local space */
	UPROPERTY(VisibleAnywhere, Category = "Material Cache")
	FVector3f Offset = FVector3f::ZeroVector;

	/** Reciprocal extent of the field box per axis */
	UPROPERTY(VisibleAnywhere, Category = "Material Cache")
	FVector3f InvExtent = FVector3f::ZeroVector;

	/** Bricks per axis */
	UPROPERTY(VisibleAnywhere, Category = "Material Cache")
	FIntVector BrickGrid = FIntVector::ZeroValue;

	/** Texels per axis of the baked atlas block */
	UPROPERTY(VisibleAnywhere, Category = "Material Cache")
	FIntVector AtlasSize = FIntVector::ZeroValue;

	/** What the texels hold */
	UPROPERTY(VisibleAnywhere, Category = "Material Cache")
	EMaterialCacheFieldPayload PayloadKind = EMaterialCacheFieldPayload::UV;
};

struct FMaterialCacheFieldBakedData
{
	UE_API void Serialize(FArchive& Ar);
	UE_API static FGuid GetVersionKey();

	/** Residency and dedup identity */
	FGuid Guid;

	/** Shape of the field */
	FMaterialCacheFieldDesc Desc;

	/** PF_G16R16 texels in atlas order */
	TArray<uint8> Payload;

	/** One slot per brick of Desc.BrickGrid */
	TArray<FMaterialCacheFieldBrickSlot> BrickTable;

	/** One block per 4x4x4 bricks of Desc.BrickGrid */
	TArray<FMaterialCacheFieldBrickBlock> BrickBlocks;

	/** One record per brick with moments */
	TArray<FMaterialCacheFieldBrickMomentsRecord> BrickMoments;

	/** Brick occupancy bits, finest level first */
	TArray<uint32> OccupancyMips;
};

struct FMaterialCacheFieldData
{
	/** Residency and dedup identity */
	FGuid Guid;

	/** Shape of the field */
	FMaterialCacheFieldDesc Desc;

	/** Conservative UV bounds of the field by region */
	TSharedPtr<const FMaterialCacheFieldFootprint> Footprint;

	/** Reader of the baked payload and tables */
	TSharedPtr<const FMaterialCacheFieldBulkSource> Bulk;

	/** Tag offset reserved by the source field */
	uint32 PrimitiveTagOffset = MATERIAL_CACHE_FIELD_INVALID_TAG;

	/** Where the field sits in the world */
	FTransform LocalToWorld = FTransform::Identity;

	/** Fields describing one surface share a group */
	uint32 PeerGroup = 0;
};

UCLASS(MinimalAPI, Experimental)
class UMaterialCacheField : public UObject
{
	GENERATED_BODY()

public:
	UE_API virtual void Serialize(FArchive& Ar) override;

	UE_API virtual void BeginDestroy() override;

	UE_API virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;

	UE_API bool IsValid() const;

	UE_API bool Build(const FMaterialCacheFieldSource& Source, const FMaterialCacheFieldBakeSettings& Settings);

	UE_API void SetFromRenderData(const FMaterialCacheFieldBakedData& Data);

	UE_API TSharedPtr<const FMaterialCacheFieldData> CreateRenderData();

	UE_API uint32 AllocatePrimitiveTagOffset();

	uint32 GetPrimitiveTagOffset() const { return PrimitiveTagOffset; }

	int64 GetBlobBytes() const { return Blob.IsValid() ? Blob->Num() : BulkData.GetBulkDataSize(); }

	int32 GetFootprintNodeCount() const { return Footprint.IsValid() ? Footprint->Nodes.Num() : 0; }

public:
	/** Residency and build invalidation identity */
	UPROPERTY(VisibleAnywhere, Category = "Material Cache")
	FGuid Guid;

	/** Shape of the field */
	UPROPERTY(VisibleAnywhere, Category = "Material Cache")
	FMaterialCacheFieldDesc Desc;

public:
	/** Fields describing one surface share a group */
	uint32 PeerGroup = 0;

	/** Where the field sits in the world */
	FTransform LocalToWorld = FTransform::Identity;

private:
	UE_API void TakeBlobFromBulk();

	UE_API TSharedPtr<const FMaterialCacheFieldBulkSource> MakeBulkSource() const;

	/** Session reservation identifying the field */
	UPROPERTY(Transient, VisibleAnywhere, Category = "Material Cache")
	uint32 PrimitiveTagOffset = MATERIAL_CACHE_FIELD_INVALID_TAG;

	/** Payload and tables as one blob, written through on save */
	FByteBulkData BulkData;

	/** The same blob while it is held in memory */
	TSharedPtr<const TArray<uint8>> Blob;

	/** Conservative UV bounds of the field by region */
	TSharedPtr<const FMaterialCacheFieldFootprint> Footprint;
};

inline uint32 PackMaterialCacheFieldBrickOrigin(const FIntVector& Origin)
{
	return (static_cast<uint32>(Origin.X) & MATERIAL_CACHE_FIELD_BRICK_SLOT_MASK)
		| ((static_cast<uint32>(Origin.Y) & MATERIAL_CACHE_FIELD_BRICK_SLOT_MASK) << MATERIAL_CACHE_FIELD_BRICK_SLOT_BITS)
		| ((static_cast<uint32>(Origin.Z) & MATERIAL_CACHE_FIELD_BRICK_SLOT_MASK) << (2u * MATERIAL_CACHE_FIELD_BRICK_SLOT_BITS));
}

inline FIntVector UnpackMaterialCacheFieldBrickOrigin(uint32 Packed)
{
	return FIntVector(
		Packed & MATERIAL_CACHE_FIELD_BRICK_SLOT_MASK,
		(Packed >> MATERIAL_CACHE_FIELD_BRICK_SLOT_BITS) & MATERIAL_CACHE_FIELD_BRICK_SLOT_MASK,
		(Packed >> (2u * MATERIAL_CACHE_FIELD_BRICK_SLOT_BITS)) & MATERIAL_CACHE_FIELD_BRICK_SLOT_MASK
	);
}

UE_API FBox GetMaterialCacheFieldWorldBounds(const FMaterialCacheFieldData& Field);

UE_API int32 GetMaterialCacheFieldMipLevelCount(const FIntVector& BrickGrid);

UE_API bool BuildMaterialCacheFieldData(
	const FMaterialCacheFieldSource& Source,
	const FMaterialCacheFieldBakeSettings& Settings,
	FMaterialCacheFieldBakedData& OutData
);

#undef UE_API
