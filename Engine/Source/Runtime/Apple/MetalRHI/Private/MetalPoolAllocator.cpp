// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalPoolAllocator.cpp: RHICore pool allocator backend for Metal.
=============================================================================*/

#include "MetalPoolAllocator.h"
#include "MetalCommandQueue.h"
#include "MetalDevice.h"
#include "MetalDynamicRHI.h"
#include "MetalLLM.h"
#include "MetalRHIContext.h"

DECLARE_MEMORY_STAT(TEXT("BufferPool Memory Allocated"), STAT_MetalBufferPoolMemoryAllocated, STATGROUP_MetalRHI);
DECLARE_MEMORY_STAT(TEXT("BufferPool Memory Used"), STAT_MetalBufferPoolMemoryUsed, STATGROUP_MetalRHI);
DECLARE_MEMORY_STAT(TEXT("BufferPool Memory Free"), STAT_MetalBufferPoolMemoryFree, STATGROUP_MetalRHI);
DECLARE_MEMORY_STAT(TEXT("BufferPool Alignment Waste"), STAT_MetalBufferPoolAlignmentWaste, STATGROUP_MetalRHI);
DECLARE_MEMORY_STAT(TEXT("BufferPool Fragmentation"), STAT_MetalBufferPoolFragmentation, STATGROUP_MetalRHI);
DECLARE_FLOAT_ACCUMULATOR_STAT(TEXT("BufferPool Fragmentation Percentage"), STAT_MetalBufferPoolFragmentationPercentage, STATGROUP_MetalRHI);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("BufferPool Page Count"), STAT_MetalBufferPoolPageCount, STATGROUP_MetalRHI);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("BufferPool Full Pages"), STAT_MetalBufferPoolFullPages, STATGROUP_MetalRHI);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("BufferPool Overflow Pages"), STAT_MetalBufferPoolOverflowPages, STATGROUP_MetalRHI);
DECLARE_MEMORY_STAT(TEXT("BufferPool Overflow Memory"), STAT_MetalBufferPoolOverflowMemory, STATGROUP_MetalRHI);

DECLARE_MEMORY_STAT(TEXT("TexturePool Memory Allocated"), STAT_MetalTexturePoolMemoryAllocated, STATGROUP_MetalRHI);
DECLARE_MEMORY_STAT(TEXT("TexturePool Memory Used"), STAT_MetalTexturePoolMemoryUsed, STATGROUP_MetalRHI);
DECLARE_MEMORY_STAT(TEXT("TexturePool Memory Free"), STAT_MetalTexturePoolMemoryFree, STATGROUP_MetalRHI);
DECLARE_MEMORY_STAT(TEXT("TexturePool Alignment Waste"), STAT_MetalTexturePoolAlignmentWaste, STATGROUP_MetalRHI);
DECLARE_MEMORY_STAT(TEXT("TexturePool Fragmentation"), STAT_MetalTexturePoolFragmentation, STATGROUP_MetalRHI);
DECLARE_FLOAT_ACCUMULATOR_STAT(TEXT("TexturePool Fragmentation Percentage"), STAT_MetalTexturePoolFragmentationPercentage, STATGROUP_MetalRHI);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("TexturePool Page Count"), STAT_MetalTexturePoolPageCount, STATGROUP_MetalRHI);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("TexturePool Full Pages"), STAT_MetalTexturePoolFullPages, STATGROUP_MetalRHI);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("TexturePool Overflow Pages"), STAT_MetalTexturePoolOverflowPages, STATGROUP_MetalRHI);
DECLARE_MEMORY_STAT(TEXT("TexturePool Overflow Memory"), STAT_MetalTexturePoolOverflowMemory, STATGROUP_MetalRHI);

static int32 GMetalUsePoolAllocator = 1;
static FAutoConsoleVariableRef CVarMetalUsePoolAllocator(
	TEXT("rhi.Metal.UsePoolAllocator"),
	GMetalUsePoolAllocator,
	TEXT("Allocate buffers and textures from shared RHICore memory pools (default: 1)."),
	ECVF_ReadOnly);

bool MetalUsePoolAllocator()
{
	return GMetalUsePoolAllocator != 0;
}

static int32 GMetalPoolDefrag = 1;
static FAutoConsoleVariableRef CVarMetalPoolDefrag(
	TEXT("rhi.Metal.PoolAllocator.Defrag"),
	GMetalPoolDefrag,
	TEXT("Relocate pooled allocations to compact device-local buffer pools (default: 1). Read-only: "
		 "FRHIPoolAllocator takes bDefragEnabled at construction."),
	ECVF_ReadOnly);

static int32 GMetalPoolDefragMaxCopySizePerFrame = 32 * 1024 * 1024;
static FAutoConsoleVariableRef CVarMetalPoolDefragMaxCopySizePerFrame(
	TEXT("rhi.Metal.PoolAllocator.Defrag.MaxCopySizePerFrame"),
	GMetalPoolDefragMaxCopySizePerFrame,
	TEXT("Byte budget for defrag copies per frame (default: 32MB), matching D3D12's."));

static int32 GMetalPoolTrimEmptyPoolFrames = 20;
static FAutoConsoleVariableRef CVarMetalPoolTrimEmptyPoolFrames(
	TEXT("rhi.Metal.PoolAllocator.TrimEmptyPoolFrames"),
	GMetalPoolTrimEmptyPoolFrames,
	TEXT("Release a pool once it has been empty for this many frames (default: 20), matching D3D12's. 0 keeps empty pools until shutdown."));


#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
static int32 GMetalPoolTestPoolSizeKB = 0;
static FAutoConsoleVariableRef CVarMetalPoolTestPoolSizeKB(
	TEXT("rhi.Metal.PoolAllocator.TestPoolSizeKB"),
	GMetalPoolTestPoolSizeKB,
	TEXT("Non-shipping only. When > 0, overrides every pool's size (in KB) so a small working set "
		 "spans several pools. Exists so MetalRHI.PoolDefragTorture can exercise relocation - "
		 "FRHIPoolAllocator::Defrag needs at least two pools - without allocating hundreds of MB "
		 "to trip the shipping 32MB threshold (default: 0, meaning use the taxonomy value)."),
	ECVF_ReadOnly);
#endif

// Shrinking a pool without shrinking the per-allocation cap would let a request through that
// cannot fit any pool, so both move together.
static uint64 MetalPoolSizeForConfig(const FMetalPoolConfig& InConfig)
{
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	if (GMetalPoolTestPoolSizeKB > 0)
	{
		return (uint64)GMetalPoolTestPoolSizeKB * 1024;
	}
#endif
	return InConfig.DefaultPoolSize;
}

static uint32 MetalMaxAllocationSizeForConfig(const FMetalPoolConfig& InConfig)
{
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	if (GMetalPoolTestPoolSizeKB > 0)
	{
		const uint64 PoolSize = MetalPoolSizeForConfig(InConfig);
		return (uint32)FMath::Min<uint64>(InConfig.MaxAllocationSize, PoolSize / 2);
	}
#endif
	return InConfig.MaxAllocationSize;
}

static int32 GMetalPoolDefragRenderTargets = 0;
static FAutoConsoleVariableRef CVarMetalPoolDefragRenderTargets(
	TEXT("rhi.Metal.PoolAllocator.Defrag.RenderTargets"),
	GMetalPoolDefragRenderTargets,
	TEXT("Allow defrag to relocate colour render targets (default: 0). Depth-stencil is refused "
		 "regardless - see HandleDefragRequest. Gated per-resource rather than per-pool because one "
		 "Metal texture pool advertises both texture categories, so the taxonomy cannot separate "
		 "them."));

