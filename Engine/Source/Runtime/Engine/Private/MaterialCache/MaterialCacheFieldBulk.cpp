// Copyright Epic Games, Inc. All Rights Reserved.

#include "MaterialCache/MaterialCacheFieldBulk.h"

static constexpr uint32 GMaterialCacheFieldBlobMagic = 0x4C464D43u;

struct FMaterialCacheFieldBlobHeader
{
	/** Identifies a field blob */
	uint32 Magic = 0;

	/** Bytes of PF_G16R16 texels */
	uint32 PayloadBytes = 0;

	/** Brick slots */
	uint32 SlotCount = 0;

	/** Brick blocks */
	uint32 BlockCount = 0;

	/** Moments records */
	uint32 MomentsCount = 0;

	/** Occupancy mip words */
	uint32 MipWords = 0;

	/** Keeps the header at 32 bytes */
	uint32 Pad0 = 0;

	/** Keeps the header at 32 bytes */
	uint32 Pad1 = 0;
};

template <typename ElementType>
static void AppendBlobArray(TConstArrayView<ElementType> Elements, TArray<uint8>& InOutBytes)
{
	InOutBytes.Append(reinterpret_cast<const uint8*>(Elements.GetData()), Elements.Num() * sizeof(ElementType));
}

template <typename ElementType>
static TConstArrayView<ElementType> ViewBlobArray(TConstArrayView<uint8> Bytes, int64& InOutOffset, int64 Count)
{
	const ElementType* Data = reinterpret_cast<const ElementType*>(Bytes.GetData() + InOutOffset);
	InOutOffset += Count * sizeof(ElementType);

	return TConstArrayView<ElementType>(Data, static_cast<int32>(Count));
}

void WriteMaterialCacheFieldBlob(const FMaterialCacheFieldBakedData& Data, TArray<uint8>& OutBytes)
{
	FMaterialCacheFieldBlobHeader Header;
	Header.Magic        = GMaterialCacheFieldBlobMagic;
	Header.PayloadBytes = static_cast<uint32>(Data.Payload.Num());
	Header.SlotCount    = static_cast<uint32>(Data.BrickTable.Num());
	Header.BlockCount   = static_cast<uint32>(Data.BrickBlocks.Num());
	Header.MomentsCount = static_cast<uint32>(Data.BrickMoments.Num());
	Header.MipWords     = static_cast<uint32>(Data.OccupancyMips.Num());

	OutBytes.Reset();
	OutBytes.Reserve(sizeof(Header)
		+ Data.Payload.Num()
		+ Data.BrickTable.Num() * sizeof(FMaterialCacheFieldBrickSlot)
		+ Data.BrickBlocks.Num() * sizeof(FMaterialCacheFieldBrickBlock)
		+ Data.BrickMoments.Num() * sizeof(FMaterialCacheFieldBrickMomentsRecord)
		+ Data.OccupancyMips.Num() * sizeof(uint32));

	OutBytes.Append(reinterpret_cast<const uint8*>(&Header), sizeof(Header));
	AppendBlobArray(MakeConstArrayView(Data.Payload), OutBytes);
	AppendBlobArray(MakeConstArrayView(Data.BrickTable), OutBytes);
	AppendBlobArray(MakeConstArrayView(Data.BrickBlocks), OutBytes);
	AppendBlobArray(MakeConstArrayView(Data.BrickMoments), OutBytes);
	AppendBlobArray(MakeConstArrayView(Data.OccupancyMips), OutBytes);
}

bool ParseMaterialCacheFieldBlob(TConstArrayView<uint8> Bytes, FMaterialCacheFieldBlobView& OutView)
{
	OutView = FMaterialCacheFieldBlobView();

	if (Bytes.Num() < static_cast<int32>(sizeof(FMaterialCacheFieldBlobHeader)))
	{
		return false;
	}

	FMaterialCacheFieldBlobHeader Header;
	FMemory::Memcpy(&Header, Bytes.GetData(), sizeof(Header));

	if (Header.Magic != GMaterialCacheFieldBlobMagic || (Header.PayloadBytes % MATERIAL_CACHE_FIELD_TEXEL_BYTES) != 0)
	{
		return false;
	}

	const int64 ExpectedBytes = static_cast<int64>(sizeof(Header))
		+ Header.PayloadBytes
		+ static_cast<int64>(Header.SlotCount) * sizeof(FMaterialCacheFieldBrickSlot)
		+ static_cast<int64>(Header.BlockCount) * sizeof(FMaterialCacheFieldBrickBlock)
		+ static_cast<int64>(Header.MomentsCount) * sizeof(FMaterialCacheFieldBrickMomentsRecord)
		+ static_cast<int64>(Header.MipWords) * sizeof(uint32);

	if (ExpectedBytes != Bytes.Num())
	{
		return false;
	}

	int64 Offset = sizeof(Header);
	OutView.Payload       = ViewBlobArray<uint8>(Bytes, Offset, Header.PayloadBytes);
	OutView.BrickTable    = ViewBlobArray<FMaterialCacheFieldBrickSlot>(Bytes, Offset, Header.SlotCount);
	OutView.BrickBlocks   = ViewBlobArray<FMaterialCacheFieldBrickBlock>(Bytes, Offset, Header.BlockCount);
	OutView.BrickMoments  = ViewBlobArray<FMaterialCacheFieldBrickMomentsRecord>(Bytes, Offset, Header.MomentsCount);
	OutView.OccupancyMips = ViewBlobArray<uint32>(Bytes, Offset, Header.MipWords);

	return true;
}

EMaterialCacheFieldBulkStatus FMaterialCacheFieldBulkSource::BeginRead(FMaterialCacheFieldBulkRequest& OutRequest) const
{
	// In memory, shared and immutable
	if (Blob.IsValid() && !Blob->IsEmpty())
	{
		OutRequest.Shared = Blob;

		return EMaterialCacheFieldBulkStatus::Ready;
	}

	if (!Read.ChunkId.IsValid() || Read.Size <= 0)
	{
		return EMaterialCacheFieldBulkStatus::Failed;
	}

	// The dispatcher allocates the target, so dropping the request mid-flight is safe
	FIoBatch Batch;
	OutRequest.Read = Batch.Read(Read.ChunkId, FIoReadOptions(Read.Offset, Read.Size), IoDispatcherPriority_Low);
	Batch.Issue();

	return EMaterialCacheFieldBulkStatus::Pending;
}

EMaterialCacheFieldBulkStatus FMaterialCacheFieldBulkSource::Poll(const FMaterialCacheFieldBulkRequest& Request)
{
	if (Request.Shared.IsValid())
	{
		return EMaterialCacheFieldBulkStatus::Ready;
	}

	const FIoStatus Status = Request.Read.Status();
	if (!Status.IsCompleted())
	{
		return EMaterialCacheFieldBulkStatus::Pending;
	}

	return Status.IsOk() ? EMaterialCacheFieldBulkStatus::Ready : EMaterialCacheFieldBulkStatus::Failed;
}

TConstArrayView<uint8> FMaterialCacheFieldBulkSource::GetBytes(const FMaterialCacheFieldBulkRequest& Request)
{
	if (Request.Shared.IsValid())
	{
		return TConstArrayView<uint8>(*Request.Shared);
	}

	const FIoBuffer* Result = Request.Read.GetResult();

	return Result ? TConstArrayView<uint8>(Result->GetData(), static_cast<int32>(Result->GetSize())) : TConstArrayView<uint8>();
}
