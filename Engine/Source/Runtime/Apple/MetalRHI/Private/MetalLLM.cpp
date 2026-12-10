// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetalLLM.h"
#include "MetalCommandQueue.h"
#include "MetalProfiler.h"
#include "MetalResources.h"
#include "MetalDevice.h"
#include "RenderUtils.h"
#include "HAL/LowLevelMemStats.h"

#include <atomic>
#include <objc/runtime.h>

#if ENABLE_LOW_LEVEL_MEM_TRACKER

struct FLLMTagInfoMetal
{
	const TCHAR* Name;
	FName StatName;				// shows in the LLMFULL stat group
	FName SummaryStatName;		// shows in the LLM summary stat group
};

DECLARE_LLM_MEMORY_STAT(TEXT("Metal Buffers"), STAT_MetalBuffersLLM, STATGROUP_LLMPlatform);
DECLARE_LLM_MEMORY_STAT(TEXT("Metal Textures"), STAT_MetalTexturesLLM, STATGROUP_LLMPlatform);
DECLARE_LLM_MEMORY_STAT(TEXT("Metal Heaps"), STAT_MetalHeapsLLM, STATGROUP_LLMPlatform);
DECLARE_LLM_MEMORY_STAT(TEXT("Metal RenderTargets"), STAT_MetalRenderTargetsLLM, STATGROUP_LLMPlatform);
DECLARE_LLM_MEMORY_STAT(TEXT("Metal AccelerationStructures"), STAT_MetalAccelerationStructuresLLM, STATGROUP_LLMPlatform);

// *** order must match ELLMTagMetal enum ***
const FLLMTagInfoMetal ELLMTagNamesMetal[] =
{
	// csv name									// stat name										// summary stat name						// enum value
	{ TEXT("Metal Buffers"),					GET_STATFNAME(STAT_MetalBuffersLLM),				GET_STATFNAME(STAT_EngineSummaryLLM) },		// ELLMTagMetal::Buffers
	{ TEXT("Metal Textures"),					GET_STATFNAME(STAT_MetalTexturesLLM),				GET_STATFNAME(STAT_EngineSummaryLLM) },		// ELLMTagMetal::Textures
	{ TEXT("Metal Heaps"),						GET_STATFNAME(STAT_MetalHeapsLLM),					GET_STATFNAME(STAT_EngineSummaryLLM) },		// ELLMTagMetal::Heaps
	{ TEXT("Metal Render Targets"),				GET_STATFNAME(STAT_MetalRenderTargetsLLM),			GET_STATFNAME(STAT_EngineSummaryLLM) },		// ELLMTagMetal::RenderTargets
	{ TEXT("Metal Acceleration Structures"),	GET_STATFNAME(STAT_MetalAccelerationStructuresLLM),	GET_STATFNAME(STAT_EngineSummaryLLM) },		// ELLMTagMetal::AccelerationStructures	
};

/*
 * Register Metal tags with LLM
 */
void MetalLLM::Initialise()
{
	int32 TagCount = sizeof(ELLMTagNamesMetal) / sizeof(FLLMTagInfoMetal);

	for (int32 Index = 0; Index < TagCount; ++Index)
	{
		int32 Tag = (int32)ELLMTagApple::AppleMetalTagsStart + Index;
		const FLLMTagInfoMetal& TagInfo = ELLMTagNamesMetal[Index];

		FLowLevelMemTracker::Get().RegisterPlatformTag(Tag, TagInfo.Name, TagInfo.StatName, TagInfo.SummaryStatName);
	}
}

#endif		// #if ENABLE_LOW_LEVEL_MEM_TRACKER

@implementation FMetalDeallocHandler

APPLE_PLATFORM_OBJECT_ALLOC_OVERRIDES(FMetalDeallocHandler)

-(instancetype)initWithBlock:(dispatch_block_t)InBlock
{
	self = [super init];
	if (self)
	{
		self->Block = Block_copy(InBlock);
	}
	return self;
}
-(void)dealloc
{
	self->Block();
	Block_release(self->Block);
	[super dealloc];
}
@end

// Heaps are freed from their dealloc handler on whichever thread drops the last reference. Stat messages
// from such threads can be held until that thread posts again in a later frame, so the heap stats are
// accumulated here and published from the RHI frame tick instead.
static std::atomic<int64> GMetalLiveHeapBytes{0};
static std::atomic<int32> GMetalLiveHeapCount{0};