bool MetalPoolDefragRenderTargetsEnabled()
{
	return GMetalPoolDefragRenderTargets != 0;
}

bool MetalPoolDefragEnabled()
{
	return GMetalPoolDefrag != 0;
}

bool MetalPoolDefragEnabledForConfig(FMetalDevice&, const FMetalPoolConfig& InConfig)
{
	return MetalPoolDefragEnabled()
		&& InConfig.MemoryClass == EMetalMemoryClass::DeviceOnly
		&& !InConfig.bAccelerationStructures;
}

bool MetalPoolConfigSupportedOnDevice(FMetalDevice& InDevice, const FMetalPoolConfig& InConfig)
{
	return !InConfig.bAccelerationStructures || InDevice.IsMetal4Device();
}

MTL::StorageMode MetalStorageModeForClass(EMetalMemoryClass InClass)
{
	switch (InClass)
	{
		case EMetalMemoryClass::DeviceOnly:	return MTL::StorageModePrivate;
		case EMetalMemoryClass::HostShared:	return MTL::StorageModeShared;
		default: checkNoEntry();			return MTL::StorageModePrivate;
	}
}

MTL::CPUCacheMode MetalCPUCacheModeForClass(EMetalMemoryClass)
{
	return MTL::CPUCacheModeDefaultCache;
}

MTL::ResourceOptions MetalResourceOptionsForClass(EMetalMemoryClass InClass, bool bIsMetal4)
{
	const MTL::ResourceOptions Storage = InClass == EMetalMemoryClass::DeviceOnly ? MTL::ResourceStorageModePrivate : MTL::ResourceStorageModeShared;

	const MTL::ResourceOptions CacheMode = MTL::ResourceCPUCacheModeDefaultCache;

	// Untracked is only safe where we issue explicit barriers i.e. Metal 4 only.
	const MTL::ResourceOptions Hazard = bIsMetal4 ? MTL::ResourceHazardTrackingModeUntracked : MTL::ResourceHazardTrackingModeTracked;

	return (MTL::ResourceOptions)(Storage | CacheMode | Hazard);
}

static constexpr ERHIPoolResourceTypes GMetalPoolTextureTypes = ERHIPoolResourceTypes::RTDSTextures | ERHIPoolResourceTypes::NonRTDSTextures;

static const FMetalPoolConfig GMetalPoolConfigStorage[] =
{
	// Private buffers: read-only ones share one parent buffer; writable ones need their own
	// resource so a barrier on one does not over-synchronise its neighbours.
	{ EMetalMemoryClass::DeviceOnly, ERHIPoolResourceTypes::Buffers,     ERHIResourceAllocationStrategy::ManualSubAllocation, 32ull << 20, 16u << 20 },
	{ EMetalMemoryClass::DeviceOnly, ERHIPoolResourceTypes::Buffers,     ERHIResourceAllocationStrategy::PlacedResource,      32ull << 20, 16u << 20 },

	// One texture pool
	{ EMetalMemoryClass::DeviceOnly, GMetalPoolTextureTypes,             ERHIResourceAllocationStrategy::PlacedResource,      64ull << 20, 64u << 20 },
	{ EMetalMemoryClass::HostShared, GMetalPoolTextureTypes,             ERHIResourceAllocationStrategy::PlacedResource,      64ull << 20, 64u << 20 },

	// Shared storage, both strategies.
	{ EMetalMemoryClass::HostShared, ERHIPoolResourceTypes::Buffers,     ERHIResourceAllocationStrategy::ManualSubAllocation, 32ull << 20, 16u << 20 },
	{ EMetalMemoryClass::HostShared, ERHIPoolResourceTypes::Buffers,     ERHIResourceAllocationStrategy::PlacedResource,      32ull << 20, 16u << 20 },

#if METAL_RHI_RAYTRACING
	{ EMetalMemoryClass::DeviceOnly, ERHIPoolResourceTypes::Buffers,     ERHIResourceAllocationStrategy::PlacedResource,      32ull << 20, 16u << 20, true },
#endif
};

const TArrayView<const FMetalPoolConfig> GMetalPoolConfigs(GMetalPoolConfigStorage);

const uint32 GMetalManualSubAllocationAlignment = BufferBackedLinearTextureOffsetAlignment;

// Apple Silicon page size. Every pooled texture's size is rounded up to this
const uint32 GMetalTexturePoolAlignment = 16 * 1024;

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST

static void ValidateMetalPoolConfigs()
{
	for (int32 Index = 0; Index < GMetalPoolConfigs.Num(); ++Index)
	{
		const FMetalPoolConfig& Config = GMetalPoolConfigs[Index];

		checkf(Config.MaxAllocationSize <= Config.DefaultPoolSize,
			TEXT("Pool config max allocation %u exceeds pool size %llu."), Config.MaxAllocationSize, Config.DefaultPoolSize);

		// Textures cannot be byte ranges of a buffer.
		checkf(Config.Strategy == ERHIResourceAllocationStrategy::PlacedResource
			|| !EnumHasAnyFlags(Config.ResourceTypes, GMetalPoolTextureTypes),
			TEXT("ManualSubAllocation is only valid for buffers."));

		// Nor can acceleration structures, and they are not textures either.
		checkf(!Config.bAccelerationStructures
			|| (Config.Strategy == ERHIResourceAllocationStrategy::PlacedResource
				&& !EnumHasAnyFlags(Config.ResourceTypes, GMetalPoolTextureTypes)),
			TEXT("An acceleration-structure pool must be PlacedResource and must not claim texture types."));

		// FindPoolAllocator stops at the first match, so a duplicate key hides the later row.
		for (int32 Other = 0; Other < Index; ++Other)
		{
			const FMetalPoolConfig& Prior = GMetalPoolConfigs[Other];
			checkf(Prior.MemoryClass != Config.MemoryClass
				|| Prior.ResourceTypes != Config.ResourceTypes
				|| Prior.Strategy != Config.Strategy
				|| Prior.bAccelerationStructures != Config.bAccelerationStructures,
				TEXT("Pool configs %d and %d share a routing key, so %d can never be selected."), Other, Index, Index);
		}
	}
}

#endif

FMetalMemoryPool::FMetalMemoryPool(FMetalDevice& InDevice, int16 InPoolIndex, uint64 InPoolSize,
									uint32 InPoolAlignment, ERHIPoolResourceTypes InSupportedTypes, EFreeListOrder InOrder,
									ERHIResourceAllocationStrategy InStrategy, EMetalMemoryClass InMemoryClass)
									: FRHIMemoryPool(InPoolIndex, InPoolSize, InPoolAlignment, InSupportedTypes, InOrder)
									, Device(InDevice)
									, Strategy(InStrategy)
									, MemoryClass(InMemoryClass)
{
	// FRHIPoolAllocationData packs offsets into uint32.
	checkf(InPoolSize < (1ull << 32), TEXT("Metal pool size %llu exceeds the 32-bit offset limit."), InPoolSize);
}

FMetalMemoryPool::~FMetalMemoryPool() = default;

