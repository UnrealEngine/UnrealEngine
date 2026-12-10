// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "HAL/CriticalSection.h"
#include "MaterialCache/IMaterialCacheFieldProvider.h"
#include "MaterialCache/MaterialCacheField.h"
#include "MaterialCache/MaterialCacheFieldBulk.h"
#include "MaterialCache/MaterialCacheStats.h"
#include "MaterialCacheDefinitions.h"
#include "Math/IntRect.h"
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
	/** Dense volumes and leaf bricks, PF_G16R16 */
	FRHITexture* AtlasTexture = nullptr;

	/** Packed field headers, indexed by primitive tag offset */
	FRHIShaderResourceView* EntryBufferSRV = nullptr;

	/** One FMaterialCacheFieldMomentsBlock per 4x4x4 cells of every resident field */
	FRHIShaderResourceView* MomentsBlocksSRV = nullptr;

	/** One FMaterialCacheFieldMomentsRecord per cell with moments of every resident field */
	FRHIShaderResourceView* MomentsSRV = nullptr;

	/** Cell occupancy mip bits of every resident field */
	FRHIShaderResourceView* OccupancyMipsSRV = nullptr;

	/** Sparse slots of every resident field */
	FRHIShaderResourceView* LeafSlotsSRV = nullptr;

	/** Reciprocal atlas texel size per axis */
	FVector3f InvAtlasSize = FVector3f::ZeroVector;
};

class FMaterialCacheFieldProvider final : public IMaterialCacheFieldProvider
{
public:
	struct FTableOffsets
	{
		/** First moments block of the field */
		uint32 Blocks = 0;

		/** First moments record of the field */
		uint32 Moments = 0;

		/** First occupancy mip word of the field */
		uint32 Mips = 0;

		/** First uint4 of the field's sparse slots */
		uint32 LeafSlots = 0;
	};

	FMaterialCacheFieldUniformData GetUniformData(const UMaterialCacheField* Field) override;
	void AddFieldInvalidationCallback(FMaterialCacheFieldProviderInvalidationDelegate Delegate, void* Baton) override;
	void RemoveFieldInvalidationCallbacks(void* Baton) override;

public:
	void Register(const TSharedPtr<const FMaterialCacheFieldData>& Field);
	void Unregister(const TSharedPtr<const FMaterialCacheFieldData>& Field);
	void SetFieldEntry(uint32 TagOffset, const TSharedPtr<const FMaterialCacheFieldData>& Field);
	bool GetTableOffsets(const FGuid& Guid, FTableOffsets& OutOffsets);
	uint32 GetResidencyGeneration();
	void Update(FRDGBuilder& GraphBuilder);

	FMaterialCacheFieldBindingData GetBindingData();

	struct FMemoryUsage
	{
		uint64 GetTotalBytes() const
		{
			return AtlasTextureBytes + EntryBufferBytes + PoolBufferBytes + SnapshotBytes + LoadBytes + HostBytes;
		}

		/** Atlas texture as allocated */
		uint64 AtlasTextureBytes = 0;

		/** Dense volumes of the resident fields */
		uint64 DenseResidentBytes = 0;

		/** Leaf bricks of the resident fields */
		uint64 BricksResidentBytes = 0;

		/** Header buffer as allocated */
		uint64 EntryBufferBytes = 0;

		/** Pool buffers as allocated */
		uint64 PoolBufferBytes = 0;

		/** Grid tables of the resident fields */
		uint64 TablesResidentBytes = 0;

		/** Sparse slots of the resident fields */
		uint64 SlotsResidentBytes = 0;

		/** Field snapshots and footprints */
		uint64 SnapshotBytes = 0;

		/** Blob reads in flight */
		uint64 LoadBytes = 0;

		/** Host side bookkeeping */
		uint64 HostBytes = 0;

		/** Blobs held in memory by their assets */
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

	struct FTableCounts
	{
		/** Moments blocks */
		int32 Blocks = 0;

		/** Moments records */
		int32 Moments = 0;

		/** Occupancy mip words */
		int32 Mips = 0;

		/** Sparse slot uint4s */
		int32 LeafSlots = 0;

		/** Leaf bricks */
		int32 Bricks = 0;
	};

	struct FResidency
	{
		/** Snapshot the field was last registered with */
		TSharedPtr<const FMaterialCacheFieldData> Field;

		/** Blob read in flight */
		FMaterialCacheFieldBulkRequest Load;

		/** First element of the field in each pool */
		FTableOffsets Tables;

		/** Elements of the field in each pool */
		FTableCounts Counts;

		/** Atlas texel origin of the dense volume */
		FIntVector AtlasOrigin = FIntVector::ZeroValue;

		/** Atlas texels of the dense volume */
		FIntVector DenseSize = FIntVector::ZeroValue;

		/** First leaf brick, linear in its layout */
		uint32 BrickBase = 0;

		/** Brick layout holding the leaves */
		int32 BrickLayout = INDEX_NONE;

		/** Blob bytes the field was placed from */
		uint64 BlobBytes = 0;

		/** Eviction clock at the last release */
		uint64 LastUse = 0;

		/** Cells some leaf reaches */
		int32 OccupiedCount = 0;

		/** Registrations holding the field */
		int32 RefCount = 0;

		/** Where the field is on its way to the device */
		EResidencyState State = EResidencyState::Pending;
	};

	struct FFreeRange
	{
		/** First free element */
		uint32 Offset = 0;

		/** Free elements */
		int32 Count = 0;
	};

	struct FBrickLayout
	{
		/** Log2 bricks per plane row */
		uint32 ShiftX = 0;

		/** Log2 rows per plane */
		uint32 ShiftY = 0;

