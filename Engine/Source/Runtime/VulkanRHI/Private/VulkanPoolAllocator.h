// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	VulkanPoolAllocator.h: RHICore pool allocator backend for Vulkan.
=============================================================================*/

#pragma once

#include "Async/Mutex.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/SparseArray.h"
#include "HAL/CriticalSection.h"
#include "RHIPoolAllocator.h"
#include "VulkanMemory.h"

#include <atomic>

class FOutputDevice;
class FVulkanDevice;


// Which categories of pooled resource defrag may relocate.
enum class EVulkanPoolDefragMode : int32
{
	Off = 0,
	All = 1,
	ImagesOnly = 2,
	BuffersOnly = 3,
};
EVulkanPoolDefragMode GetVulkanPoolDefragMode();

// Identifies one pool allocator instance.
struct FVulkanPoolConfig
{
	ERHIPoolResourceTypes ResourceTypes = ERHIPoolResourceTypes::Buffers;
	ERHIResourceAllocationStrategy Strategy = ERHIResourceAllocationStrategy::PlacedResource;

	// PlacedResource only.
	uint32 MemoryTypeIndex = 0;

	// ManualSubAllocation only.
	VkBufferUsageFlags BufferUsageFlags = 0;
	VkMemoryPropertyFlags MemoryPropertyFlags = 0;

	uint64 PoolSize = 0;
	uint32 MaxAllocationSize = 0;
	uint32 PoolAlignment = 0;

	// Only device local memory is worth compacting
	bool bDeviceLocal = false;

	EVulkanResourceType GetResourceType() const
	{
		return EnumHasAnyFlags(ResourceTypes, ERHIPoolResourceTypes::RTDSTextures | ERHIPoolResourceTypes::NonRTDSTextures) ?
			EVulkanResourceType::Image :
			EVulkanResourceType::Buffer;
	}
};

 // One page of device memory.
 // NOTE: ManualSubAllocation pools additionally own a VkBuffer spanning the whole page.
class FVulkanMemoryPool final : public FRHIMemoryPool
{
public:

	FVulkanMemoryPool(FVulkanDevice& InDevice, const FVulkanPoolConfig& InConfig, int16 InPoolIndex, uint64 InPoolSize, uint32 InPoolAlignment, EFreeListOrder InFreeListOrder);
	virtual ~FVulkanMemoryPool();

	virtual void Init() override;
	virtual void Destroy() override;

	bool IsValid() const { return MemoryAllocation != nullptr; }

	VulkanRHI::FDeviceMemoryAllocation* GetMemoryAllocation() const { return MemoryAllocation; }

	// VK_NULL_HANDLE for PlacedResource pools, which hand out offsets rather than buffer ranges.
	VkBuffer GetBufferHandle() const { return Buffer; }

	uint32 GetBufferId() const { return BufferId; }
	uint32 GetMemoryTypeIndex() const { return MemoryTypeIndex; }

	void* GetMappedPointer() const;
	void FlushMappedMemory(VkDeviceSize InOffset, VkDeviceSize InSize) const;
	void InvalidateMappedMemory(VkDeviceSize InOffset, VkDeviceSize InSize) const;

	// Deletion frame this pool became empty, or MAX_uint32 while it still has live allocations.
	uint32 GetFrameEmptied() const { return FrameEmptied; }
	void SetFrameEmptied(uint32 InFrameEmptied) { FrameEmptied = InFrameEmptied; }

private:

	// Releases only what this class owns, leaving the base class's block list untouched.
	void ReleaseNativeResources();

	FVulkanDevice& Device;
	const FVulkanPoolConfig Config;

	VulkanRHI::FDeviceMemoryAllocation* MemoryAllocation = nullptr;
	VkBuffer Buffer = VK_NULL_HANDLE;
	uint32 BufferId = 0;
	uint32 MemoryTypeIndex = 0;
	uint32 FrameEmptied = MAX_uint32;
};

// Backs FVulkanAllocation with FRHIPoolAllocator. One instance exists per FVulkanPoolConfig; the
// instance's index in FMemoryManager is what FVulkanAllocation::AllocatorIndex stores.
class FVulkanPoolAllocator final : public FRHIPoolAllocator
{
public:

	FVulkanPoolAllocator(FVulkanDevice& InDevice, const FVulkanPoolConfig& InConfig, uint32 InAllocatorIndex);
	virtual ~FVulkanPoolAllocator();