void FMetalMemoryPool::Init()
{
	if (PoolSize == 0)
	{
		return;
	}

	MTL_SCOPED_AUTORELEASE_POOL;

	if (Strategy == ERHIResourceAllocationStrategy::PlacedResource)
	{
		NS::SharedPtr<MTL::HeapDescriptor> HeapDesc = NS::TransferPtr(MTL::HeapDescriptor::alloc()->init());
		check(HeapDesc);

		HeapDesc->setSize(PoolSize);
		HeapDesc->setType(MTL::HeapTypePlacement);
		HeapDesc->setStorageMode(MetalStorageModeForClass(MemoryClass));
		HeapDesc->setCpuCacheMode(MetalCPUCacheModeForClass(MemoryClass));
		HeapDesc->setHazardTrackingMode(Device.IsMetal4Device()
			? MTL::HazardTrackingModeUntracked
			: MTL::HazardTrackingModeTracked);

		Heap = NS::TransferPtr(Device.GetDevice()->newHeap(HeapDesc.get()));
		checkf(Heap, TEXT("Failed to create a %llu byte pool heap."), PoolSize);

#if STATS || ENABLE_LOW_LEVEL_MEM_TRACKER
		MetalLLM::LogAllocHeap(Heap.get());
#endif
	}
	else
	{
		const MTL::ResourceOptions Options = MetalResourceOptionsForClass(MemoryClass, Device.IsMetal4Device());
		BackingBuffer = NS::TransferPtr(Device.GetDevice()->newBuffer(PoolSize, Options));
		checkf(BackingBuffer, TEXT("Failed to create a %llu byte pool buffer."), PoolSize);

#if STATS || ENABLE_LOW_LEVEL_MEM_TRACKER
		MetalLLM::LogAllocBufferNative(BackingBuffer.get());
#endif
	}

	// Residency covers the whole backing allocation and resources placed in the heap inherit it, so
	// AllocateBuffer/AllocateTexture do not register individually. Required for Metal 4
	MTL::Allocation* Backing = Strategy == ERHIResourceAllocationStrategy::PlacedResource
		? (MTL::Allocation*)Heap.get()
		: (MTL::Allocation*)BackingBuffer.get();

	Device.GetCommandQueue(EMetalQueueType::Direct).AddResidencyDeferred(Backing);

	FRHIMemoryPool::Init();
}

void FMetalMemoryPool::Destroy()
{
	FRHIMemoryPool::Destroy();

	// Residency removal and the actual release happen on the deferred-delete timeline.
	if (Heap || BackingBuffer)
	{
		if (!GIsMetalInitialized)
		{
			MTL::Allocation* Backing = Heap ? (MTL::Allocation*)Heap.get() : (MTL::Allocation*)BackingBuffer.get();
			Device.GetCommandQueue(EMetalQueueType::Direct).RemoveResidencyDeferred(Backing);
		}
		else
		{
			FMetalDynamicRHI::Get().DeferredDelete([InDevice = &Device, HeapPtr = Heap, BufferPtr = BackingBuffer]()
			{
				FMetalCommandQueueBase& CommandQueue = InDevice->GetCommandQueue(EMetalQueueType::Direct);
				CommandQueue.RemoveResidencyDeferred(HeapPtr ? (MTL::Allocation*)HeapPtr.get() : (MTL::Allocation*)BufferPtr.get());
			});
		}

#if STATS || ENABLE_LOW_LEVEL_MEM_TRACKER
		// Heap's LLM accounting is freed via its own dealloc handler (see LogAllocHeap); a raw
		// buffer has no such hook, so it needs the explicit free-side call.
		if (BackingBuffer)
		{
			MetalLLM::LogFreeBufferNative(BackingBuffer.get());
		}
#endif

		Heap.reset();
		BackingBuffer.reset();
	}
}

ERHIResourceAllocationStrategy MetalBackingStrategyForBuffer(EBufferUsageFlags InUsage, uint32 InAlignment)
{
	if (InAlignment > GMetalManualSubAllocationAlignment)
	{
		return ERHIResourceAllocationStrategy::PlacedResource;
	}

	const bool bWritable = EnumHasAnyFlags(InUsage,
		BUF_UnorderedAccess | BUF_DrawIndirect);

	return bWritable
		? ERHIResourceAllocationStrategy::PlacedResource
		: ERHIResourceAllocationStrategy::ManualSubAllocation;
}

EMetalMemoryClass MetalMemoryClassForResourceOptions(MTL::ResourceOptions InOptions)
{
	const MTL::StorageMode StorageMode = (MTL::StorageMode) (((NS::UInteger)InOptions & MTL::ResourceStorageModeMask) >> MTL::ResourceStorageModeShift);

	return StorageMode == MTL::StorageModePrivate
		? EMetalMemoryClass::DeviceOnly
		: EMetalMemoryClass::HostShared;
}

bool FMetalPoolAllocator::SupportsAllocation(EMetalMemoryClass InClass, ERHIPoolResourceTypes InType,
	ERHIResourceAllocationStrategy InStrategy, uint32 InAlignment, bool bInAccelerationStructures) const
{
	return Config.MemoryClass == InClass
		&& EnumHasAllFlags(Config.ResourceTypes, InType)
		&& Config.Strategy == InStrategy
		&& Config.bAccelerationStructures == bInAccelerationStructures
		&& InAlignment <= PoolAlignment;
}

static MTLTextureDescriptorPtr MetalRepresentativeTextureDescriptor(EMetalMemoryClass InMemoryClass, bool bInRTDS, uint32 InSize)
{
	MTL::PixelFormat Format = bInRTDS ? MTL::PixelFormatDepth32Float : MTL::PixelFormatRGBA8Unorm;

	MTLTextureDescriptorPtr Desc = NS::RetainPtr(MTL::TextureDescriptor::texture2DDescriptor(Format, InSize, InSize, false));
	Desc->setStorageMode(MetalStorageModeForClass(InMemoryClass));
	Desc->setUsage(bInRTDS ? MTL::TextureUsageRenderTarget : MTL::TextureUsageShaderRead);
	return Desc;
}

static uint32 MetalPoolAlignmentForConfig(FMetalDevice& InDevice, const FMetalPoolConfig& InConfig)
{
	if (InConfig.Strategy != ERHIResourceAllocationStrategy::PlacedResource)
	{
		return GMetalManualSubAllocationAlignment;
	}

	MTL_SCOPED_AUTORELEASE_POOL;

	const MTL::ResourceOptions Options = MetalResourceOptionsForClass(InConfig.MemoryClass, InDevice.IsMetal4Device());
	uint32 Alignment = (uint32)InDevice.GetDevice()->heapBufferSizeAndAlign(1, Options).align;

#if METAL_RHI_RAYTRACING
	if (InConfig.bAccelerationStructures)
	{
		return FMath::Max(Alignment,
			(uint32)InDevice.GetDevice()->heapAccelerationStructureSizeAndAlign(1).align);
	}
#endif

	if (EnumHasAnyFlags(InConfig.ResourceTypes, ERHIPoolResourceTypes::Buffers))
	{
		Alignment = FMath::Max(Alignment, BufferBackedLinearTextureOffsetAlignment);
	}

	auto ProbeTextureCategory = [&InDevice, &InConfig, &Alignment](ERHIPoolResourceTypes InCategory, bool bInRTDS)
	{
		if (EnumHasAnyFlags(InConfig.ResourceTypes, InCategory))
		{
			MTLTextureDescriptorPtr Desc = MetalRepresentativeTextureDescriptor(InConfig.MemoryClass, bInRTDS, 1);
			Alignment = FMath::Max(Alignment, (uint32)InDevice.GetDevice()->heapTextureSizeAndAlign(Desc.get()).align);
		}
	};

	ProbeTextureCategory(ERHIPoolResourceTypes::RTDSTextures, true);
	ProbeTextureCategory(ERHIPoolResourceTypes::NonRTDSTextures, false);

	if (EnumHasAnyFlags(InConfig.ResourceTypes, GMetalPoolTextureTypes))
	{
		Alignment = FMath::Max(Alignment, GMetalTexturePoolAlignment);
	}

	return Alignment;
}

