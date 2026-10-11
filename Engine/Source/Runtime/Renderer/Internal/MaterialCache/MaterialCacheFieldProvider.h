// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "HAL/CriticalSection.h"
#include "MaterialCache/IMaterialCacheFieldProvider.h"
#include "MaterialCache/MaterialCacheField.h"
#include "MaterialCache/MaterialCacheFieldBulk.h"
#include "MaterialCache/MaterialCacheStats.h"
#include "MaterialCacheDefinitions.h"
#include "Math/IntPoint.h"
#include "Math/IntVector.h"
#include "Math/Vector.h"
#include "Misc/Guid.h"
#include "RHIResources.h"
#include "Templates/SharedPointer.h"

class FOutputDevice;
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
	uint32 GetResidencyGeneration();
	void Update(FRDGBuilder& GraphBuilder);

	FMaterialCacheFieldBindingData GetBindingData();

	struct FMemoryUsage
	{
		uint64 GetTotalBytes() const
		{
			return AtlasTextureBytes + EntryBufferBytes + BrickTableBufferBytes + SnapshotBytes + LoadBytes + PoolBytes;
		}

		uint64 AtlasTextureBytes = 0;
		uint64 AtlasResidentBytes = 0;
		uint64 EntryBufferBytes = 0;
		uint64 BrickTableBufferBytes = 0;
		uint64 BrickTableResidentBytes = 0;
		uint64 SnapshotBytes = 0;
		uint64 LoadBytes = 0;
		uint64 PoolBytes = 0;
		uint64 BulkResidentBytes = 0;
	};

	void GetDebugVisualizeTagOffsets(TArray<uint32>& OutTagOffsets, int32 TargetFieldIndex = INDEX_NONE);

	void Report(FOutputDevice& Ar);

public:
	FMaterialCacheFieldProvider();

	static void Initialize();

	static void Shutdown();

	static FMaterialCacheFieldProvider& Get();