	bool SupportsAllocation(const FVulkanPoolConfig& InConfig) const;

	bool TryAllocate(VulkanRHI::FVulkanAllocation& OutAllocation, uint32 InSize, uint32 InAlignment, VulkanRHI::EVulkanAllocationType InType, VulkanRHI::EVulkanAllocationMetaType InMetaType);

	// Having an owner on the block makes it eligible for defrag.
	void SetAllocationOwner(const VulkanRHI::FVulkanAllocation& InAllocation, FRHIPoolResource* InOwner);
	void ClearAllocationOwner(const VulkanRHI::FVulkanAllocation& InAllocation);

	// For a block whose owner hands its live backing to another resource. SetAllocationOwner asserts on an
	// owned block, which is the right check everywhere else.
	void TransferAllocationOwner(const VulkanRHI::FVulkanAllocation& InAllocation, FRHIPoolResource* InNewOwner);

	void Free(VulkanRHI::FVulkanAllocation& InAllocation);

	// Frees a batch in one hold of each lock instead of one per allocation. Every entry must belong to this
	// allocator; the deferred deletion queue groups a frame's frees by allocator before calling this.
	void FreeBatch(TArrayView<VulkanRHI::FVulkanAllocation> InAllocations);

	void TickDefrag(FRHIContextArray const& Contexts, uint32 InMaxCopySize, uint32& InOutCopySize);

	bool IsImagePool() const
	{
		return Config.GetResourceType() == EVulkanResourceType::Image;
	}

	void ReleaseEmptyPools(uint32 InFrameLag, bool bForceFree);

	uint32 GetAllocatorIndex() const { return AllocatorIndex; }

	// Memory type the pools actually use, or MAX_uint32 when that is not yet known.
	uint32 GetEffectiveMemoryTypeIndex();

	FVulkanMemoryPool& GetPool(const VulkanRHI::FVulkanAllocation& InAllocation);

	// Pool backing a block, for describing a relocation destination.
	FVulkanMemoryPool& GetPoolForBlock(const FRHIPoolAllocationData& InBlock);

	void GetMemoryDump(VulkanRHI::FResourceHeapStats& OutStats);

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	void DumpPools(FOutputDevice& Ar);
#endif

	const FVulkanPoolConfig& GetConfig() const
	{
		return Config;
	}

protected:

	virtual FRHIMemoryPool* CreateNewPool(int16 InPoolIndex, uint32 InMinimumAllocationSize, ERHIPoolResourceTypes InAllocationResourceType) override;
	virtual bool HandleDefragRequest(FRHIContextArray const& Contexts, FRHIPoolAllocationData* InSourceBlock, FRHIPoolAllocationData& InTmpTargetBlock) override;

private:

	struct FBlock
	{
		FRHIPoolAllocationData* Data = nullptr;

#if VULKAN_USE_LLM
		uint64 LLMTrackerID = 0;

		void SetLLMTrackerID(uint64 InTrackerID) { LLMTrackerID = InTrackerID; }
		uint64 GetLLMTrackerID() const { return LLMTrackerID; }
#endif
	};

	// One relocation awaiting the GPU. Both blocks are settled by the deletion queue's end of pipe
	// task, which is the only point at which the copy is known to have run.
	struct FPendingMove
	{
		// Range the allocation moved out of.
		FRHIPoolAllocationData* OldRange = nullptr;

		// Destination, kept locked so nothing reuses or relocates it while the copy is in flight.
		FRHIPoolAllocationData* MovedBlock = nullptr;

		// Set when the owner was destroyed mid flight, so the destination is freed rather than
		// unlocked and this move takes over deleting its node.
		bool bDeallocateMovedBlock = false;
	};

	bool IsDefragEnabled();

	// Turns a pending move's unlock into a deallocate when its owner dies before the copy retires.
	// Returns false when this block is not the destination of an outstanding move.
	bool ConvertPendingMoveToDeallocate(const FRHIPoolAllocationData* InBlock);

	FVulkanDevice& Device;
	const FVulkanPoolConfig Config;
	const uint32 AllocatorIndex;

	UE::FMutex BlocksLock;
	TSparseArray<FBlock> Blocks;

	// Guarded by CS.
	TArray<FPendingMove> PendingMoves;

	std::atomic<bool> bHasEmptyPools{ false };
};