FMetalPoolAllocator::FMetalPoolAllocator(FMetalDevice& InDevice, const FMetalPoolConfig& InConfig, ERHIPoolAllocationStrategy InAllocationStrategy)
										: FRHIPoolAllocator(
											MetalPoolSizeForConfig(InConfig),
											MetalPoolAlignmentForConfig(InDevice, InConfig),
											MetalMaxAllocationSizeForConfig(InConfig),
											FRHIMemoryPool::EFreeListOrder::SortBySize,
											MetalPoolDefragEnabledForConfig(InDevice, InConfig),
											InAllocationStrategy,
											1 /*OverFlowPoolsCount*/)
	, Device(InDevice)
	, Config(InConfig)
{
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	static const bool bValidatedConfigsOnce = (ValidateMetalPoolConfigs(), true);
	(void)bValidatedConfigsOnce;
#endif

	Initialize(InConfig.ResourceTypes);
}

FMetalPoolAllocator::~FMetalPoolAllocator()
{
	Destroy();
}

FMetalMemoryPool& FMetalPoolAllocator::GetPool(const FRHIPoolAllocationData& InData) const
{
	return *static_cast<FMetalMemoryPool*>(Pools[InData.GetPoolIndex()]);
}

MTL::Heap* FMetalPoolAllocator::GetHeapForBlock(const FRHIPoolAllocationData& InData) const
{
	return GetPool(InData).GetHeap();
}

MTL::Buffer* FMetalPoolAllocator::GetBackingBufferForBlock(const FRHIPoolAllocationData& InData) const
{
	return GetPool(InData).GetBackingBuffer();
}

void FMetalPoolAllocator::TransferAllocationOwner(const void* InKey, FRHIPoolResource* InNewOwner)
{
	check(InKey != nullptr && InNewOwner != nullptr);

	FScopeLock Lock(&LiveAllocationsCS);

	if (FRHIPoolAllocationData** AllocationData = LiveAllocations.Find(InKey))
	{
		(*AllocationData)->TransferOwner(InNewOwner);
	}
}

void FMetalPoolAllocator::ClearAllocationOwner(const void* InKey)
{
	if (InKey == nullptr)
	{
		return;
	}

	FRHIPoolAllocationData* AllocationData = nullptr;
	FRHIPoolResource* Owner = nullptr;
	{
		FScopeLock Lock(&LiveAllocationsCS);
		if (FRHIPoolAllocationData** Found = LiveAllocations.Find(InKey))
		{
			AllocationData = *Found;
			Owner = AllocationData->GetOwner();
			AllocationData->ClearOwner();
		}
	}

	// Not a pool allocation
	if (AllocationData == nullptr)
	{
		return;
	}

	if (Owner != nullptr)
	{
		CopyQueue.Cancel(Owner);
		QueueFrameFencedRelease(Owner);
	}
}

void FMetalPoolAllocator::RekeyLiveAllocation(const void* InOldKey, const void* InNewKey)
{
	check(InOldKey != nullptr && InNewKey != nullptr);

	FScopeLock Lock(&LiveAllocationsCS);

	FRHIPoolAllocationData* AllocationData = nullptr;
	verifyf(LiveAllocations.RemoveAndCopyValue(InOldKey, AllocationData), TEXT("Relocating an allocation this pool does not own."));

	LiveAllocations.Add(InNewKey, AllocationData);
}

FMetalBufferPtr FMetalPoolAllocator::AllocateBuffer(uint32 Size, uint32 Alignment, FRHIPoolResource* InOwner)
{
	MTL_SCOPED_AUTORELEASE_POOL;

	const bool bPlaced = Config.Strategy == ERHIResourceAllocationStrategy::PlacedResource;
	const MTL::ResourceOptions Options = MetalResourceOptionsForClass(Config.MemoryClass, Device.IsMetal4Device());

	uint32 ReserveSize = Size;
	uint32 ReserveAlignment = Alignment;
	if (bPlaced)
	{
		const MTL::SizeAndAlign SizeAndAlign = Device.GetDevice()->heapBufferSizeAndAlign(Size, Options);
		ReserveSize = (uint32)SizeAndAlign.size;
		ReserveAlignment = FMath::Max((uint32)SizeAndAlign.align, Alignment);
	}

	// If larger than max fall back to standalone
	if (ReserveSize > MaxAllocationSize)
	{
		return nullptr;
	}

	FRHIPoolAllocationData* AllocationData = new FRHIPoolAllocationData();
	AllocationData->Reset();

	if (!TryAllocateInternal(ReserveSize, ReserveAlignment, ERHIPoolResourceTypes::Buffers, *AllocationData))
	{
		delete AllocationData;
		return nullptr;
	}

	FMetalMemoryPool& Pool = GetPool(*AllocationData);
	const uint32 Offset = AllocationData->GetOffset();

	FMetalBufferPtr Buffer;
	if (bPlaced)
	{
		Buffer = FMetalBufferPtr(new FMetalBuffer(Pool.GetHeap()->newBuffer(Size, Options, Offset), NS::Range(0, Size), this));
	}
	else
	{
		Buffer = FMetalBufferPtr(new FMetalBuffer(Pool.GetBackingBuffer(), NS::Range(Offset, Size), this));
	}

	checkf(Buffer && Buffer->GetMTLBuffer(), TEXT("Pool allocation of %u bytes produced no buffer."), Size);

	if (InOwner != nullptr)
	{
		AllocationData->SetOwner(InOwner);
	}

	// Unlock: the block was locked at allocation so defrag cannot move it before it is populated.
	AllocationData->Unlock();

	{
		FScopeLock Lock(&LiveAllocationsCS);
		LiveAllocations.Add(Buffer.GetReference(), AllocationData);
	}

	return Buffer;
}

MTLTexturePtr FMetalPoolAllocator::AllocateTexture(MTL::TextureDescriptor* Desc, FRHIPoolResource* InOwner)
{
	check(Config.Strategy == ERHIResourceAllocationStrategy::PlacedResource);

	MTL_SCOPED_AUTORELEASE_POOL;

	const MTL::SizeAndAlign SizeAndAlign = Device.GetDevice()->heapTextureSizeAndAlign(Desc);

	// Decline if size or alignment are incorrect
	if (SizeAndAlign.size > MaxAllocationSize || (uint32)SizeAndAlign.align > PoolAlignment)
	{
		return nullptr;
	}

	FRHIPoolAllocationData* AllocationData = new FRHIPoolAllocationData();
	AllocationData->Reset();

	if (!TryAllocateInternal((uint32)SizeAndAlign.size, (uint32)SizeAndAlign.align, Config.ResourceTypes, *AllocationData))
	{
		delete AllocationData;
		return nullptr;
	}

	FMetalMemoryPool& Pool = GetPool(*AllocationData);
	MTLTexturePtr Texture = NS::TransferPtr(Pool.GetHeap()->newTexture(Desc, AllocationData->GetOffset()));
	checkf(Texture, TEXT("Pool allocation of a %llu byte texture produced no texture."), SizeAndAlign.size);

	if (InOwner != nullptr)
	{
		AllocationData->SetOwner(InOwner);
	}

	AllocationData->Unlock();

#if STATS || ENABLE_LOW_LEVEL_MEM_TRACKER
	MetalLLM::LogAllocTexture(Texture.get());
#endif

	{
		FScopeLock Lock(&LiveAllocationsCS);
		LiveAllocations.Add(Texture.get(), AllocationData);
	}

	return Texture;
}

