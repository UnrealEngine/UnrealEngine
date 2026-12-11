// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialCache/MaterialCacheField.h"
#include "MaterialCache/MaterialCacheFieldBulk.h"
#include "Materials/IMaterialHost.h"
#include "ProfilingDebugging/ResourceSize.h"
#include "RenderAssetsLogs.h"
#include "Serialization/Archive.h"
#include "Serialization/CustomVersion.h"

struct FMaterialCacheFieldCustomVersion
{
	enum Type
	{
		Base = 0,
		BulkPayload,
		LeafTree,
		DenseLeafTree,
		VersionPlusOne,
		LatestVersion = VersionPlusOne - 1
	};

	/** Identifies the field serialization version */
	static const FGuid GUID;
};

const FGuid FMaterialCacheFieldCustomVersion::GUID(0xE38CB24D, 0x7D1549B3, 0x85A50D40, 0x4507D6A5);

static FCustomVersionRegistration GRegisterMaterialCacheFieldCustomVersion(FMaterialCacheFieldCustomVersion::GUID, FMaterialCacheFieldCustomVersion::LatestVersion, TEXT("MaterialCacheField"));

FArchive& operator<<(FArchive& Ar, FMaterialCacheFieldMomentsRecord& Record)
{
	Ar << Record.Moments;
	Ar << Record.Boundary;
	Ar << Record.Frame;
	Ar << Record.Pad;

	return Ar;
}

FArchive& operator<<(FArchive& Ar, FMaterialCacheFieldMomentsBlock& Block)
{
	Ar << Block.MaskLow;
	Ar << Block.MaskHigh;
	Ar << Block.First;
	Ar << Block.Pad;

	return Ar;
}

int32 GetMaterialCacheFieldMipLevelCount(const FIntVector& CellGrid)
{
	FIntVector Grid = CellGrid;
	int32 Levels = 1;

	while (Grid.GetMax() > 1 && Levels < static_cast<int32>(MATERIAL_CACHE_GLOBAL_GRID_MAX_MIP_LEVELS))
	{
		Grid = FIntVector((Grid.X + 1) / 2, (Grid.Y + 1) / 2, (Grid.Z + 1) / 2);
		Levels++;
	}

	return Levels;
}

bool UMaterialCacheField::IsValid() const
{
	const bool bHasVolume = Desc.Storage == EMaterialCacheFieldStorage::Sparse || Desc.DenseResolution.GetMin() > 0;

	return Desc.CellGrid.GetMin() > 0 && bHasVolume && GetBlobBytes() > 0;
}

void UMaterialCacheField::TakeBlobFromBulk()
{
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(static_cast<int32>(BulkData.GetBulkDataSize()));
	FMemory::Memcpy(Bytes.GetData(), BulkData.LockReadOnly(), Bytes.Num());
	BulkData.Unlock();
	BulkData.UnloadBulkData();

	Blob = MakeShared<const TArray<uint8>>(MoveTemp(Bytes));
}

void UMaterialCacheField::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FMaterialCacheFieldCustomVersion::GUID);

	Super::Serialize(Ar);

	// Saved before the current blob layout? Loads empty until re-baked
	const int32 Version = Ar.IsLoading() ? Ar.CustomVer(FMaterialCacheFieldCustomVersion::GUID) : FMaterialCacheFieldCustomVersion::LatestVersion;
	if (Version < FMaterialCacheFieldCustomVersion::DenseLeafTree)
	{
		UE_LOGF(LogMaterial, Warning, "Material cache field %ls predates the current blob layout and needs a re-bake", *GetPathName());

		// The bulk era tail must still be consumed, the linker checks the export size
		if (Version >= FMaterialCacheFieldCustomVersion::BulkPayload)
		{
			FByteBulkData StaleBulk;
			StaleBulk.Serialize(Ar, this);

			TSharedPtr<const FMaterialCacheFieldFootprint> StaleFootprint;
			SerializeMaterialCacheFieldFootprint(Ar, StaleFootprint);
		}

		return;
	}

	// Archives that carry the payload take it from the blob, the bulk stays empty otherwise
	const bool bCarriesPayload = Ar.IsTransacting() || (Ar.IsPersistent() && !Ar.IsObjectReferenceCollector() && !Ar.ShouldSkipBulkData());
	if (Ar.IsSaving() && bCarriesPayload && Blob.IsValid() && !Blob->IsEmpty())
	{
		BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(BulkData.Realloc(Blob->Num()), Blob->GetData(), Blob->Num());
		BulkData.Unlock();
	}

	if (Ar.IsSaving())
	{
		BulkData.SetBulkDataFlags(BULKDATA_Force_NOT_InlinePayload);
	}

	BulkData.Serialize(Ar, this);

	if (Ar.IsSaving())
	{
		BulkData.UnloadBulkData();
	}

	SerializeMaterialCacheFieldFootprint(Ar, Footprint);

	if (!Ar.IsLoading())
	{
		return;
	}

	// Payloads that arrive in memory become the shared blob, disk backed ones wait for the first snapshot
	Blob.Reset();

	if (BulkData.IsBulkDataLoaded() && BulkData.GetBulkDataSize() > 0)
	{
		TakeBlobFromBulk();
	}
}