private:
	enum class EResidencyState : uint8
	{
		Pending,
		Loading,
		Resident,
		Failed
	};

	struct FPlacedBrick
	{
		/** Absolute atlas origin, ten bits per axis */
		uint32 Origin = 0;

		/** Baked slot meta the stride derives from */
		uint32 Meta = 0;
	};

	struct FStrideDemand
	{
		/** Texels per brick axis */
		int32 Stride = 0;

		/** Bricks of this stride */
		int32 Count = 0;
	};

	struct FTableCounts
	{
		int32 Slots = 0;
		int32 Blocks = 0;
		int32 Moments = 0;
		int32 Mips = 0;
	};

	struct FResidency
	{
		/** Snapshot the field was last registered with */
		TSharedPtr<const FMaterialCacheFieldData> Field;

		/** Blob read in flight */
		FMaterialCacheFieldBulkRequest Load;

		/** Occupied bricks and where they landed */
		TArray<FPlacedBrick> PlacedBricks;

		/** Occupied bricks per stride */
		TArray<FStrideDemand> Strides;

		/** First element of the field in each pool */
		FTableOffsets Tables;

		/** Elements of the field in each pool */
		FTableCounts Counts;

		/** Atlas texels the placed bricks cover */
		uint64 AtlasTexels = 0;

		/** Blob bytes the field was placed from */
		uint64 BlobBytes = 0;

		/** Cells of the occupied bricks */
		uint64 CellCount = 0;

		/** Eviction clock at the last release */
		uint64 LastUse = 0;

		/** Occupied bricks laid out unshared */
		int32 UnsharedCount = 0;

		/** Registrations holding the field */
		int32 RefCount = 0;

		/** Where the field is on its way to the device */
		EResidencyState State = EResidencyState::Pending;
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

	struct FPool
	{
		/** Elements the pool spans, free ranges included */
		int32 Size = 0;

		/** Elements no field holds */
		TArray<FFreeRange> FreeRanges;

		FBufferRHIRef Buffer;

		FRHIShaderResourceViewRef BufferSRV;
	};

	static const TCHAR* GetStateName(EResidencyState State, bool bEvictable);

	static bool AllocateRange(TArray<FFreeRange>& Ranges, int32 Count, uint32& OutOffset);

	static void FreeRange(TArray<FFreeRange>& Ranges, uint32 Offset, int32 Count);

	static bool AllocatePoolRange(FPool& Pool, int32 Count, uint32& OutOffset);

	static void FreePoolRange(FPool& Pool, uint32 Offset, int32 Count);

	template <typename ElementType>
	static void GrowPoolBuffer(FRHICommandListImmediate& RHICmdList, FPool& Pool, const TCHAR* Name);

	template <typename ElementType>
	static void UploadPoolRange(FRHICommandListImmediate& RHICmdList, const FPool& Pool, uint32 Offset, TConstArrayView<ElementType> Elements, const TCHAR* Name);

	static uint64 GetResidentTableBytes(const FTableCounts& Counts);

	static void GatherStrideDemand(const FMaterialCacheFieldBlobView& Blob, FResidency& InOutResidency);

	void CreateEntryBufferOrResize();

	void CreateAtlasIfNeeded(const TArray<FStrideDemand>& Demand);

	int32 GetFreeZ() const;

	int32 ComputeNeededZ(const TArray<FStrideDemand>& Demand, const FIntPoint& AtlasXY) const;

	FIntVector ChooseGrownAtlasSize(const TArray<FStrideDemand>& Demand, int32 NeededZ) const;

	bool EnsureAtlasCapacity(const TArray<FStrideDemand>& Demand);

	bool EvictOne();

	void ReleaseResidency(FResidency& Residency);

	bool AllocateBricks(const FMaterialCacheFieldBlobView& Blob, TArray<FMaterialCacheFieldBrickSlot>& OutSlots, TArray<FPlacedBrick>& OutPlaced, uint64& OutTexels);

	void FreeBricks(const TArray<FPlacedBrick>& Placed);

	bool AllocateBrickCell(int32 Stride, FIntVector& OutOrigin);

	void FreeBrickCell(const FIntVector& Origin, int32 Stride);

	bool TryAddPage(int32 Stride);

	static void ExtendPage(FBrickPage& Page, const FIntPoint& Cells);

	void ExtendPagesToAtlasXY();

	void UploadFieldBricks(FRHICommandListImmediate& RHICmdList, const FMaterialCacheFieldDesc& Desc, const FMaterialCacheFieldBlobView& Blob, const TArray<FMaterialCacheFieldBrickSlot>& Slots);

	bool GrowAtlasForStride(int32 Stride);

	bool RecreateAtlas(const FIntVector& NewSize);

	bool Place(FRHICommandListImmediate& RHICmdList, FResidency& Residency, TConstArrayView<uint8> Bytes);

	void RefreshEntries(const FGuid& Guid);

	bool UpdateResidencies(FRHICommandListImmediate& RHICmdList);

	void UploadEntries(FRHICommandListImmediate& RHICmdList);

	void BroadcastFieldInvalidation();

	FMemoryUsage ComputeMemoryUsage() const;

	void UpdateMemoryStats();

private:
	FCriticalSection Mutex;

	/** Residency by field guid */
	TMap<FGuid, FResidency> Fields;

	/** Host side headers, indexed by primitive tag offset */
	TArray<UE::HLSL::FMaterialCacheFieldEntry> Entries;

	/** Field each header was set from */
	TArray<TSharedPtr<const FMaterialCacheFieldData>> EntryFields;

	bool bEntriesDirty = false;

	FBufferRHIRef             EntryBuffer;

	FRHIShaderResourceViewRef EntryBufferSRV;

	/** Brick slots of every resident field */
	FPool BrickTablePool;

	/** Brick blocks of every resident field */
	FPool BrickBlocksPool;

	/** Moments records of every resident field */
	FPool BrickMomentsPool;

	/** Occupancy mip words of every resident field */
	FPool OccupancyMipsPool;

	FTextureRHIRef AtlasTexture;

	FIntVector AtlasSize = FIntVector::ZeroValue;

	TArray<FFreeRange> FreeZRanges;

	TArray<FBrickPage> Pages;

	/** Advances on every release, orders eviction */
	uint64 EvictionClock = 0;

	/** Advances whenever a field becomes or stops being resident */
	uint32 ResidencyGeneration = 0;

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

	FMaterialCacheMemoryStat SnapshotStat;

	FMaterialCacheMemoryStat LoadStat;

	FMaterialCacheMemoryStat PoolStat;
};