static MTL::PixelFormat FromSRGBFormat(MTL::PixelFormat Format)
{
    MTL::PixelFormat MTLFormat = Format;
	
	switch (Format)
	{
		case MTL::PixelFormatRGBA8Unorm_sRGB:
			MTLFormat = MTL::PixelFormatRGBA8Unorm;
			break;
		case MTL::PixelFormatBGRA8Unorm_sRGB:
			MTLFormat = MTL::PixelFormatBGRA8Unorm;
			break;
#if PLATFORM_MAC
		case MTL::PixelFormatBC1_RGBA_sRGB:
			MTLFormat = MTL::PixelFormatBC1_RGBA;
			break;
		case MTL::PixelFormatBC2_RGBA_sRGB:
			MTLFormat = MTL::PixelFormatBC2_RGBA;
			break;
		case MTL::PixelFormatBC3_RGBA_sRGB:
			MTLFormat = MTL::PixelFormatBC3_RGBA;
			break;
		case MTL::PixelFormatBC7_RGBAUnorm_sRGB:
			MTLFormat = MTL::PixelFormatBC7_RGBAUnorm;
			break;
#endif //PLATFORM_MAC
#if PLATFORM_IOS
		case MTL::PixelFormatR8Unorm_sRGB:
			MTLFormat = MTL::PixelFormatR8Unorm;
			break;
		case MTL::PixelFormatPVRTC_RGBA_2BPP_sRGB:
			MTLFormat = MTL::PixelFormatPVRTC_RGBA_2BPP;
			break;
		case MTL::PixelFormatPVRTC_RGBA_4BPP_sRGB:
			MTLFormat = MTL::PixelFormatPVRTC_RGBA_4BPP;
			break;
		case MTL::PixelFormatASTC_4x4_sRGB:
			MTLFormat = MTL::PixelFormatASTC_4x4_LDR;
			break;
		case MTL::PixelFormatASTC_6x6_sRGB:
			MTLFormat = MTL::PixelFormatASTC_6x6_LDR;
			break;
		case MTL::PixelFormatASTC_8x8_sRGB:
			MTLFormat = MTL::PixelFormatASTC_8x8_LDR;
			break;
		case MTL::PixelFormatASTC_10x10_sRGB:
			MTLFormat = MTL::PixelFormatASTC_10x10_LDR;
			break;
		case MTL::PixelFormatASTC_12x12_sRGB:
			MTLFormat = MTL::PixelFormatASTC_12x12_LDR;
			break;
#endif //PLATFORM_IOS
		default:
			break;
	}
	
	return MTLFormat;
}

static EPixelFormat MetalToRHIPixelFormat(MTL::PixelFormat Format)
{
	Format = FromSRGBFormat(Format);
	for (uint32 i = 0; i < PF_MAX; i++)
	{
		if((MTL::PixelFormat)GPixelFormats[i].PlatformFormat == Format)
		{
			return (EPixelFormat)i;
		}
	}
	check(false);
	return PF_MAX;
}

namespace
{
	// Metal resource memory is not routed through FMalloc, so a resource that is only registered with the Platform tracker is
	// invisible to the Default tracker and surfaces there as LLM/Untracked instead of under a Metal tag. Standalone resources
	// and pool backing buffers are therefore registered with both trackers (the same approach as some other RHIs).
	// - MTLHeaps are Platform-only, per the cross-RHI convention that backing stores belong to the Platform tracker. Placed
	//   textures from the texture heaps are logged individually, so mirroring the heap as well would double-count them in
	//   the Default tracker.
	// - Memoryless textures live purely in on-chip tile memory with no system-memory backing, so LogAllocTexture logs
	//   them to neither tracker.
	// - The Metal object is itself a malloc allocation the malloc zone proxy tracks at the same address, so resources are
	//   keyed one byte past it; if we used the same memory address it would replace the malloc allocation and leak its
	//   size.
	const void* GetTrackingKey(void* Ptr)
	{
		return static_cast<const uint8*>(Ptr) + 1;
	}

	void LogAllocToTrackers(void* Ptr, uint64 Size, bool bPlatformTrackerOnly)
	{
		[[maybe_unused]] const void* Key = GetTrackingKey(Ptr);
		if (bPlatformTrackerOnly)
		{
			LLM_IF_ENABLED(FLowLevelMemTracker::Get().OnLowLevelAlloc(ELLMTracker::Platform, Key, Size, ELLMTag::Untagged, ELLMAllocType::System));
		}
		else
		{
			LLM_IF_ENABLED(FLowLevelMemTracker::Get().OnLowLevelAlloc(ELLMTracker::Default, Key, Size, ELLMTag::Untagged, ELLMAllocType::RHI));
			LLM_IF_ENABLED(FLowLevelMemTracker::Get().OnLowLevelAlloc(ELLMTracker::Platform, Key, Size, ELLMTag::Untagged, ELLMAllocType::RHI));
		}
	}

	void LogFreeFromTrackers(void* Ptr, bool bPlatformTrackerOnly)
	{
		[[maybe_unused]] const void* Key = GetTrackingKey(Ptr);
		if (bPlatformTrackerOnly)
		{
			LLM_IF_ENABLED(FLowLevelMemTracker::Get().OnLowLevelFree(ELLMTracker::Platform, Key, ELLMAllocType::System));
		}
		else
		{
			LLM_IF_ENABLED(FLowLevelMemTracker::Get().OnLowLevelFree(ELLMTracker::Default, Key, ELLMAllocType::RHI));
			LLM_IF_ENABLED(FLowLevelMemTracker::Get().OnLowLevelFree(ELLMTracker::Platform, Key, ELLMAllocType::RHI));
		}
	}
}