#if METAL_RHI_RAYTRACING
MTLAccelerationStructurePtr FMetalPoolAllocator::AllocateAccelerationStructure(uint32 Size)
{
	check(Config.Strategy == ERHIResourceAllocationStrategy::PlacedResource);
	check(Config.bAccelerationStructures);

	MTL_SCOPED_AUTORELEASE_POOL;

	const MTL::SizeAndAlign SizeAndAlign = Device.GetDevice()->heapAccelerationStructureSizeAndAlign(Size);

	if (SizeAndAlign.size > MaxAllocationSize || (uint32)SizeAndAlign.align > PoolAlignment)
	{
		return nullptr;
	}

	FRHIPoolAllocationData* AllocationData = new FRHIPoolAllocationData();
	AllocationData->Reset();

	if (!TryAllocateInternal((uint32)SizeAndAlign.size, (uint32)SizeAndAlign.align, Config.ResourceTypes, *AllocationData))
	{
		delete AllocationData;
		return nullptr;
	}

	FMetalMemoryPool& Pool = GetPool(*AllocationData);
	MTLAccelerationStructurePtr AccelerationStructure = NS::TransferPtr(
		Pool.GetHeap()->newAccelerationStructure((NS::UInteger)SizeAndAlign.size, AllocationData->GetOffset()));
	checkf(AccelerationStructure, TEXT("Pool allocation of a %llu byte acceleration structure produced none."), SizeAndAlign.size);

	AllocationData->Unlock();

	{
		FScopeLock Lock(&LiveAllocationsCS);
		LiveAllocations.Add(AccelerationStructure.get(), AllocationData);
	}

	return AccelerationStructure;
}

bool FMetalPoolAllocator::ReleaseAccelerationStructure(MTL::AccelerationStructure* InAccelerationStructure)
{
	// The caller's MTLAccelerationStructurePtr releases the object itself, as with textures.
	return Free(InAccelerationStructure);
}
#endif // METAL_RHI_RAYTRACING

void FMetalPoolAllocator::ReleaseBuffer(FMetalBuffer* Buffer)
{
	if (Config.Strategy == ERHIResourceAllocationStrategy::PlacedResource)
	{
		Buffer->GetMTLBuffer()->release();
	}

	Free(Buffer);
}

bool FMetalPoolAllocator::ReleaseTexture(MTL::Texture* Texture)
{
	if (!Free(Texture))
	{
		return false;
	}

#if STATS || ENABLE_LOW_LEVEL_MEM_TRACKER
	MetalLLM::LogFreeTexture(Texture);
#endif

	return true;
}

bool FMetalPoolAllocator::Free(const void* InKey)
{
	FRHIPoolAllocationData* AllocationData = nullptr;
	{
		FScopeLock MapLock(&LiveAllocationsCS);
		LiveAllocations.RemoveAndCopyValue(InKey, AllocationData);
	}

	// Not an allocation in this pool
	if (!AllocationData)
	{
		return false;
	}

	if (FRHIPoolResource* Owner = AllocationData->GetOwner())
	{
		CopyQueue.Cancel(Owner);

		// Cancel only drops the queued copy.
		QueueFrameFencedRelease(Owner);
	}

	// This exact block may still be the destination of an outstanding defrag copy (locked by
	// HandleDefragRequest, unlocked only once its batch retires). Freeing it now would hand an
	// address the GPU may still be writing to back to the free list - defer onto the same batch.
	if (AllocationData->IsLocked() && DeferPendingDestroy(AllocationData))
	{
		return true;
	}

	CancelPendingUnlock(AllocationData);

	{
		FScopeLock PoolLock(&CS);

		FRHIPoolAllocationData ReleasedData;
		ReleasedData.MoveFrom(*AllocationData, true /*InLocked*/);
		DeallocateAndResetEmptyTicks(ReleasedData);
	}

	delete AllocationData;
	return true;
}

bool FMetalPoolAllocator::DeferPendingDestroy(const FRHIPoolAllocationData* InBlock)
{
	FScopeLock PoolLock(&CS);

	for (FFrameFencedOperation& Operation : FrameFencedOperations)
	{
		if (Operation.Operation == FFrameFencedOperation::EOperation::Unlock
			&& Operation.AllocationData == InBlock)
		{
			// ProcessFrameFencedOperations already deallocates a retired Deallocate op once its batch
			// completes - converting in place means the free waits on the same GPU fence the pending
			// copy already waits on.
			Operation.Operation = FFrameFencedOperation::EOperation::Deallocate;
			return true;
		}
	}

	return false;
}

FRHIMemoryPool* FMetalPoolAllocator::CreateNewPool(int16 InPoolIndex, uint32 InMinimumAllocationSize, ERHIPoolResourceTypes InAllocationResourceType)
{
	// Round up to a power of two when the request exceeds the default, capped at MaxAllocationSize,
	uint32 NewPoolSize = (uint32)DefaultPoolSize;
	if (InMinimumAllocationSize > NewPoolSize)
	{
		check(InMinimumAllocationSize <= MaxAllocationSize);
		NewPoolSize = FMath::Min(FMath::RoundUpToPowerOfTwo(InMinimumAllocationSize), (uint32)MaxAllocationSize);
	}

	FMetalMemoryPool* NewPool = new FMetalMemoryPool(Device, InPoolIndex, NewPoolSize, PoolAlignment,
		InAllocationResourceType, FreeListOrder, Config.Strategy, Config.MemoryClass);

	NewPool->Init();
	return NewPool;
}

