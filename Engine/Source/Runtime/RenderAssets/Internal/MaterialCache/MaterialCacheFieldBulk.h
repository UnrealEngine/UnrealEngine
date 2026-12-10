// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "IO/IoDispatcher.h"
#include "MaterialCache/MaterialCacheField.h"
#include "Templates/SharedPointer.h"

#define UE_API RENDERASSETS_API

enum class EMaterialCacheFieldBulkStatus : uint8
{
	Pending,
	Ready,
	Failed
};

struct FMaterialCacheFieldBlobView
{
	/** PF_G16R16 texels of the dense volume */
	TConstArrayView<uint8> Payload;

	/** One block per 4x4x4 cells of the cell grid */
	TConstArrayView<FMaterialCacheFieldMomentsBlock> MomentsBlocks;

	/** One record per cell with moments */
	TConstArrayView<FMaterialCacheFieldMomentsRecord> Moments;

	/** Cell occupancy bits, finest level first */
	TConstArrayView<uint32> OccupancyMips;

	/** Sparse lattice table and extension slots */
	TConstArrayView<FUintVector4> LeafSlots;

	/** Sparse corner records */
	TConstArrayView<FUintVector4> LeafRecords;
};

struct FMaterialCacheFieldReadDescriptor
{
	/** Chunk holding the blob */
	FIoChunkId ChunkId;

	/** Byte offset of the blob in its chunk */
	int64 Offset = 0;

	/** Blob bytes */
	int64 Size = 0;
};

struct FMaterialCacheFieldBulkRequest
{
	/** Blob shared with the asset */
	TSharedPtr<const TArray<uint8>> Shared;

	/** Dispatcher read, owning its buffer until the last reference goes */
	FIoRequest Read;
};

class FMaterialCacheFieldBulkSource
{
public:
	explicit FMaterialCacheFieldBulkSource(const TSharedPtr<const TArray<uint8>>& InBlob) : Blob(InBlob)
	{
	}

	explicit FMaterialCacheFieldBulkSource(const FMaterialCacheFieldReadDescriptor& InRead) : Read(InRead)
	{
	}

	UE_API EMaterialCacheFieldBulkStatus BeginRead(FMaterialCacheFieldBulkRequest& OutRequest) const;

	UE_API static EMaterialCacheFieldBulkStatus Poll(const FMaterialCacheFieldBulkRequest& Request);

	UE_API static TConstArrayView<uint8> GetBytes(const FMaterialCacheFieldBulkRequest& Request);

	int64 GetBlobBytes() const { return Blob.IsValid() ? Blob->Num() : Read.Size; }

	int64 GetResidentBytes() const { return Blob.IsValid() ? Blob->Num() : 0; }

private:
	/** Immutable blob the asset holds in memory */
	TSharedPtr<const TArray<uint8>> Blob;

	/** Where the blob sits on disk when it is not in memory */
	FMaterialCacheFieldReadDescriptor Read;
};

UE_API bool ParseMaterialCacheFieldBlob(TConstArrayView<uint8> Bytes, FMaterialCacheFieldBlobView& OutView);

#undef UE_API