void MetalLLM::LogAllocTexture(MTL::Texture* Texture)
{
	uint64 Size = Texture->allocatedSize();
	void* Ptr = (void*)Texture;

#if PLATFORM_IOS
	const bool bMemoryless = (Texture->storageMode() == MTL::StorageModeMemoryless);
#else
	const bool bMemoryless = false;
#endif
	if (!bMemoryless)
	{
		INC_MEMORY_STAT_BY(STAT_MetalTextureMemory, Size);

		if (Texture->usage() & MTL::TextureUsageRenderTarget)
		{
			LLM_SCOPE_METAL(ELLMTagMetal::RenderTargets);
			LLM_PLATFORM_SCOPE_METAL(ELLMTagMetal::RenderTargets);
			LogAllocToTrackers(Ptr, Size, false);
		}
		else
		{
			LLM_SCOPE_METAL(ELLMTagMetal::Textures);
			LLM_PLATFORM_SCOPE_METAL(ELLMTagMetal::Textures);
			LogAllocToTrackers(Ptr, Size, false);
		}
	}
	INC_DWORD_STAT(STAT_MetalTextureCount);
}

void MetalLLM::LogFreeTexture(MTL::Texture* Texture)
{
	uint64 Size = Texture->allocatedSize();
	void* Ptr = (void*)Texture;

#if PLATFORM_IOS
	const bool bMemoryless = (Texture->storageMode() == MTL::StorageModeMemoryless);
#else
	const bool bMemoryless = false;
#endif
	if (!bMemoryless)
	{
		DEC_MEMORY_STAT_BY(STAT_MetalTextureMemory, Size);
		LogFreeFromTrackers(Ptr, false);
	}
	DEC_DWORD_STAT(STAT_MetalTextureCount);

}

void MetalLLM::LogAllocBufferNative(MTL::Buffer* Buffer)
{
    void* Ptr = (void*)Buffer;
    uint64 Size = Buffer->length();

	LLM_SCOPE_METAL(ELLMTagMetal::Buffers);
	LLM_PLATFORM_SCOPE_METAL(ELLMTagMetal::Buffers);
    INC_MEMORY_STAT_BY(STAT_MetalBufferMemory, Size);
    INC_DWORD_STAT(STAT_MetalBufferCount);

	LogAllocToTrackers(Ptr, Size, false);
}

void MetalLLM::LogFreeBufferNative(MTL::Buffer* Buffer)
{
	void* Ptr = (void*)Buffer;
	uint64 Size = Buffer->length();

	DEC_MEMORY_STAT_BY(STAT_MetalBufferMemory, Size);
	DEC_DWORD_STAT(STAT_MetalBufferCount);

	LogFreeFromTrackers(Ptr, false);
}

void MetalLLM::LogAllocHeap(MTL::Heap* Heap)
{
	void* Ptr = (void*)Heap;
	uint64 Size = Heap->size();

	LLM_PLATFORM_SCOPE_METAL(ELLMTagMetal::Heaps);
	GMetalLiveHeapBytes.fetch_add((int64)Size, std::memory_order_relaxed);
	GMetalLiveHeapCount.fetch_add(1, std::memory_order_relaxed);

	LogAllocToTrackers(Ptr, Size, true /* bPlatformTrackerOnly */);
	// Assign a dealloc handler to untrack the memory - but don't track the dispatch block!
	{
		LLM_SCOPED_PAUSE_TRACKING(ELLMAllocType::System);

		objc_setAssociatedObject((__bridge id<MTLHeap>)Heap, (void*)&MetalLLM::LogAllocHeap,
								 [[[FMetalDeallocHandler alloc] initWithBlock:^{
			LogFreeFromTrackers(Ptr, true /* bPlatformTrackerOnly */);

			GMetalLiveHeapBytes.fetch_sub((int64)Size, std::memory_order_relaxed);
			GMetalLiveHeapCount.fetch_sub(1, std::memory_order_relaxed);
		}] autorelease],
		OBJC_ASSOCIATION_RETAIN);
	}
}

void MetalLLM::LogAliasTexture(MTL::Texture* Texture)
{
	objc_setAssociatedObject((__bridge id<MTLTexture>)Texture, (void*)&MetalLLM::LogAllocTexture, nullptr, OBJC_ASSOCIATION_RETAIN);
}

void MetalLLM::UpdateHeapStats()
{
	SET_MEMORY_STAT(STAT_MetalHeapMemory, GMetalLiveHeapBytes.load(std::memory_order_relaxed));
	SET_DWORD_STAT(STAT_MetalHeapCount, GMetalLiveHeapCount.load(std::memory_order_relaxed));
}

void MetalBufferStats::UpdateBufferStats(const FRHIBufferDesc& BufferDesc, int64 BufferSize, bool bAllocating)
{
	UE::RHICore::UpdateGlobalBufferStats(BufferDesc, BufferSize, bAllocating);
}

void MetalBufferStats::UpdateUniformBufferStats(int64 BufferSize, bool bAllocating)
{
	UE::RHICore::UpdateGlobalUniformBufferStats(BufferSize, bAllocating);
}