bool FMetalPoolAllocator::HandleDefragRequest(FRHIContextArray const& Contexts, FRHIPoolAllocationData* InSourceBlock, FRHIPoolAllocationData& InTmpTargetBlock)
{
	FRHIPoolResource* Owner = InSourceBlock->GetOwner();
	check(Owner != nullptr);

	auto DeclineAndReleaseTarget = [this, &InTmpTargetBlock]() -> bool
	{
		FRHIPoolAllocationData TargetToRelease;
		TargetToRelease.Reset();
		TargetToRelease.MoveFrom(InTmpTargetBlock, true /*InLocked*/);
		DeallocateAndResetEmptyTicks(TargetToRelease);
		return false;
	};

	const bool bIsBufferPool = (Config.ResourceTypes == ERHIPoolResourceTypes::Buffers);

	FMetalRHIBuffer* BufferOwner = bIsBufferPool ? static_cast<FMetalRHIBuffer*>(Owner) : nullptr;
	FMetalSurface* SurfaceOwner = bIsBufferPool ? nullptr : static_cast<FMetalSurface*>(Owner);

	FMetalBufferPtr OldBuffer;
	MTLTexturePtr OldTexture;

	if (bIsBufferPool)
	{
		OldBuffer = BufferOwner->GetCurrentBufferOrNull();
		if (!OldBuffer)
		{
			return DeclineAndReleaseTarget();
		}
	}
	else
	{
		OldTexture = SurfaceOwner->Texture;
		if (!OldTexture)
		{
			return DeclineAndReleaseTarget();
		}

		const ETextureCreateFlags SurfaceFlags = SurfaceOwner->GetDesc().Flags;

		// Colour/Depth RT's are opt-in
		if (!MetalPoolDefragRenderTargetsEnabled()
			&& EnumHasAnyFlags(SurfaceFlags, TexCreate_RenderTargetable | TexCreate_DepthStencilTargetable))
		{
			return DeclineAndReleaseTarget();
		}

		// TODO: Carl - Multi-sample
		if (OldTexture->sampleCount() > 1)
		{
			return DeclineAndReleaseTarget();
		}

	}

	const uint32 CopySize = InSourceBlock->GetSize();

	const int16 SourcePoolIndex = InSourceBlock->GetPoolIndex();
	const int16 TargetPoolIndex = InTmpTargetBlock.GetPoolIndex();

	FRHIPoolAllocationData* OldRange = new FRHIPoolAllocationData();
	OldRange->Reset();
	OldRange->MoveFrom(*InSourceBlock, true /*InLocked*/);

	// InSourceBlock is Reset by the move above, including its owner.
	InSourceBlock->MoveFrom(InTmpTargetBlock, true /*InLocked*/);
	InSourceBlock->SetOwner(Owner);

	const FRHIPoolMoveRequest MoveRequest{ Contexts, InSourceBlock };
	const bool bMoved = bIsBufferPool ? BufferOwner->OnAllocationMoved(MoveRequest)	: SurfaceOwner->OnAllocationMoved(MoveRequest);

	if (!bMoved)
	{
		{
			FRHIPoolAllocationData TargetToRelease;
			TargetToRelease.Reset();
			TargetToRelease.MoveFrom(*InSourceBlock, true /*InLocked*/);
			DeallocateAndResetEmptyTicks(TargetToRelease);
		}

		// TryClear only ever offers unlocked blocks, so restore it unlocked.
		InSourceBlock->MoveFrom(*OldRange, false /*InLocked*/);
		InSourceBlock->SetOwner(Owner);

		delete OldRange;
		return false;
	}

	// The map key changed with the native handle; rekeyed inside OnAllocationMoved.
	{
		FScopeLock SourceLock(&CopySourcesCS);
		CopySources.Add(OldRange, FDefragCopySource{ OldBuffer, OldTexture, Owner, CopySize });
	}

#if STATS || ENABLE_LOW_LEVEL_MEM_TRACKER
	// The relocated texture is freed through ReleaseTexture like any pool texture; OldTexture is untracked
	// when its copy retires.
	if (SurfaceOwner)
	{
		MetalLLM::LogAllocTexture(SurfaceOwner->Texture.get());
	}
#endif

	CopyQueue.Enqueue(FRHIPoolDefragCopyQueue::FCopyOp{ Owner, OldRange, InSourceBlock });

	// The destination stays locked until its frame retires, so nothing relocates or reuses it while
	// the copy is in flight.
	{
		for (FFrameFencedOperation& Existing : FrameFencedOperations)
		{
			if (Existing.Operation == FFrameFencedOperation::EOperation::Unlock
				&& Existing.AllocationData == InSourceBlock)
			{
				Existing.Operation = FFrameFencedOperation::EOperation::Nop;
				Existing.AllocationData = nullptr;
			}
		}

		FFrameFencedOperation& UnlockOp = FrameFencedOperations.Emplace_GetRef();
		UnlockOp.Operation = FFrameFencedOperation::EOperation::Unlock;
		UnlockOp.BatchId = NextCopyBatchId;
		UnlockOp.AllocationData = InSourceBlock;
	}

	return true;
}

void FMetalPoolAllocator::FlushDefragCopies(FRHIContextArray const& Contexts)
{
	CopyQueue.Flush(Contexts,
		[this](FRHIContextArray const& InContexts, const FRHIPoolDefragCopyQueue::FCopyOp& Op)
		{
			FDefragCopySource Source;
			{
				FScopeLock SourceLock(&CopySourcesCS);
				if (const FDefragCopySource* Found = CopySources.Find(Op.OldBlock))
				{
					Source = *Found;
				}
			}

			FMetalRHICommandContext* Context = FMetalContextArray(InContexts)[ERHIPipeline::Graphics];
			check(Context);

			if (Source.SourceBuffer)
			{
				FMetalRHIBuffer* BufferOwner = static_cast<FMetalRHIBuffer*>(Op.Resource);
				FMetalBufferPtr DestBuffer = BufferOwner->GetCurrentBufferOrNull();
				if (!DestBuffer)
				{
					return;
				}

				Context->BeginBlitEncoder();
				Context->CopyFromBufferToBuffer(Source.SourceBuffer, 0, DestBuffer, 0, Source.Size);

				Context->EmitProducerBarrier(MTL::StageBlit, MTL::StageAll, /*bResourceAlias=*/false);
				Context->EndBlitEncoder();
			}
			else if (Source.SourceTexture)
			{
				FMetalSurface* SurfaceOwner = static_cast<FMetalSurface*>(Op.Resource);
				MTLTexturePtr DestTexture = SurfaceOwner->Texture;
				if (!DestTexture)
				{
					return;
				}

				Context->BeginBlitEncoder();
				Context->CopyFromTextureToTexture(Source.SourceTexture.get(), DestTexture.get());

				Context->EmitProducerBarrier(MTL::StageBlit, MTL::StageAll, /*bResourceAlias=*/false);
				Context->EndBlitEncoder();
			}
		},
		[](FRHIContextArray const& InContexts)
		{
			checkf(!GSupportsEfficientAsyncCompute,
				TEXT("Metal defrag copies are encoded on graphics only. Async compute is now enabled, "
					 "so a real cross-pipe fence is required here."));
		});

	// Every op has been encoded, so close the batch.
	QueueFrameFencedRelease(nullptr);
	CloseCopyBatch();
}

void FMetalPoolAllocator::CloseCopyBatch()
{
	uint64 BatchId = 0;
	{
		FScopeLock PoolLock(&CS);

		// Nothing queued against this batch, so there is nothing to wait for and no reason to pay for
		// an end-of-pipe task.
		if (!FrameFencedOperations.ContainsByPredicate([this](const FFrameFencedOperation& Operation)
			{
				return Operation.BatchId == NextCopyBatchId;
			}))
		{
			return;
		}

		BatchId = NextCopyBatchId++;
	}

	FMetalDynamicRHI::Get().DeferredDelete([this, BatchId]()
	{
		uint64 Previous = CompletedCopyBatchId.load(std::memory_order_relaxed);
		while (Previous < BatchId
			&& !CompletedCopyBatchId.compare_exchange_weak(Previous, BatchId,
				std::memory_order_release, std::memory_order_relaxed))
		{
		}
	});
}