		/** Bricks no field holds, linear in this layout */
		TArray<FFreeRange> FreeRanges;
	};

	struct FPool
	{
		/** Elements the pool spans, free ranges included */
		int32 Size = 0;

		/** Elements no field holds */
		TArray<FFreeRange> FreeRanges;

		/** Device buffer */
		FBufferRHIRef Buffer;

		/** View of the device buffer */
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

	static uint64 GetResidentSlotBytes(const FTableCounts& Counts);

	static uint64 GetResidentBrickBytes(const FTableCounts& Counts);

	static int32 CountOccupiedCells(const FMaterialCacheFieldBlobView& Blob, const FIntVector& CellGrid);

	static uint32 PackBrick(const FBrickLayout& Layout, uint32 Linear);

	static uint32 PackLayoutMeta(const FBrickLayout& Layout);

	void RelocateLeafSlots(TConstArrayView<FUintVector4> Baked, const FResidency& Residency, TArray<FUintVector4>& OutSlots) const;

	static int32 GetLeafSlotLead(const FResidency& Residency);

	void CreateEntryBufferOrResize();

	bool RecreateAtlas(const FIntVector& NewSize);

	bool GrowAtlas(const FIntVector& Size);

	bool AllocateSlab(const FIntVector& Size, FIntVector& OutOrigin);

	bool AllocateDense(const FIntVector& Size, FIntVector& OutOrigin);

	void FreeDense(const FIntVector& Origin, const FIntVector& Size);

	void UploadDense(FRHICommandListImmediate& RHICmdList, const FResidency& Residency, TConstArrayView<uint8> Payload);

	FIntVector GetBrickPlanes(int32 Count) const;

	bool ClaimBrickPlanes(int32 Count);

	bool AllocateBricks(FResidency& Residency);

	void FreeBricks(const FResidency& Residency);

	void ReleaseBrickPlanes(int32 LayoutIndex);

	void UploadBrickRect(FRHICommandListImmediate& RHICmdList, const FResidency& Residency, TConstArrayView<FUintVector4> Records, uint32 Plane, const FIntRect& Rect);

	void UploadBricks(FRHICommandListImmediate& RHICmdList, const FResidency& Residency, TConstArrayView<FUintVector4> Records);

	bool EvictOne();

	void ReleaseResidency(FResidency& Residency);

	void AllocateTables(FResidency& Residency);

	void FreeTables(const FResidency& Residency);

	bool Place(FRHICommandListImmediate& RHICmdList, FResidency& Residency, TConstArrayView<uint8> Bytes);

	void RefreshEntries(const FGuid& Guid);

	bool UpdateResidencies(FRHICommandListImmediate& RHICmdList);

	void UploadEntries(FRHICommandListImmediate& RHICmdList);

	void BroadcastFieldInvalidation();

	FMemoryUsage ComputeMemoryUsage() const;

	void UpdateMemoryStats();

private:
	struct FInvalidationListener
	{
		/** Called when residency changes */
		FMaterialCacheFieldProviderInvalidationDelegate Delegate = nullptr;

		/** Listener identity */
		void* Baton = nullptr;
	};

	/** Guards every member */
	FCriticalSection Mutex;

	/** Residency by field guid */
	TMap<FGuid, FResidency> Fields;

	/** Host side headers, indexed by primitive tag offset */
	TArray<UE::HLSL::FMaterialCacheFieldEntry> Entries;

	/** Field each header was set from */
	TArray<TSharedPtr<const FMaterialCacheFieldData>> EntryFields;

	/** Headers changed since the last upload */
	bool bEntriesDirty = false;

	/** Device header buffer */
	FBufferRHIRef EntryBuffer;

	/** View of the device header buffer */
	FRHIShaderResourceViewRef EntryBufferSRV;

	/** Moments blocks of every resident field */
	FPool MomentsBlocksPool;

	/** Moments records of every resident field */
	FPool MomentsPool;

	/** Occupancy mip words of every resident field */
	FPool OccupancyMipsPool;

	/** Sparse slots of every resident field */
	FPool LeafSlotsPool;

	/** Dense volumes and brick planes stacked along z */
	FTextureRHIRef AtlasTexture;

	/** Atlas texels per axis */
	FIntVector AtlasSize = FIntVector::ZeroValue;

	/** Atlas z slabs no field holds */
	TArray<FFreeRange> FreeZRanges;

	/** Brick planes by row width, oldest first */
	TArray<FBrickLayout> BrickLayouts;

	/** Advances on every release, orders eviction */
	uint64 EvictionClock = 0;

	/** Advances whenever a field becomes or stops being resident */
	uint32 ResidencyGeneration = 0;

	/** Who to tell when residency changes */
	TArray<FInvalidationListener> InvalidationListeners;

	/** Atlas texels no field holds */
	FMaterialCacheMemoryStat AtlasUnusedStat;

	/** Dense volumes of the resident fields */
	FMaterialCacheMemoryStat DenseResidentStat;

	/** Leaf bricks of the resident fields */
	FMaterialCacheMemoryStat BricksResidentStat;

	/** Pool elements no field holds */
	FMaterialCacheMemoryStat PoolsUnusedStat;

	/** Grid tables of the resident fields */
	FMaterialCacheMemoryStat TablesResidentStat;

	/** Sparse slots of the resident fields */
	FMaterialCacheMemoryStat SlotsResidentStat;

	/** Header buffer */
	FMaterialCacheMemoryStat EntryBufferStat;

	/** Field snapshots and footprints */
	FMaterialCacheMemoryStat SnapshotStat;

	/** Blob reads in flight */
	FMaterialCacheMemoryStat LoadStat;

	/** Host side bookkeeping */
	FMaterialCacheMemoryStat HostStat;
};
