// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalPoolAllocator.h: RHICore pool allocator backend for Metal.
=============================================================================*/

#pragma once

#include "MetalBuffer.h"
#include "MetalRHIPrivate.h"
#include "RHIPoolAllocator.h"
#include "RHIPoolDefragCopyQueue.h"

#include <atomic>

class FMetalDevice;

enum class EMetalMemoryClass : uint8
{
	DeviceOnly,		// StorageModePrivate - textures, static buffers
	HostShared,		// StorageModeShared + CPUCacheModeDefaultCache
	Num
};

struct FMetalPoolConfig
{
	EMetalMemoryClass MemoryClass;
	ERHIPoolResourceTypes ResourceTypes;
	ERHIResourceAllocationStrategy Strategy;
	uint64 DefaultPoolSize;
	uint32 MaxAllocationSize;

	// MTL::AccelerationStructure is its own resource type
	bool bAccelerationStructures = false;
};

class FMetalMemoryPool final : public FRHIMemoryPool
{
public:
	FMetalMemoryPool(FMetalDevice& InDevice, int16 InPoolIndex, uint64 InPoolSize,
					uint32 InPoolAlignment, ERHIPoolResourceTypes InSupportedTypes, EFreeListOrder InOrder,
					ERHIResourceAllocationStrategy InStrategy, EMetalMemoryClass InMemoryClass);
	virtual ~FMetalMemoryPool();

	void Init() override;
	void Destroy() override;

	MTL::Heap* GetHeap() const { check(Strategy == ERHIResourceAllocationStrategy::PlacedResource); return Heap.get(); }
	MTL::Buffer* GetBackingBuffer() const { check(Strategy == ERHIResourceAllocationStrategy::ManualSubAllocation); return BackingBuffer.get(); }

	ERHIResourceAllocationStrategy GetStrategy() const { return Strategy; }
	EMetalMemoryClass GetMemoryClass() const { return MemoryClass; }

	// Consecutive ticks this pool has been empty. Reset by any deallocation into the pool so a pool
	// that is allocated from and freed between two ticks still counts as in use. Guarded by CS.
	uint32 EmptyTickCount = 0;

private:
	FMetalDevice& Device;
	const ERHIResourceAllocationStrategy Strategy;
	const EMetalMemoryClass MemoryClass;
	MTLHeapPtr Heap;						// PlacedResource
	NS::SharedPtr<MTL::Buffer> BackingBuffer;	// ManualSubAllocation
};

MTL::StorageMode MetalStorageModeForClass(EMetalMemoryClass InClass);
MTL::CPUCacheMode MetalCPUCacheModeForClass(EMetalMemoryClass InClass);
MTL::ResourceOptions MetalResourceOptionsForClass(EMetalMemoryClass InClass, bool bIsMetal4);

extern const TArrayView<const FMetalPoolConfig> GMetalPoolConfigs;

// Manual sub-allocation is only valid up to this alignment; above it, use PlacedResource.
extern const uint32 GMetalManualSubAllocationAlignment;

bool MetalUsePoolAllocator();

// Returns true for configs supported by this device
bool MetalPoolConfigSupportedOnDevice(FMetalDevice& InDevice, const FMetalPoolConfig& InConfig);

struct FMetalPoolMemoryStats
{
	uint32 MemoryAllocated = 0;
	uint32 MemoryUsed = 0;
	uint32 MemoryFree = 0;
	uint32 MemoryEndFree = 0;
	uint32 AlignmentWaste = 0;
	uint32 AllocatedPageCount = 0;
	uint32 FullPageCount = 0;
	uint32 OverflowPageCount = 0;
	uint32 OverflowMemory = 0;
};

// One FMetalPoolAllocator instance per FMetalPoolConfig row
class FMetalPoolAllocator final : public FRHIPoolAllocator, public IMetalBufferAllocator
{
public:
	FMetalPoolAllocator(FMetalDevice& InDevice, const FMetalPoolConfig& InConfig,
						ERHIPoolAllocationStrategy InAllocationStrategy = ERHIPoolAllocationStrategy::Async);
	virtual ~FMetalPoolAllocator();

	// True when this instance is the right home for the request.
	bool SupportsAllocation(EMetalMemoryClass InClass, ERHIPoolResourceTypes InType,
							ERHIResourceAllocationStrategy InStrategy, uint32 InAlignment,
							bool bInAccelerationStructures = false) const;

	// InOwner may be null. An allocation with no owner has no way to be relocated, so defrag declines to move it.
	FMetalBufferPtr AllocateBuffer(uint32 Size, uint32 Alignment, FRHIPoolResource* InOwner = nullptr);
	MTLTexturePtr AllocateTexture(MTL::TextureDescriptor* Desc, FRHIPoolResource* InOwner = nullptr);

#if METAL_RHI_RAYTRACING
	// TODO: Carl - Acceleration structures are currently never relocated, so no owner
	MTLAccelerationStructurePtr AllocateAccelerationStructure(uint32 Size);

	bool ReleaseAccelerationStructure(MTL::AccelerationStructure* InAccelerationStructure);
#endif

	MTL::Heap* GetHeapForBlock(const FRHIPoolAllocationData& InData) const;
	MTL::Buffer* GetBackingBufferForBlock(const FRHIPoolAllocationData& InData) const;