void FMetalPoolAllocator::QueueFrameFencedRelease(FRHIPoolResource* InOwner)
{
	TMap<const FRHIPoolAllocationData*, FDefragCopySource> Released;
	{
		// CS before CopySourcesCS, see HandleDefragRequest
		FScopeLock PoolLockForOrder(&CS);
		FScopeLock SourceLock(&CopySourcesCS);
		if (InOwner == nullptr)
		{
			Released = MoveTemp(CopySources);
			CopySources.Reset();
		}
		else
		{
			for (auto It = CopySources.CreateIterator(); It; ++It)
			{
				if (It.Value().Owner == InOwner)
				{
					Released.Add(It.Key(), It.Value());
					It.RemoveCurrent();
				}
			}
		}
	}

	if (Released.IsEmpty())
	{
		return;
	}

	FScopeLock PoolLock(&CS);

	for (TPair<const FRHIPoolAllocationData*, FDefragCopySource>& Pair : Released)
	{
		FFrameFencedOperation& DeallocateOp = FrameFencedOperations.Emplace_GetRef();
		DeallocateOp.Operation = FFrameFencedOperation::EOperation::Deallocate;
		DeallocateOp.BatchId = NextCopyBatchId;
		DeallocateOp.AllocationData = const_cast<FRHIPoolAllocationData*>(Pair.Key);

		// Held here so the copy's source memory outlives the copy, not just the encode.
		DeallocateOp.SourceBuffer = Pair.Value.SourceBuffer;
		DeallocateOp.SourceTexture = Pair.Value.SourceTexture;
	}
}

void FMetalPoolAllocator::CancelPendingUnlock(const FRHIPoolAllocationData* InBlock)
{
	if (InBlock == nullptr)
	{
		return;
	}

	FScopeLock PoolLock(&CS);

	for (FFrameFencedOperation& Operation : FrameFencedOperations)
	{
		if (Operation.Operation == FFrameFencedOperation::EOperation::Unlock
			&& Operation.AllocationData == InBlock)
		{
			Operation.Operation = FFrameFencedOperation::EOperation::Nop;
			Operation.AllocationData = nullptr;
		}
	}
}

void FMetalPoolAllocator::ProcessFrameFencedOperations()
{
	const uint64 Completed = CompletedCopyBatchId.load(std::memory_order_acquire);

	TArray<FFrameFencedOperation> Retired;
	{
		FScopeLock PoolLock(&CS);

		for (int32 Index = 0; Index < FrameFencedOperations.Num(); )
		{
			FFrameFencedOperation& Operation = FrameFencedOperations[Index];
			const bool bRetired = Operation.Operation == FFrameFencedOperation::EOperation::Nop || Operation.BatchId <= Completed;

			if (!bRetired)
			{
				++Index;
				continue;
			}

			Retired.Add(MoveTemp(Operation));
			FrameFencedOperations.RemoveAt(Index, EAllowShrinking::No);
		}

		// Apply the ops in the same critical section that removes them. Free() looks for a block's pending
		// op under CS and deletes the block when it finds none, so once an op has left FrameFencedOperations
		// its block must already be unlocked or released.
		for (FFrameFencedOperation& Operation : Retired)
		{
			switch (Operation.Operation)
			{
			case FFrameFencedOperation::EOperation::Deallocate:
				// Deallocate asserts the block is locked, and the range was taken locked precisely so
				// nothing could claim it while the copy was outstanding.
				checkf(Operation.AllocationData->IsLocked(),
					TEXT("PoolDefrag: vacated range %p (pool %d, offset %u, size %u, %s) lost its lock ")
					TEXT("before retiring - something unlocked a block it does not own."),
					Operation.AllocationData, (int32)Operation.AllocationData->GetPoolIndex(),
					Operation.AllocationData->GetOffset(), Operation.AllocationData->GetSize(),
					Operation.AllocationData->IsAllocated() ? TEXT("allocated") : TEXT("NOT allocated"));

				DeallocateAndResetEmptyTicks(*Operation.AllocationData);
				break;

			case FFrameFencedOperation::EOperation::Unlock:
				if (Operation.AllocationData->IsLocked())
				{
					Operation.AllocationData->Unlock();
				}
				break;

			case FFrameFencedOperation::EOperation::Nop:
			default:
				break;
			}
		}
	}

	// Source releases run driver deallocation and can re-enter the allocator through
	// ~FMetalBuffer -> ReleaseBuffer -> Free, so keep them outside the pool lock.
	for (FFrameFencedOperation& Operation : Retired)
	{
		Operation.SourceBuffer.SafeRelease();

#if STATS || ENABLE_LOW_LEVEL_MEM_TRACKER
		if (Operation.SourceTexture)
		{
			MetalLLM::LogFreeTexture(Operation.SourceTexture.get());
		}
#endif
		Operation.SourceTexture.reset();

		if (Operation.Operation == FFrameFencedOperation::EOperation::Deallocate)
		{
			delete Operation.AllocationData;
			Operation.AllocationData = nullptr;
		}
	}
}

void FMetalPoolAllocator::AccumulateMemoryStats(FMetalPoolMemoryStats& IOStats)
{
	UpdateMemoryStats(IOStats.MemoryAllocated, IOStats.MemoryUsed, IOStats.MemoryFree,
					  IOStats.MemoryEndFree, IOStats.AlignmentWaste, IOStats.AllocatedPageCount, IOStats.FullPageCount);

	FScopeLock Lock(&CS);
	for (const FRHIMemoryPool* Pool : OverFlowPools)
	{
		if (Pool)
		{
			IOStats.OverflowPageCount++;
			IOStats.OverflowMemory += (uint32)Pool->GetPoolSize();
		}
	}
}

void FMetalPoolAllocator::DeallocateAndResetEmptyTicks(FRHIPoolAllocationData& InAllocationData)
{
	FScopeLock Lock(&CS);
	GetPool(InAllocationData).EmptyTickCount = 0;
	DeallocateInternal(InAllocationData);
}

void FMetalPoolAllocator::TrimEmptyPools(uint32 InFrameLag)
{
	FScopeLock Lock(&CS);

	for (int32 PoolIndex = 0; PoolIndex < Pools.Num(); ++PoolIndex)
	{
		FMetalMemoryPool* Pool = static_cast<FMetalMemoryPool*>(Pools[PoolIndex]);
		if (Pool == nullptr)
		{
			continue;
		}

		if (!Pool->IsEmpty())
		{
			Pool->EmptyTickCount = 0;
		}
		else if (++Pool->EmptyTickCount >= InFrameLag)
		{
			// Destroy defers residency removal and the native release onto the deferred-delete timeline.
			Pool->Destroy();
			delete Pool;
			Pools[PoolIndex] = nullptr;
		}
	}

	// Fill the fullest pools first so emptied pools stay empty long enough to be trimmed.
	SortPools();
}


void MetalTickPoolAllocatorDefrag(const TArray<TUniquePtr<FMetalPoolAllocator>>& InAllocators, FRHIContextArray const& Contexts)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MetalTickPoolAllocatorDefrag);

	if (GMetalPoolDefrag != 0)
	{
		const uint32 MaxCopySize = (uint32)FMath::Max(0, GMetalPoolDefragMaxCopySizePerFrame);
		uint32 CopySize = 0;

		for (const TUniquePtr<FMetalPoolAllocator>& Allocator : InAllocators)
		{
			Allocator->Defrag(Contexts, MaxCopySize, CopySize);
		}

		for (const TUniquePtr<FMetalPoolAllocator>& Allocator : InAllocators)
		{
			Allocator->FlushDefragCopies(Contexts);
			Allocator->ProcessFrameFencedOperations();
		}
	}

	if (GMetalPoolTrimEmptyPoolFrames > 0)
	{
		for (const TUniquePtr<FMetalPoolAllocator>& Allocator : InAllocators)
		{
			Allocator->TrimEmptyPools((uint32)GMetalPoolTrimEmptyPoolFrames);
		}
	}
}

