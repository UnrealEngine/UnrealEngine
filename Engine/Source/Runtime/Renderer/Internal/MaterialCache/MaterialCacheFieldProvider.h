// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "HAL/CriticalSection.h"
#include "MaterialCache/IMaterialCacheFieldProvider.h"
#include "MaterialCache/MaterialCacheField.h"
#include "MaterialCache/MaterialCacheStats.h"
#include "MaterialCacheDefinitions.h"
#include "Math/IntPoint.h"
#include "Math/IntVector.h"
#include "Math/Vector.h"
#include "Misc/Guid.h"
#include "RHIResources.h"
#include "Templates/SharedPointer.h"

class FRDGBuilder;
class FRHICommandListImmediate;

struct FMaterialCacheFieldBindingData
{
	/** Brick atlas, PF_G16R16 */
	FRHITexture* AtlasTexture = nullptr;

	/** Packed field headers, indexed by primitive tag offset */
	FRHIShaderResourceView* EntryBufferSRV = nullptr;

	/** One FMaterialCacheFieldBrickSlot per brick of every resident field */
	FRHIShaderResourceView* BrickTableSRV = nullptr;

	/** One FMaterialCacheFieldBrickBlock per 4x4x4 bricks of every resident field */
	FRHIShaderResourceView* BrickBlocksSRV = nullptr;

	/** One FMaterialCacheFieldBrickMomentsRecord per brick with moments of every resident field */
	FRHIShaderResourceView* BrickMomentsSRV = nullptr;

	/** Brick occupancy mip bits of every resident field */
	FRHIShaderResourceView* OccupancyMipsSRV = nullptr;

	FVector3f InvAtlasSize = FVector3f::ZeroVector;
};

class FMaterialCacheFieldProvider final : public IMaterialCacheFieldProvider
{
public:
	struct FTableOffsets
	{
		uint32 Slots = 0;
		uint32 Blocks = 0;
		uint32 Moments = 0;
		uint32 Mips = 0;
	};
	
	FMaterialCacheFieldUniformData GetUniformData(const UMaterialCacheField* Field) override;
	void AddFieldInvalidationCallback(FMaterialCacheFieldProviderInvalidationDelegate Delegate, void* Baton) override;
	void RemoveFieldInvalidationCallbacks(void* Baton) override;
	
public:
	void Register(const TSharedPtr<const FMaterialCacheFieldData>& Field);
	void Unregister(const TSharedPtr<const FMaterialCacheFieldData>& Field);
	void SetFieldEntry(uint32 TagOffset, const TSharedPtr<const FMaterialCacheFieldData>& Field);
	bool GetBrickTableOffsets(const FGuid& Guid, FTableOffsets& OutOffsets);
	void Update(FRDGBuilder& GraphBuilder);

	FMaterialCacheFieldBindingData GetBindingData();

	struct FMemoryUsage
	{
		uint64 GetTotalBytes() const
		{
			return AtlasTextureBytes + EntryBufferBytes + BrickTableBufferBytes + PayloadBytes + PoolBytes;
		}

		uint64 AtlasTextureBytes = 0;
		uint64 AtlasResidentBytes = 0;
		uint64 EntryBufferBytes = 0;
		uint64 BrickTableBufferBytes = 0;
		uint64 BrickTableResidentBytes = 0;
		uint64 PayloadBytes = 0;
		uint64 PoolBytes = 0;
	};

	void GetDebugVisualizeTagOffsets(TArray<uint32>& OutTagOffsets, int32 TargetFieldIndex = INDEX_NONE);

public:
	FMaterialCacheFieldProvider();

	static void Initialize();

	static void Shutdown();

	static FMaterialCacheFieldProvider& Get();

private:
	struct FResidency
	{
		TSharedPtr<const FMaterialCacheFieldData> Field;
		uint32 BrickTableOffset = 0;
		uint32 BrickBlocksOffset = 0;
		uint32 BrickMomentsOffset = 0;
		uint32 OccupancyMipsOffset = 0;
		uint64 AtlasTexels = 0;
		int32 RefCount = 0;
		bool bResident = false;
	};

	struct FBrickPage
	{
		int32 Stride = 0;
		int32 ZOrigin = 0;
		FIntPoint Cells = FIntPoint::ZeroValue;
		TArray<uint32> FreeCells;
		int32 LiveCells = 0;
	};