	// Repoints the live-allocation entry from the pre-move native handle to the post-move one.
	void RekeyLiveAllocation(const void* InOldKey, const void* InNewKey);

	// Reassigns the owner of a live allocation after its backing is handed to another resource.
	void TransferAllocationOwner(const void* InKey, FRHIPoolResource* InNewOwner);

	// Disowns a live allocation whose owner is about to be destroyed while the native resource lives
	// on - typically because it was handed to deferred deletion.
	void ClearAllocationOwner(const void* InKey);

	// Encodes this frame's defrag copies onto a dedicated blit encoder and fences once.
	void FlushDefragCopies(FRHIContextArray const& Contexts);

	// Retires deferred defrag bookkeeping whose frame has passed.
	void ProcessFrameFencedOperations();

	// Destroys pools that have been empty for InFrameLag consecutive ticks.
	void TrimEmptyPools(uint32 InFrameLag);

	// Every release of a pool range goes through here so the pool's empty-tick count restarts.
	void DeallocateAndResetEmptyTicks(FRHIPoolAllocationData& InAllocationData);

	virtual void ReleaseBuffer(FMetalBuffer* Buffer) override;
	virtual FMetalPoolAllocator* AsPoolAllocator() override { return this; }

	bool ReleaseTexture(MTL::Texture* Texture);

	const FMetalPoolConfig& GetConfig() const { return Config; }

	// Adds this instance's occupancy to stats
	void AccumulateMemoryStats(FMetalPoolMemoryStats& IOStats);

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	// Per-pool breakdown for rhi.Metal.PoolAllocator.Dump.
	void DumpPools(FOutputDevice& Ar);
#endif

protected:
	virtual FRHIMemoryPool* CreateNewPool(int16 InPoolIndex, uint32 InMinimumAllocationSize, ERHIPoolResourceTypes InAllocationResourceType) override;
	virtual bool HandleDefragRequest(FRHIContextArray const& Contexts, FRHIPoolAllocationData* InSourceBlock, FRHIPoolAllocationData& InTmpTargetBlock) override;

private:
	FMetalMemoryPool& GetPool(const FRHIPoolAllocationData& InData) const;
	bool Free(const void* InKey);

	// Moves outgoing defrag ranges from CopySources onto the queue
	void QueueFrameFencedRelease(FRHIPoolResource* InOwner);

	void CancelPendingUnlock(const FRHIPoolAllocationData* InBlock);
	bool DeferPendingDestroy(const FRHIPoolAllocationData* InBlock);

	FMetalDevice& Device;
	const FMetalPoolConfig Config;

	FCriticalSection LiveAllocationsCS;
	TMap<const void*, FRHIPoolAllocationData*> LiveAllocations;

	struct FDefragCopySource
	{
		FMetalBufferPtr SourceBuffer;
		MTLTexturePtr SourceTexture;
		FRHIPoolResource* Owner = nullptr;
		uint32 Size = 0;
	};

	FCriticalSection CopySourcesCS;
	TMap<const FRHIPoolAllocationData*, FDefragCopySource> CopySources;
	FRHIPoolDefragCopyQueue CopyQueue;

	struct FFrameFencedOperation
	{
		enum class EOperation : uint8
		{
			Nop,
			Deallocate,
			Unlock,
		};

		EOperation Operation = EOperation::Nop;

		// Copy batch this operation waits on. Retired once CompletedCopyBatchId reaches it, which an
		// end-of-pipe task publishes after the GPU has finished that batch's copies.
		uint64 BatchId = 0;

		FRHIPoolAllocationData* AllocationData = nullptr;

		// Keeps the copy's source alive until its frame retires.
		FMetalBufferPtr SourceBuffer;
		MTLTexturePtr SourceTexture;
	};

	// Guarded by CS, the same lock Defrag and DeallocateInternal take.
	TArray<FFrameFencedOperation> FrameFencedOperations;

	// Batch currently being queued, and the newest batch the GPU has finished.
	uint64 NextCopyBatchId = 1;
	std::atomic<uint64> CompletedCopyBatchId{ 0 };

	// Closes the batch just encoded and arranges for its completion to be published.
	void CloseCopyBatch();
};

#if STATS
// STATGROUP_MetalRHI pool stats
void MetalUpdatePoolAllocatorStats(const TArray<TUniquePtr<FMetalPoolAllocator>>& InAllocators);
#endif

// True when defrag may relocate render-target and depth-stencil surfaces.
bool MetalPoolDefragRenderTargetsEnabled();

// True when defrag can be used on device
bool MetalPoolDefragEnabled();

// True when this memory config may relocate its allocations
bool MetalPoolDefragEnabledForConfig(FMetalDevice& InDevice, const FMetalPoolConfig& InConfig);

// Runs one frame's defrag pass, encodes the resulting copies, and trims long-empty pools.
void MetalTickPoolAllocatorDefrag(const TArray<TUniquePtr<FMetalPoolAllocator>>& InAllocators, FRHIContextArray const& Contexts);

ERHIResourceAllocationStrategy MetalBackingStrategyForBuffer(EBufferUsageFlags InUsage, uint32 InAlignment);

// Derives the memory class from the storage/cache mode bits of MTL::ResourceOptions.
EMetalMemoryClass MetalMemoryClassForResourceOptions(MTL::ResourceOptions InOptions);