#if STATS
void MetalUpdatePoolAllocatorStats(const TArray<TUniquePtr<FMetalPoolAllocator>>& InAllocators)
{
	FMetalPoolMemoryStats BufferStats;
	FMetalPoolMemoryStats TextureStats;

	for (const TUniquePtr<FMetalPoolAllocator>& Allocator : InAllocators)
	{
		const bool bTextures = EnumHasAnyFlags(Allocator->GetConfig().ResourceTypes, GMetalPoolTextureTypes);
		Allocator->AccumulateMemoryStats(bTextures ? TextureStats : BufferStats);
	}

	const auto Fragmentation = [](const FMetalPoolMemoryStats& Stats)
	{
		return Stats.MemoryFree - Stats.MemoryEndFree;
	};

	const auto FragmentationPercentage = [](const FMetalPoolMemoryStats& Stats, uint32 InFragmentation)
	{
		const uint32 FragmentationUsed = Stats.MemoryUsed + Stats.AlignmentWaste + InFragmentation;
		return FragmentationUsed == 0 ? 0.0f : float(InFragmentation) / float(FragmentationUsed);
	};

	const uint32 BufferFragmentation = Fragmentation(BufferStats);
	SET_MEMORY_STAT(STAT_MetalBufferPoolMemoryAllocated, BufferStats.MemoryAllocated);
	SET_MEMORY_STAT(STAT_MetalBufferPoolMemoryUsed, BufferStats.MemoryUsed);
	SET_MEMORY_STAT(STAT_MetalBufferPoolMemoryFree, BufferStats.MemoryFree);
	SET_MEMORY_STAT(STAT_MetalBufferPoolAlignmentWaste, BufferStats.AlignmentWaste);
	SET_MEMORY_STAT(STAT_MetalBufferPoolFragmentation, BufferFragmentation);
	SET_FLOAT_STAT(STAT_MetalBufferPoolFragmentationPercentage, FragmentationPercentage(BufferStats, BufferFragmentation));
	SET_DWORD_STAT(STAT_MetalBufferPoolPageCount, BufferStats.AllocatedPageCount);
	SET_DWORD_STAT(STAT_MetalBufferPoolFullPages, BufferStats.FullPageCount);
	SET_DWORD_STAT(STAT_MetalBufferPoolOverflowPages, BufferStats.OverflowPageCount);
	SET_MEMORY_STAT(STAT_MetalBufferPoolOverflowMemory, BufferStats.OverflowMemory);

	const uint32 TextureFragmentation = Fragmentation(TextureStats);
	SET_MEMORY_STAT(STAT_MetalTexturePoolMemoryAllocated, TextureStats.MemoryAllocated);
	SET_MEMORY_STAT(STAT_MetalTexturePoolMemoryUsed, TextureStats.MemoryUsed);
	SET_MEMORY_STAT(STAT_MetalTexturePoolMemoryFree, TextureStats.MemoryFree);
	SET_MEMORY_STAT(STAT_MetalTexturePoolAlignmentWaste, TextureStats.AlignmentWaste);
	SET_MEMORY_STAT(STAT_MetalTexturePoolFragmentation, TextureFragmentation);
	SET_FLOAT_STAT(STAT_MetalTexturePoolFragmentationPercentage, FragmentationPercentage(TextureStats, TextureFragmentation));
	SET_DWORD_STAT(STAT_MetalTexturePoolPageCount, TextureStats.AllocatedPageCount);
	SET_DWORD_STAT(STAT_MetalTexturePoolFullPages, TextureStats.FullPageCount);
	SET_DWORD_STAT(STAT_MetalTexturePoolOverflowPages, TextureStats.OverflowPageCount);
	SET_MEMORY_STAT(STAT_MetalTexturePoolOverflowMemory, TextureStats.OverflowMemory);
}
#endif // STATS

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST

void FMetalPoolAllocator::DumpPools(FOutputDevice& Ar)
{
	FScopeLock Lock(&CS);

	Ar.Logf(TEXT("  %s / %s / %s: %d pool(s), %d overflow"),
		Config.MemoryClass == EMetalMemoryClass::DeviceOnly ? TEXT("DeviceOnly") : TEXT("HostShared"),
		EnumHasAnyFlags(Config.ResourceTypes, GMetalPoolTextureTypes) ? TEXT("Textures") : TEXT("Buffers"),
		Config.Strategy == ERHIResourceAllocationStrategy::PlacedResource ? TEXT("Placed") : TEXT("ManualSubAlloc"),
		Pools.Num(), OverFlowPools.Num());

	for (const FRHIMemoryPool* Pool : Pools)
	{
		if (!Pool)
		{
			continue;
		}

		// maxAvailableSize is the largest single resource the heap could still place, which is the
		// figure that actually predicts a placement failure - GetFreeSize can be much larger.
		const FMetalMemoryPool& MetalPool = *static_cast<const FMetalMemoryPool*>(Pool);
		const uint64 MaxAvailable = MetalPool.GetStrategy() == ERHIResourceAllocationStrategy::PlacedResource
			? MetalPool.GetHeap()->maxAvailableSize(MetalPool.GetPoolAlignment())
			: Pool->GetFreeSize();

		Ar.Logf(TEXT("    pool %d: %llu KB total, %llu KB used, %llu KB free, %u KB align waste, %u blocks, %llu KB max available%s"),
			Pool->GetPoolIndex(), Pool->GetPoolSize() / 1024, Pool->GetUsedSize() / 1024,
			Pool->GetFreeSize() / 1024, Pool->GetAlignmentWaste() / 1024, Pool->GetAllocatedBlocks(),
			MaxAvailable / 1024, Pool->IsFull() ? TEXT(" (FULL)") : TEXT(""));
	}
}

static void DumpMetalPoolAllocators(const TArray<FString>& Args, UWorld*, FOutputDevice& Ar)
{
	if (!MetalUsePoolAllocator())
	{
		Ar.Logf(TEXT("Metal pool allocator is disabled - rhi.Metal.UsePoolAllocator is 0."));
		return;
	}

	// Reads live pool bookkeeping under each allocator's own lock, so it is safe to sample from the
	// game thread without stalling the renderer.
	FMetalDevice& Device = static_cast<FMetalRHICommandContext*>(FMetalDynamicRHI::Get().RHIGetDefaultContext())->GetDevice();
	const TArray<TUniquePtr<FMetalPoolAllocator>>& Allocators = Device.GetResourceHeap().GetPoolAllocators();

	Ar.Logf(TEXT("Metal pool allocators (%d instance(s)):"), Allocators.Num());
	for (const TUniquePtr<FMetalPoolAllocator>& Allocator : Allocators)
	{
		Allocator->DumpPools(Ar);
	}
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GMetalPoolAllocatorDumpCmd(
	TEXT("rhi.Metal.PoolAllocator.Dump"),
	TEXT("Print per-pool occupancy, alignment waste and max available size for every Metal pool allocator."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&DumpMetalPoolAllocators));
#endif