#if WITH_EDITOR
void UMaterialCacheField::SetBakedBlob(const FGuid& InGuid, const FMaterialCacheFieldDesc& InDesc, TArray<uint8>&& Bytes, TSharedPtr<const FMaterialCacheFieldFootprint> InFootprint)
{
	Guid = InGuid;
	Desc = InDesc;

	Footprint = MoveTemp(InFootprint);
	Blob.Reset();

	if (!Bytes.IsEmpty())
	{
		Blob = MakeShared<const TArray<uint8>>(MoveTemp(Bytes));
	}

	// Whatever the bulk pointed at on disk no longer describes this field
	BulkData = FByteBulkData();
}
#endif // WITH_EDITOR

TSharedPtr<const FMaterialCacheFieldBulkSource> UMaterialCacheField::MakeBulkSource() const
{
	if (Blob.IsValid())
	{
		return MakeShared<const FMaterialCacheFieldBulkSource>(Blob);
	}

	// Cooked payloads stay in their container and are read by descriptor
	FMaterialCacheFieldReadDescriptor Read;
	Read.ChunkId = BulkData.CreateChunkId();
	Read.Offset  = BulkData.GetBulkDataOffsetInFile();
	Read.Size    = BulkData.GetBulkDataSize();

	return MakeShared<const FMaterialCacheFieldBulkSource>(Read);
}

TSharedPtr<const FMaterialCacheFieldData> UMaterialCacheField::CreateRenderData()
{
	if (!IsValid())
	{
		return nullptr;
	}

	// Reserved on first use, every snapshot must carry the same one
	AllocatePrimitiveTagOffset();

#if WITH_EDITOR
	// Editor re-saves move the payload on disk, so it lives in memory here
	if (!Blob.IsValid() && BulkData.GetBulkDataSize() > 0)
	{
		TakeBlobFromBulk();
	}
#endif // WITH_EDITOR

	TSharedPtr<FMaterialCacheFieldData> Data = MakeShared<FMaterialCacheFieldData>();
	Data->Guid               = Guid;
	Data->Desc               = Desc;
	Data->Footprint          = Footprint;
	Data->Bulk               = MakeBulkSource();
	Data->PrimitiveTagOffset = PrimitiveTagOffset;
	Data->LocalToWorld       = LocalToWorld;
	Data->PeerGroup          = PeerGroup;

	return Data;
}

void UMaterialCacheField::BeginDestroy()
{
	// May be called from any thread
	if (PrimitiveTagOffset != MATERIAL_CACHE_FIELD_INVALID_TAG)
	{
		UE::Materials::GetMaterialHost().FreeMaterialCachePrimitiveTagOffset(PrimitiveTagOffset);
		PrimitiveTagOffset = MATERIAL_CACHE_FIELD_INVALID_TAG;
	}

	Super::BeginDestroy();
}

void UMaterialCacheField::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	Super::GetResourceSizeEx(CumulativeResourceSize);

	const int64 BlobBytes      = (Blob.IsValid() ? Blob->GetAllocatedSize() : 0) + (BulkData.IsBulkDataLoaded() ? BulkData.GetBulkDataSize() : 0);
	const int64 FootprintBytes = Footprint.IsValid() ? Footprint->Nodes.GetAllocatedSize() : 0;

	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(BlobBytes + FootprintBytes);
}

uint32 UMaterialCacheField::AllocatePrimitiveTagOffset()
{
	if (PrimitiveTagOffset != MATERIAL_CACHE_FIELD_INVALID_TAG)
	{
		return PrimitiveTagOffset;
	}

	// May be called from any thread
	PrimitiveTagOffset = UE::Materials::GetMaterialHost().AllocateMaterialCachePrimitiveTagOffset();

	return PrimitiveTagOffset;
}

FBox GetMaterialCacheFieldWorldBounds(const FMaterialCacheFieldData& Field)
{
	const FVector LocalMin(Field.Desc.Offset);

	FVector Extent = FVector::ZeroVector;
	for (int32 i = 0; i < 3; ++i)
	{
		Extent[i] = FMath::IsNearlyZero(Field.Desc.InvExtent[i]) ? 0.0 : 1.0 / Field.Desc.InvExtent[i];
	}

	FBox Out(ForceInit);
	for (int32 Corner = 0; Corner < MATERIAL_CACHE_FIELD_CELL_CORNERS; ++Corner)
	{
		const FVector Local(
			LocalMin.X + ((Corner & 1) ? Extent.X : 0.0),
			LocalMin.Y + ((Corner & 2) ? Extent.Y : 0.0),
			LocalMin.Z + ((Corner & 4) ? Extent.Z : 0.0)
		);

		Out += Field.LocalToWorld.TransformPosition(Local);
	}

	return Out;
}