	struct FFreeRange
	{
		uint32 Offset = 0;
		int32 Count = 0;
	};

	static bool AllocateRange(TArray<FFreeRange>& Ranges, int32 Count, uint32& OutOffset);

	static void FreeRange(TArray<FFreeRange>& Ranges, uint32 Offset, int32 Count);

	void CreateAtlasIfNeeded();

	void CreateEntryBufferOrResize();

	void CreateBrickTableBuffersOrResize();

	template <typename ElementType>
	static bool AllocatePoolRange(TArray<ElementType>& Pool, TArray<FFreeRange>& Ranges, int32 Count, uint32& OutOffset);

	static FTableOffsets GetTableOffsets(const FResidency& Residency);

	bool AllocateBricks(const FMaterialCacheFieldData& Field, uint32 BrickTableOffset, uint64& OutTexels);

	void FreeBricks(uint32 BrickTableOffset, int32 Count);

	bool AllocateBrickCell(int32 Stride, FIntVector& OutOrigin);

	void FreeBrickCell(const FIntVector& Origin, int32 Stride);

	bool TryAddPage(int32 Stride);

	static void ExtendPage(FBrickPage& Page, const FIntPoint& Cells);

	void ExtendPagesToAtlasXY();

	void UploadFieldBricks(FRHICommandListImmediate& RHICmdList, const FMaterialCacheFieldData& Field, uint32 BrickTableOffset);

	bool GrowAtlasForStride(int32 Stride);

	bool RecreateAtlas(const FIntVector& NewSize);

	void BroadcastFieldInvalidation();

	FMemoryUsage ComputeMemoryUsage() const;

	void UpdateMemoryStats();

private:
	FCriticalSection Mutex;

	/** Residency by field guid */
	TMap<FGuid, FResidency> Fields;

	/** Fields whose payload is not on the device yet */
	TArray<FGuid> PendingUploads;

	/** Host side headers, indexed by primitive tag offset */
	TArray<UE::HLSL::FMaterialCacheFieldEntry> Entries;

	bool bEntriesDirty = false;

	FBufferRHIRef             EntryBuffer;

	FRHIShaderResourceViewRef EntryBufferSRV;

	/** Host side brick table pool, shared by every resident field */
	TArray<FMaterialCacheFieldBrickSlot> BrickTable;

	bool bBrickTableDirty = false;

	FBufferRHIRef             BrickTableBuffer;

	FRHIShaderResourceViewRef BrickTableBufferSRV;

	TArray<FFreeRange> FreeBrickTableRanges;

	/** Host side brick block pool, shared by every resident field */
	TArray<FMaterialCacheFieldBrickBlock> BrickBlocks;

	TArray<FFreeRange> FreeBrickBlockRanges;

	FBufferRHIRef             BrickBlocksBuffer;

	FRHIShaderResourceViewRef BrickBlocksBufferSRV;

	/** Host side brick moments pool, shared by every resident field */
	TArray<FMaterialCacheFieldBrickMomentsRecord> BrickMoments;

	TArray<FFreeRange> FreeBrickMomentsRanges;

	FBufferRHIRef             BrickMomentsBuffer;

	FRHIShaderResourceViewRef BrickMomentsBufferSRV;

	/** Host side occupancy mip pool, shared by every resident field */
	TArray<uint32> OccupancyMips;

	TArray<FFreeRange> FreeOccupancyMipRanges;

	FBufferRHIRef             OccupancyMipsBuffer;

	FRHIShaderResourceViewRef OccupancyMipsBufferSRV;

	FTextureRHIRef AtlasTexture;

	FIntVector AtlasSize = FIntVector::ZeroValue;

	TArray<FFreeRange> FreeZRanges;

	TArray<FBrickPage> Pages;

	struct FInvalidationListener
	{
		FMaterialCacheFieldProviderInvalidationDelegate Delegate = nullptr;

		void* Baton = nullptr;
	};

	TArray<FInvalidationListener> InvalidationListeners;

	FMaterialCacheMemoryStat AtlasUnusedStat;

	FMaterialCacheMemoryStat AtlasResidentStat;

	FMaterialCacheMemoryStat BrickTableUnusedStat;

	FMaterialCacheMemoryStat EntryBufferStat;

	FMaterialCacheMemoryStat PayloadStat;

	FMaterialCacheMemoryStat PoolStat;
};
