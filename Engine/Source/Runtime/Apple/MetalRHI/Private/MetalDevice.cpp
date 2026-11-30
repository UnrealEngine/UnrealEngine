// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	MetalDevice.cpp: Metal RHI device implementation.
=============================================================================*/

#include "MetalDevice.h"
#include "Apple/ScopeAutoreleasePool.h"
#include "MetalRHI.h"
#include "MetalRHIPrivate.h"
#include "MetalRHIRenderQuery.h"
#include "MetalVertexDeclaration.h"
#include "MetalShaderTypes.h"
#include "MetalGraphicsPipelineState.h"

#include "Metal3CommandEncoder.h"
#include "Metal4CommandEncoder.h"
#include "Metal3CommandEncoder.h"
#include "Metal4CommandEncoder.h"

#include "MetalRHIContext.h"
#include "MetalDynamicRHI.h"
#include "MetalPoolAllocator.h"
#include "MetalResources.h"
#include "RHICoreStats.h"
#include "Misc/App.h"
#if PLATFORM_IOS
#include "IOS/IOSAppDelegate.h"
#endif
#include "Misc/ConfigCacheIni.h"
#include "HAL/PlatformFramePacer.h"
#include "Runtime/HeadMountedDisplay/Public/IHeadMountedDisplayModule.h"

#include "MetalStaticSamplers.h"
#include "MetalProfiler.h"
#include "MetalCommandBuffer.h"
#include "MetalLLM.h"

#include "MetalBindlessDescriptors.h"
#include "MetalTempAllocator.h"
#include "Metal3Compiler.h"
#include "Metal4Compiler.h"
#include "MetalSubmission.h"
#include "Misc/ScopeLock.h"

#if PLATFORM_MAC
#include "Misc/MessageDialog.h"
#endif

int32 GMetalSupportsIntermediateBackBuffer = 0;
static FAutoConsoleVariableRef CVarMetalSupportsIntermediateBackBuffer(
	TEXT("rhi.Metal.SupportsIntermediateBackBuffer"),
	GMetalSupportsIntermediateBackBuffer,
	TEXT("When enabled (> 0) allocate an intermediate texture to use as the back-buffer & blit from there into the actual device back-buffer (Off by default (0))"), ECVF_ReadOnly);

#if PLATFORM_MAC
static int32 GMetalCommandQueueSize = 5120; // This number is large due to texture streaming - currently each texture is its own command-buffer.
// The whole MetalRHI needs to be changed to use MTLHeaps/MTLFences & reworked so that operations with the same synchronisation requirements are collapsed into a single blit command-encoder/buffer.
#else
static int32 GMetalCommandQueueSize = 0;
#endif

#if METAL_DEBUG_OPTIONS
int32 GMetalBufferScribble = 0; // Deliberately not static, see InitFrame_UniformBufferPoolCleanup
static FAutoConsoleVariableRef CVarMetalBufferScribble(
	TEXT("rhi.Metal.BufferScribble"),
	GMetalBufferScribble,
	TEXT("Debug option: when enabled will scribble over the buffer contents with a single value when releasing buffer objects, or regions thereof. (Default: 0, Off)"));

static int32 GMetalResourceDeferDeleteNumFrames = 0;
static FAutoConsoleVariableRef CVarMetalResourceDeferDeleteNumFrames(
	TEXT("rhi.Metal.ResourceDeferDeleteNumFrames"),
	GMetalResourceDeferDeleteNumFrames,
	TEXT("Debug option: set to the number of frames that must have passed before resource free-lists are processed and resources disposed of. (Default: 0, Off)"));
#endif

int32 GMetalResourcePurgeOnDelete = 1;
static FAutoConsoleVariableRef CVarMetalResourcePurgeOnDelete(
	TEXT("rhi.Metal.ResourcePurgeOnDelete"),
	GMetalResourcePurgeOnDelete,
	TEXT("When enabled all MTLResource objects will have their backing stores purged on release - any subsequent access will be invalid and cause a command-buffer failure. Useful for making intermittent resource lifetime errors more common and easier to track. (Default: 0, Off)"));

#if UE_BUILD_SHIPPING
int32 GMetalRuntimeDebugLevel = 0;
#else
int32 GMetalRuntimeDebugLevel = 1;
#endif
static FAutoConsoleVariableRef CVarMetalRuntimeDebugLevel(
	TEXT("rhi.Metal.RuntimeDebugLevel"),
	GMetalRuntimeDebugLevel,
	TEXT("The level of debug validation performed by MetalRHI in addition to the underlying Metal API & validation layer.\n")
	TEXT("Each subsequent level adds more tests and reporting in addition to the previous level.\n")
	TEXT("*LEVELS >= 3 ARE IGNORED IN SHIPPING AND TEST BUILDS*. (Default: 1 (Debug, Development), 0 (Test, Shipping))\n")
	TEXT("\t0: Off,\n")
	TEXT("\t1: Enable light-weight validation of resource bindings & API usage,\n")
	TEXT("\t2: Reset resource bindings when binding a PSO/Compute-Shader to simplify GPU debugging,\n")
	TEXT("\t3: Allow rhi.Metal.CommandBufferCommitThreshold to break command-encoders (except when MSAA is enabled),\n")
	TEXT("\t4: Enable slower, more extensive validation checks for resource types & encoder usage,\n")
    TEXT("\t5: Wait for each command-buffer to complete immediately after submission."));

float GMetalPresentFramePacing = 0.0f;
#if !PLATFORM_MAC
static FAutoConsoleVariableRef CVarMetalPresentFramePacing(
	TEXT("rhi.Metal.PresentFramePacing"),
	GMetalPresentFramePacing,
	TEXT("Specify the desired frame rate for presentation (iOS 10.3+ only, default: 0.0f, off"));
#endif

#if PLATFORM_MAC
static int32 GMetalDefaultUniformBufferAllocation = 1024 * 1024 * 2;
#else
static int32 GMetalDefaultUniformBufferAllocation = 1024 * 256;
#endif
static FAutoConsoleVariableRef CVarMetalDefaultUniformBufferAllocation(
    TEXT("rhi.Metal.DefaultUniformBufferAllocation"),
    GMetalDefaultUniformBufferAllocation,
    TEXT("Default size of a uniform buffer allocation."));

#if PLATFORM_MAC
static int32 GMetalTargetUniformAllocationLimit = 1024 * 1024 * 50;
#else
static int32 GMetalTargetUniformAllocationLimit = 1024 * 1024 * 5;
#endif
static FAutoConsoleVariableRef CVarMetalTargetUniformAllocationLimit(
     TEXT("rhi.Metal.TargetUniformAllocationLimit"),
     GMetalTargetUniformAllocationLimit,
     TEXT("Target Allocation limit for the uniform buffer pool."));

#if PLATFORM_MAC
static int32 GMetalTargetTransferAllocatorLimit = 1024*1024*50;
#else
static int32 GMetalTargetTransferAllocatorLimit = 1024*1024*2;
#endif
static FAutoConsoleVariableRef CVarMetalTargetTransferAllocationLimit(
	TEXT("rhi.Metal.TargetTransferAllocationLimit"),
	GMetalTargetTransferAllocatorLimit,
	TEXT("Target Allocation limit for the upload staging buffer pool."));

#if PLATFORM_MAC
static int32 GMetalDefaultTransferAllocation = 1024*1024*10;
#else
static int32 GMetalDefaultTransferAllocation = 1024*1024*1;
#endif
static FAutoConsoleVariableRef CVarMetalDefaultTransferAllocation(
	TEXT("rhi.Metal.DefaultTransferAllocation"),
	GMetalDefaultTransferAllocation,
	TEXT("Default size of a single entry in the upload pool."));

static int32 GForceNoMetalHeap = 1;
static FAutoConsoleVariableRef CVarMetalForceNoHeap(
	TEXT("rhi.Metal.ForceNoHeap"),
	GForceNoMetalHeap,
	TEXT("[IOS] When enabled, act as if -nometalheap was on the commandline\n")
	TEXT("(On by default (1))"));

int32 GMetalShaderValidationType = 0;
static FAutoConsoleVariableRef CVarMetalShaderValidationAll(
	TEXT("rhi.Metal.ShaderValidation.Type"),
	GMetalShaderValidationType,
	TEXT("Enable to set shader validation on specific types\n")
	TEXT("0: All shaders (slow, default) \n")
	TEXT("1: All compute shaders \n")
	TEXT("2: All render pipeline shaders \n")
	TEXT("3: Match shader name \n")
	TEXT("Enable to set shader validation on specific types\n"),
	ECVF_ReadOnly);

FString GMetalShaderValidationShaderName;
static FAutoConsoleVariableRef CVarMetalShaderValidationShaderName(
	TEXT("rhi.Metal.ShaderValidation.ShaderName"),
	GMetalShaderValidationShaderName,
	TEXT("Enable to set shader validation on compute shaders with a name\n"), ECVF_ReadOnly);

static int32 GMetalForceMetal3 = 0;
static FAutoConsoleVariableRef CVarMetalForceMetal3(
	TEXT("rhi.Metal.ForceMetal3"),
	GMetalForceMetal3,
	TEXT("Force a Metal API version 3.\n")
	TEXT("0: Auto - use Metal 4 if available, otherwise Metal 3 (default)\n")
	TEXT("1: Force Metal 3 API (useful for debugging)\n"),
	ECVF_ReadOnly);

static int32 GMetalEnableMetal4 = PLATFORM_MAC;
static FAutoConsoleVariableRef CVarMetalEnableMetal4(
	TEXT("rhi.Metal.EnableMetal4"),
	GMetalEnableMetal4,
	TEXT("Enable the Metal 4 RHI.\n")
	TEXT("0: Disable\n")
	TEXT("1: Enable Metal 4 API (default on Mac)\n"),
	ECVF_ReadOnly);

static int32 GMetalReservedResources = 1;
static FAutoConsoleVariableRef CVarMetalReservedResources(
	TEXT("rhi.Metal.ReservedResources"),
	GMetalReservedResources,
	TEXT("Experimental: enable reserved (sparse) resources on Metal 4 devices that support placement sparse.\n")
	TEXT("When enabled and supported, GRHIGlobals.ReservedResources.Supported is set, so the renderer can create reserved buffers and textures.\n")
	TEXT("0: Disable\n")
	TEXT("1: Enable (default)\n"),
	ECVF_ReadOnly);

static int32 GMetalReservedResourceHeapSizeMB = 16;
static FAutoConsoleVariableRef CVarMetalReservedResourceHeapSizeMB(
	TEXT("rhi.Metal.ReservedResources.HeapSizeMB"),
	GMetalReservedResourceHeapSizeMB,
	TEXT("Maximum size in megabytes of each placement heap that backs the committed part of a reserved buffer (default 16).\n")
	TEXT("A commit creates heaps only as large as the tiles it maps, so heaps can be smaller."),
	ECVF_ReadOnly);

MTL::PrimitiveTopologyClass TranslatePrimitiveTopology(uint32 PrimitiveType)
{
	switch (PrimitiveType)
	{
		case PT_TriangleList:
		case PT_TriangleStrip:
			return MTL::PrimitiveTopologyClassTriangle;
		case PT_LineList:
			return MTL::PrimitiveTopologyClassLine;
		case PT_PointList:
			return MTL::PrimitiveTopologyClassPoint;
		default:
			UE_LOGF(LogMetal, Fatal, "Unsupported primitive topology %d", (int32)PrimitiveType);
			return MTL::PrimitiveTopologyClassTriangle;
	}
}

FMetal4ArgumentTablePool::FMetal4ArgumentTablePool(FMetalDevice& InDevice) :
									Device(InDevice)
{
	ArgumentTableDesc = NS::TransferPtr(MTL4::ArgumentTableDescriptor::alloc()->init());

#if METAL_USE_METAL_SHADER_CONVERTER
	if (IsMetalBindlessEnabled())
	{
		// IR only binds its fixed buffer slots; textures/samplers are reached through the descriptor heaps.
		ArgumentTableDesc->setMaxBufferBindCount(kIRVertexBufferBindPoint + 1);
		ArgumentTableDesc->setMaxTextureBindCount(0);
		ArgumentTableDesc->setMaxSamplerStateBindCount(0);
		
		ArgumentTableDesc->setInitializeBindings(false);
	}
	else
#endif
	{
		ArgumentTableDesc->setMaxBufferBindCount(ML_MaxBuffers);
		ArgumentTableDesc->setMaxTextureBindCount(ML_MaxTextures);
		ArgumentTableDesc->setMaxSamplerStateBindCount(ML_MaxSamplers);
		
		ArgumentTableDesc->setInitializeBindings(true);
	}

	ArgumentTableDesc->setSupportAttributeStrides(false);
}

FMetal4ArgumentTablePool::~FMetal4ArgumentTablePool()
{
	FScopeLock Lock(&PoolLock);
	
	FreeArgumentTables.Empty();
}

MTL4ArgumentTablePtr FMetal4ArgumentTablePool::AllocateArgumentTable()
{
	{
		FScopeLock Lock(&PoolLock);
		
		MTL4ArgumentTablePtr ArgTable = nullptr;
		
		if(FreeArgumentTables.Dequeue(ArgTable))
		{
			return ArgTable;
		}
	}
	
	NS::Error* Error = nullptr;
	MTL4ArgumentTablePtr ArgTable = NS::TransferPtr(Device.GetDevice()->newArgumentTable(ArgumentTableDesc.get(), &Error));
	
	UE_CLOGF(Error != nullptr, LogMetal, Verbose, "Failure to create Argument Table %ls", *NSStringToFString(Error->localizedDescription()));
	
	return ArgTable;
}

void FMetal4ArgumentTablePool::FreeArgumentTable(MTL4ArgumentTablePtr ArgumentTable)
{
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
	// Zero every slot before returning the table to the pool so
	// that stale GPU addresses / ResourceIDs from a previous user can't leak through
	// to a new owner that doesn't rebind that slot.
	if (ArgumentTable.get())
	{
		const NS::UInteger BufferCount  = ArgumentTableDesc->maxBufferBindCount();
		const NS::UInteger TextureCount = ArgumentTableDesc->maxTextureBindCount();
		const NS::UInteger SamplerCount = ArgumentTableDesc->maxSamplerStateBindCount();

		for (NS::UInteger i = 0; i < BufferCount; ++i)
		{
			ArgumentTable->setAddress(0, i);
		}
		for (NS::UInteger i = 0; i < TextureCount; ++i)
		{
			ArgumentTable->setTexture(MTL::ResourceID{}, i);
		}
		for (NS::UInteger i = 0; i < SamplerCount; ++i)
		{
			ArgumentTable->setSamplerState(MTL::ResourceID{}, i);
		}
	}
#endif

	FScopeLock Lock(&PoolLock);
	FreeArgumentTables.Enqueue(ArgumentTable);
}

// One thread per record. Empty records are dropped and the rest packed at the front, so the execution range covers only
// work that runs. Commands bind the Metal Shader Converter layout explicitly (inheritBuffers = NO): resource heap at 0,
// sampler heap at 1, and the record's top-level argument buffer at 2, whose $Globals CBV holds the loose parameters.
static const ANSICHAR* GMetalShaderBundleEncodeSource = R"MSL(
#include <metal_stdlib>
using namespace metal;

struct FBundleEntry
{
	device uchar* TopLevelArgumentBuffer;
	uint PipelineIndex;
	uint RecordIndex;
	uint ThreadsPerThreadgroupX;
	uint ThreadsPerThreadgroupY;
	uint ThreadsPerThreadgroupZ;
	uint Padding;
};

struct FBundlePipeline
{
	compute_pipeline_state Pipeline;
};

struct FBundleEncodeParams
{
	command_buffer CommandBuffer;
	device const FBundleEntry* Entries;
	device const FBundlePipeline* Pipelines;
	device atomic_uint* ExecutionRange;
	device const uchar* RecordArgBuffer;
	device uchar* ResourceHeap;
	device uchar* SamplerHeap;
	uint NumEntries;
	uint ArgOffset;
	uint ArgStride;
	uint Padding;
};

kernel void EncodeShaderBundleCS(constant FBundleEncodeParams& Params [[buffer(0)]], uint EntryIndex [[thread_position_in_grid]])
{
	if (EntryIndex >= Params.NumEntries)
	{
		return;
	}

	device const FBundleEntry& Entry = Params.Entries[EntryIndex];
	device const uint* GroupCounts = (device const uint*)(Params.RecordArgBuffer + Params.ArgOffset + Entry.RecordIndex * Params.ArgStride);
	const uint3 GroupCount = uint3(GroupCounts[0], GroupCounts[1], GroupCounts[2]);
	if (GroupCount.x == 0 || GroupCount.y == 0 || GroupCount.z == 0)
	{
		return;
	}

	const uint CommandIndex = atomic_fetch_add_explicit(Params.ExecutionRange + 1, 1u, memory_order_relaxed);

	compute_command Command(Params.CommandBuffer, CommandIndex);
	Command.set_compute_pipeline_state(Params.Pipelines[Entry.PipelineIndex].Pipeline);
	Command.set_kernel_buffer(Params.ResourceHeap, 0);
	Command.set_kernel_buffer(Params.SamplerHeap, 1);
	Command.set_kernel_buffer(Entry.TopLevelArgumentBuffer, 2);
	Command.concurrent_dispatch_threadgroups(GroupCount, uint3(Entry.ThreadsPerThreadgroupX, Entry.ThreadsPerThreadgroupY, Entry.ThreadsPerThreadgroupZ));
}
)MSL";

FMetalShaderBundleResources::FMetalShaderBundleResources(FMetalDevice& InDevice)
	: Device(InDevice)
{
}

FMetalShaderBundleResources::~FMetalShaderBundleResources()
{
	Shutdown();
}

bool FMetalShaderBundleResources::Init()
{
	MTL_SCOPED_AUTORELEASE_POOL;

	if (!IsMetalBindlessEnabled())
	{
		return false;
	}

	MTL::CompileOptions* CompileOptions = MTL::CompileOptions::alloc()->init();
	CompileOptions->setLanguageVersion(MTL::LanguageVersion3_1);

	NS::Error* Error = nullptr;
	NS::String* Source = NS::String::string(GMetalShaderBundleEncodeSource, NS::UTF8StringEncoding);
	MTLLibraryPtr Library = NS::TransferPtr(Device.GetDevice()->newLibrary(Source, CompileOptions, &Error));
	CompileOptions->release();

	if (!Library)
	{
		UE_LOGF(LogMetal, Error, "Failed to compile the shader bundle encode kernel: %ls", Error ? *NSStringToFString(Error->description()) : TEXT("unknown error"));
		return false;
	}

	FMetalComputePipelineConfig Config;
	Config.ComputeShader = FMetalShaderReference(Library, TEXT("EncodeShaderBundleCS"));
	Config.MaxTotalThreadsPerThreadgroup = EncodeThreadgroupSize;
	Config.Label = NS::String::string("EncodeShaderBundleCS", NS::UTF8StringEncoding);

	FMetalPipelineResult Result = Device.GetCompiler()->CreateComputePipeline(Config, MTL::PipelineOptionNone);
	if (!Result.ComputePipeline)
	{
		UE_LOGF(LogMetal, Error, "Failed to create the shader bundle encode pipeline: %ls", Result.Error ? *NSStringToFString(Result.Error->description()) : TEXT("unknown error"));
		return false;
	}

	EncodePipeline = Result.ComputePipeline;
	return true;
}

void FMetalShaderBundleResources::Shutdown()
{
	TArray<UE::Tasks::FTask> Builds;
	{
		FScopeLock ScopeLock(&Lock);
		if (bShutdown)
		{
			return;
		}
		bShutdown = true;
		Builds = MoveTemp(PipelineVariantBuilds);
	}
	// Builds compile on the device and must finish before it is released.
	UE::Tasks::Wait(Builds);

	FScopeLock ScopeLock(&Lock);
	FMetalCommandQueueBase& CommandQueue = Device.GetCommandQueue(EMetalQueueType::Direct);
	for (MTL::IndirectCommandBuffer* CommandBuffer : AllCommandBuffers)
	{
		CommandQueue.RemoveResidencyDeferred(CommandBuffer);
		CommandBuffer->release();
	}
	AllCommandBuffers.Empty();
	for (TArray<MTL::IndirectCommandBuffer*>& FreeList : FreeCommandBuffers)
	{
		FreeList.Empty();
	}
	EncodePipeline.reset();
}

void FMetalShaderBundleResources::LaunchPipelineVariantBuild(TUniqueFunction<void()>&& Build)
{
	FScopeLock ScopeLock(&Lock);
	if (bShutdown)
	{
		return;
	}

	PipelineVariantBuilds.RemoveAllSwap([](const UE::Tasks::FTask& Task) { return Task.IsCompleted(); }, EAllowShrinking::No);
	PipelineVariantBuilds.Add(UE::Tasks::Launch(UE_SOURCE_LOCATION, MoveTemp(Build), UE::Tasks::ETaskPriority::BackgroundNormal));
}

uint32 FMetalShaderBundleResources::GetBucketIndex(uint32 NumCommands)
{
	const uint32 Capacity = FMath::Max(FMath::RoundUpToPowerOfTwo(NumCommands), MinBucketCommands);
	return FMath::FloorLog2(Capacity) - FMath::FloorLog2(MinBucketCommands);
}

MTL::IndirectCommandBuffer* FMetalShaderBundleResources::AcquireCommandBuffer(uint32 NumCommands)
{
	const uint32 BucketIndex = GetBucketIndex(NumCommands);
	checkf(BucketIndex < NumBuckets, TEXT("Shader bundle with %u records exceeds the indirect command buffer pool"), NumCommands);

	{
		FScopeLock ScopeLock(&Lock);
		if (FreeCommandBuffers[BucketIndex].Num() > 0)
		{
			return FreeCommandBuffers[BucketIndex].Pop(EAllowShrinking::No);
		}
	}

	MTL_SCOPED_AUTORELEASE_POOL;

	MTL::IndirectCommandBufferDescriptor* Desc = MTL::IndirectCommandBufferDescriptor::alloc()->init();
	Desc->setInheritBuffers(false);
	Desc->setInheritPipelineState(false);
	Desc->setCommandTypes(MTL::IndirectCommandTypeConcurrentDispatch);
	Desc->setMaxKernelBufferBindCount(MaxKernelBufferBindCount);

	const uint32 Capacity = MinBucketCommands << BucketIndex;
	MTL::IndirectCommandBuffer* CommandBuffer = Device.GetDevice()->newIndirectCommandBuffer(Desc, Capacity, MTL::ResourceStorageModePrivate | MTL::ResourceHazardTrackingModeUntracked);
	Desc->release();
	if (!CommandBuffer)
	{
		UE_LOGF(LogMetal, Warning, "Failed to create a shader bundle indirect command buffer for %u commands; the bundle uses the per-record loop.", Capacity);
		return nullptr;
	}
	CommandBuffer->setLabel(NS::String::string("ShaderBundleCS", NS::UTF8StringEncoding));

	// Committed at the next queue submit, which is no later than the submit of the command buffer that executes it.
	Device.GetCommandQueue(EMetalQueueType::Direct).AddResidencyDeferred(CommandBuffer);

	FScopeLock ScopeLock(&Lock);
	AllCommandBuffers.Add(CommandBuffer);
	return CommandBuffer;
}

void FMetalShaderBundleResources::ReleaseCommandBufferOnCompletion(MTL::IndirectCommandBuffer* CommandBuffer, TArray<FMetalShaderPipelinePtr>&& Pipelines, FMetalSyncPoint& CompletionSyncPoint)
{
	const uint32 BucketIndex = GetBucketIndex(CommandBuffer->size());

	// Shutdown() does not wait for completion callbacks; if it already ran, it released the buffer.
	CompletionSyncPoint.OnCompletionCallback([this, CommandBuffer, BucketIndex, Pipelines = MoveTemp(Pipelines)]()
	{
		FScopeLock ScopeLock(&Lock);
		if (!bShutdown)
		{
			FreeCommandBuffers[BucketIndex].Add(CommandBuffer);
		}
	});
}

void FMetalDevice::InitShaderBundleResources()
{
	check(ShaderBundleResources == nullptr);
	if (GMetalShaderBundleMode < 2 || !IsMetal4Device())
	{
		return;
	}

	FMetalShaderBundleResources* Resources = new FMetalShaderBundleResources(*this);
	if (Resources->Init())
	{
		ShaderBundleResources = Resources;
	}
	else
	{
		delete Resources;
		UE_LOGF(LogMetal, Warning, "Native shader bundle dispatch is unavailable; bundles use the per-record loop.");
	}
}

void FMetalDevice::ShutdownShaderBundleResources()
{
	if (ShaderBundleResources)
	{
		ShaderBundleResources->Shutdown();
	}
}

FMetalDevice* FMetalDevice::CreateDevice()
{
#if PLATFORM_VISIONOS && UE_USE_SWIFT_UI_MAIN
	// get the device from the compositor layer
	MTL::Device* Device = (__bridge MTL::Device*)cp_layer_renderer_get_device([IOSAppDelegate GetDelegate].SwiftLayer);
#elif PLATFORM_IOS
	MTL::Device* Device = [IOSAppDelegate GetDelegate].IOSView->MetalDevice;
#else
	MTL::Device* Device = MTL::CreateSystemDefaultDevice();
	if (!Device)
	{
		static const FText UnsupportedMetal = NSLOCTEXT("MetalRHI", "UnsupportedMetal", "The graphics card in this Mac doesn't support Metal graphics technology, which is required to run this application. The application will now exit.");
		UE_LOGF(LogMetal, Log, "%ls", *UnsupportedMetal.ToString());
		FMessageDialog::Open(EAppMsgType::Ok, UnsupportedMetal); 
		FPlatformMisc::RequestExit(true, TEXT("FMetalDynamicRHI::FMetalDynamicRHI.UnsupportedMetal"));
	}
	// Ensure the GPU support is at least a M1
	else if(!Device->supportsFamily(MTL::GPUFamilyApple7))
	{
		static const FText UnsupportedIntelMac = NSLOCTEXT("MetalRHI", "UnsupportedIntelMac", "Rendering support for Intel based Mac has been removed in this version of the engine.");
		UE_LOGF(LogMetal, Log, "%ls", *UnsupportedIntelMac.ToString());
		FMessageDialog::Open(EAppMsgType::Ok, UnsupportedIntelMac); 
		FPlatformMisc::RequestExit(true, TEXT("FMetalDynamicRHI::FMetalDynamicRHI.UnsupportedIntelMac"));
	}
#endif
	
	uint32 MetalDebug = GMetalRuntimeDebugLevel;
	const bool bOverridesMetalDebug = FParse::Value( FCommandLine::Get(), TEXT( "MetalRuntimeDebugLevel=" ), MetalDebug );
	if (bOverridesMetalDebug)
	{
		GMetalRuntimeDebugLevel = MetalDebug;
	}
	
	FMetalDevice* MetalDevice = new FMetalDevice(Device);
	
#if !UE_BUILD_SHIPPING
	bool bShaderValidationEnabled = FParse::Param(FCommandLine::Get(), TEXT("metalshadervalidation"));
	MetalDevice->bShaderValidationEnabled = bShaderValidationEnabled;
#endif

	return MetalDevice;
}

uint32 FMetalDevice::GetMinimumLinearTextureAlignment(MTL::PixelFormat Format)
{
	checkf((uint32)Format < MaxCachedPixelFormats, TEXT("MTL::PixelFormat %u exceeds the alignment cache; raise MaxCachedPixelFormats."), (uint32)Format);
	std::atomic<uint32>& Alignment = LinearTextureAlignment[(uint32)Format];

	uint32 Value = Alignment.load(std::memory_order_relaxed);
	if (Value == 0)
	{
		Value = Device->minimumLinearTextureAlignmentForPixelFormat(Format);
		Alignment.store(Value, std::memory_order_relaxed);
	}

	return Value;
}

uint32 FMetalDevice::GetMinimumLinearTextureAlignment(EPixelFormat Format)
{
	check(Format < PF_MAX);
	return GetMinimumLinearTextureAlignment((MTL::PixelFormat)GMetalBufferFormats[Format].LinearTextureFormat);
}

FMetalDevice::FMetalDevice(MTL::Device* MetalDevice)
	: Device(MetalDevice)
	, Heap(*this)
	, FrameCounter(0)
	, PSOManager(0)
	, FrameNumberRHIThread(0)
{
	Device->retain();
		
	EnumerateFeatureSupport();
	for(uint32_t Idx = 0; Idx < (uint32_t)EMetalQueueType::Count; ++Idx)
	{
		if (IsMetal4Device())
		{
			CommandQueues.Add(new FMetal4CommandQueue(*this));
		}
		else
		{
			CommandQueues.Add(new FMetal3CommandQueue(*this, GMetalCommandQueueSize));
		}
		check(CommandQueues[Idx]);
	}
		
	RuntimeDebuggingLevel = GMetalRuntimeDebugLevel;
	
	CaptureManager = new FMetalCaptureManager(MetalDevice, *CommandQueues[(uint32_t)EMetalQueueType::Direct]);

	FrameReadyEvent = NULL;
#if PLATFORM_IOS
	if( FPlatformRHIFramePacer::IsEnabled() )
	{
		FrameReadyEvent = FPlatformProcess::GetSynchEventFromPool();
		FPlatformRHIFramePacer::InitWithEvent( FrameReadyEvent );
		
		// A bit dirty - this allows the present frame pacing to match the CPU pacing by default unless you've overridden it with the CVar
		// In all likelihood the CVar is only useful for debugging.
		if (GMetalPresentFramePacing <= 0.0f)
		{
			FString FrameRateLockAsEnum;
			GConfig->GetString(TEXT("/Script/IOSRuntimeSettings.IOSRuntimeSettings"), TEXT("FrameRateLock"), FrameRateLockAsEnum, GEngineIni);
	
			uint32 FrameRateLock = 0;
			FParse::Value(*FrameRateLockAsEnum, TEXT("PUFRL_"), FrameRateLock);
			if (FrameRateLock > 0)
			{
				GMetalPresentFramePacing = (float)FrameRateLock;
			}
		}
	}
#endif

    const bool bIsVisionOS = PLATFORM_VISIONOS;
	if (bIsVisionOS || FParse::Param(FCommandLine::Get(), TEXT("MetalIntermediateBackBuffer")) || FParse::Param(FCommandLine::Get(), TEXT("MetalOffscreenOnly")))
	{
		GMetalSupportsIntermediateBackBuffer = 1;
	}
    
    // initialize uniform and transfer allocators
    UniformBufferAllocator = new FMetalTempAllocator(*this, GMetalDefaultUniformBufferAllocation, GMetalTargetUniformAllocationLimit, BufferOffsetAlignment);
	TransferBufferAllocator = new FMetalTempAllocator(*this, GMetalDefaultTransferAllocation, GMetalTargetTransferAllocatorLimit, BufferBackedLinearTextureOffsetAlignment);
	
	PSOManager = new FMetalPipelineStateCacheManager(*this);

	FrameSemaphore = dispatch_semaphore_create(FParse::Param(FCommandLine::Get(),TEXT("gpulockstep")) ? 1 : 3);

	// Build the cached fallback depth-stencil state used by FMetal4CommandEncoder::SetDepthStencilState
	if (IsMetal4Device())
	{
		MTL::DepthStencilDescriptor* DefaultDSSDesc = MTL::DepthStencilDescriptor::alloc()->init();
		DefaultDSSDesc->setDepthCompareFunction(MTL::CompareFunctionAlways);
		DefaultDSSDesc->setDepthWriteEnabled(false);
		DefaultDepthStencilState = Device->newDepthStencilState(DefaultDSSDesc);
		DefaultDSSDesc->release();
	}
}

FMetalDevice::~FMetalDevice()
{
	FRHICommandListImmediate& RHICmdList = FRHICommandListImmediate::Get();
	RHICmdList.SubmitAndBlockUntilGPUIdle();
	
	for(uint32_t Idx = 0; Idx < (uint32_t)EMetalQueueType::Count; ++Idx)
	{
		delete CommandQueues[Idx];
	}

	delete PSOManager;
    delete UniformBufferAllocator;
	delete CaptureManager;
	delete CounterSampler;
	delete TimestampPool;
	delete ArgumentTablePool;
	delete ShaderBundleResources;

    ShutdownPipelineCache();
    
#if METAL_RHI_RAYTRACING
	CleanUpRayTracing();
#endif
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
    delete BindlessDescriptorManager;
	delete StaticSamplers;
#endif

	if (DefaultDepthStencilState)
	{
		DefaultDepthStencilState->release();
		DefaultDepthStencilState = nullptr;
	}

	Device->release();
}

void FMetalDevice::PostInit()
{
	// Before any PSO compiles, so precached compute PSOs are harvested too.
	InitializeMetalPipelineCache(*this);

	// Created here rather than the ctor so the table sizing sees the resolved bindless config.
	if (IsMetal4Device())
	{
		ArgumentTablePool = new FMetal4ArgumentTablePool(*this);
	}

	Heap.Init(GetCommandQueue(EMetalQueueType::Direct));

#if METAL_RHI_RAYTRACING
	InitializeRayTracing();
#endif
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	BindlessDescriptorManager = new FMetalBindlessDescriptorManager(*this);
	StaticSamplers = new FMetalStaticSamplers(*this);
#endif
	
	CounterSampler = new FMetalCounterSampler(this, 4096);
#if WITH_RHI_BREADCRUMBS
	if (bIsMetal4Device)
	{
		TimestampPool = new FMetal4TimestampPool(*this);
	}
#endif
}

void FMetalDevice::EnumerateFeatureSupport()
{
	FString DeviceName(Device->name()->cString(NS::UTF8StringEncoding));

	if(Device->supportsFamily(MTL::GPUFamilyApple3))
	{
		Features |= EMetalFeaturesCountingQueries | EMetalFeaturesBaseVertexInstance | EMetalFeaturesIndirectBuffer;
	}
	
#if PLATFORM_MAC // on iOS we use emulate_cube_array with SPIRV
	if( Device->supportsFamily(MTL::GPUFamilyApple4))
	{
		Features |= EMetalFeaturesCubemapArrays;
	}
#endif // PLATFORM_MAC
	
	if(Device->supportsFamily(MTL::GPUFamilyApple5))
	{
		Features |= EMetalFeaturesLayeredRendering;
	}
	
	// Check the device supports RT, currently M3+ due to issue with Metal 4 accessing unrecognized selector for motion interpolation
	if(Device->supportsRaytracing() && Device->supportsFamily(MTL::GPUFamilyApple9))
	{
		Features |= EMetalFeaturesRayTracing;
	}
	
#if PLATFORM_IOS
	Features |= EMetalFeaturesPrivateBufferSubAllocation;
	Features |= EMetalFeaturesBufferSubAllocation;
	
	if(Device->supportsFamily(MTL::GPUFamilyApple4))
	{
		Features |= EMetalFeaturesTileShaders;
	}
					
#if !PLATFORM_TVOS
	Features |= EMetalFeaturesPresentMinDuration;	
#endif

	// Turning the below option on will allocate more buffer memory which isn't generally desirable on iOS
	// Features |= EMetalFeaturesEfficientBufferBlits;

#else // Assume that Mac & other platforms all support these from the start. They can diverge later.

	// Using Private Memory & BlitEncoders for Vertex & Index data should be *much* faster.
	Features |= EMetalFeaturesEfficientBufferBlits;
	Features |= EMetalFeaturesBufferSubAllocation;
#endif
	
#if !UE_BUILD_SHIPPING
	Class MTLDebugDevice = NSClassFromString(@"MTLDebugDevice");
	id<MTLDevice> ObjCDevice = (__bridge id<MTLDevice>)Device;
	if ([ObjCDevice isKindOfClass:MTLDebugDevice])
	{
		Features |= EMetalFeaturesValidation;
	}
#endif
	
#if WITH_PROFILEGPU
	// Counter Sampling Features
	if(Device->supportsCounterSampling(MTL::CounterSamplingPointAtStageBoundary))
	{
		Features |= EMetalFeaturesStageCounterSampling;
	}

	if(Device->supportsCounterSampling(MTL::CounterSamplingPointAtDrawBoundary) &&
	   Device->supportsCounterSampling(MTL::CounterSamplingPointAtDispatchBoundary) &&
	   Device->supportsCounterSampling(MTL::CounterSamplingPointAtBlitBoundary))
	{
		Features |= EMetalFeaturesBoundaryCounterSampling;
	}
#endif

	bIsMetal4Device = false;
	
	if (@available(macOS 26.0, iOS 26.0, tvOS 26.0,  *))
	{
		if (Device->supportsFamily(MTL::GPUFamilyApple7))
		{
			bIsMetal4Device = true;
			UE_LOGF(LogMetal, Display, "Metal 4 compatible detected: %ls", *DeviceName);
		}
	}

	bool bForceMetal3RHI = GMetalForceMetal3 == 1 || FParse::Param(FCommandLine::Get(),TEXT("metal3rhi"));
	bool bForceMetal4RHI = FParse::Param(FCommandLine::Get(),TEXT("metal4rhi"));
	
	bool bCreateMetal4Device = (GMetalEnableMetal4 || bForceMetal4RHI) && !bForceMetal3RHI;
	
	if (bIsMetal4Device && !bCreateMetal4Device)
	{
		UE_LOGF(LogMetal, Display, "Metal 4 disabled, using Metal 3");
		bIsMetal4Device = false;
	}

	// Ray tracing is Metal 4 only
	if (!bIsMetal4Device && (Features & EMetalFeaturesRayTracing))
	{
		UE_LOGF(LogMetal, Display, "Ray tracing disabled: requires Metal 4");
		Features &= ~uint64(EMetalFeaturesRayTracing);
	}

	bSupportsReservedResources = false;
	if (IsMetal4Device() && GMetalReservedResources != 0)
	{
		// Placement sparse resources need OS 26.4 and an Apple8 or later GPU; M1 (Apple7) doesn't support them.
		if (@available(macOS 26.4, iOS 26.4, tvOS 26.4, visionOS 26.4, *))
		{
			bSupportsReservedResources = Device->supportsFamily(MTL::GPUFamilyApple8);
		}

		UE_LOGF(LogMetal, Display, "Metal reserved resources: %s (maxBufferLength %llu bytes)", bSupportsReservedResources ? "supported" : "not supported by this device", uint64(Device->maxBufferLength()));
	}

	if (IsMetal4Device())
	{
		Compiler = MakeUnique<FMetal4Compiler>(*this);
	}
	else
	{
		Compiler = MakeUnique<FMetal3Compiler>(*this);
	}

	// Heap support: required for Metal 4 — heap-backed allocation is the only path
	// whose resources are added to the queue's MTL::ResidencySet
	if (IsMetal4Device() || PLATFORM_MAC || (!GForceNoMetalHeap && FParse::Param(FCommandLine::Get(), TEXT("metalheap"))))
	{
		Features |= EMetalFeaturesHeaps;
	}
}

void FMetalDevice::EndDrawingViewport(const FRHIPresentArgsWithStats& InPresentArgs)
{
	// We may be limiting our framerate to the display link
	if( FrameReadyEvent != nullptr  )
	{
		bool bIgnoreThreadIdleStats = !(IsInRHIThread() && IsRunningRHIInDedicatedThread()); // Only the dedicated RHI thread has no outer idle scope here; other threads/modes keep the previous behaviour
		FrameReadyEvent->Wait(MAX_uint32, bIgnoreThreadIdleStats);
	}
	
	if(InPresentArgs.bPresent)
	{
		CaptureManager->PresentFrame(FrameCounter++);
	}
}

void FMetalDevice::DrainHeap()
{
	Heap.Compact(false);
}

void FMetalDevice::GarbageCollect()
{
	DrainHeap();
	
	TransferBufferAllocator->Cleanup();
	UniformBufferAllocator->Cleanup();

	MetalLLM::UpdateHeapStats();
}

MTLTexturePtr FMetalDevice::CreateTexture(FMetalSurface* Surface, MTL::TextureDescriptor* Descriptor)
{
	MTLTexturePtr Tex = Heap.CreateTexture(Descriptor, Surface);
	if (GMetalResourcePurgeOnDelete && !Tex->heap())
	{
		Tex->setPurgeableState(MTL::PurgeableStateNonVolatile);
	}
	
	return Tex;
}

FMetalCommandQueueBase& FMetalDevice::GetReservedResourceResidencyQueue()
{
	return GetCommandQueue(EMetalQueueType::Direct);
}

uint32 FMetalDevice::GetMaxTilesPerReservedBackingHeap() const
{
	const uint64 MaxHeapSizeInBytes = uint64(FMath::Clamp(GMetalReservedResourceHeapSizeMB, 1, 4096)) * 1024 * 1024;
	return uint32(FMath::Max<uint64>(MaxHeapSizeInBytes / GRHIGlobals.ReservedResources.TileSizeInBytes, 1));
}

NS::SharedPtr<MTL::Heap> FMetalDevice::CreateReservedBackingHeap(uint32 NumTiles)
{
	const uint64 HeapSizeInBytes = uint64(NumTiles) * GRHIGlobals.ReservedResources.TileSizeInBytes;

	NS::SharedPtr<MTL::HeapDescriptor> HeapDesc = NS::TransferPtr(MTL::HeapDescriptor::alloc()->init());
	check(HeapDesc);

	HeapDesc->setType(MTL::HeapTypePlacement);
	HeapDesc->setStorageMode(MTL::StorageModePrivate);
	HeapDesc->setCpuCacheMode(MTL::CPUCacheModeDefaultCache);
	HeapDesc->setHazardTrackingMode(MTL::HazardTrackingModeUntracked);
	HeapDesc->setMaxCompatiblePlacementSparsePageSize(MTL::SparsePageSize64);
	HeapDesc->setSize(HeapSizeInBytes);

	NS::SharedPtr<MTL::Heap> ReservedHeap = NS::TransferPtr(GetDevice()->newHeap(HeapDesc.get()));
	METAL_FATAL_ASSERT(ReservedHeap, "Failed to create a %llu byte reserved resource backing heap.", HeapSizeInBytes);

#if STATS || ENABLE_LOW_LEVEL_MEM_TRACKER
	MetalLLM::LogAllocHeap(ReservedHeap.get());
#endif

	GetReservedResourceResidencyQueue().AddResidencyDeferred(ReservedHeap.get());

	return ReservedHeap;
}

TUniquePtr<FMetalReservedBufferData> FMetalDevice::CreateReservedBuffer(uint64 VirtualSizeInBytes)
{
	check(SupportsReservedResources());
	check(VirtualSizeInBytes > 0 && VirtualSizeInBytes % GRHIGlobals.ReservedResources.TileSizeInBytes == 0);

	const MTL::ResourceOptions Options = MetalResourceOptionsForClass(EMetalMemoryClass::DeviceOnly, IsMetal4Device());
	NS::SharedPtr<MTL::Buffer> SparseBuffer = NS::TransferPtr(GetDevice()->newBuffer(VirtualSizeInBytes, Options, MTL::SparsePageSize64));
	if (!SparseBuffer)
	{
		return nullptr;
	}

	GetReservedResourceResidencyQueue().AddResidencyDeferred((MTL::Allocation*)SparseBuffer.get());

	TUniquePtr<FMetalReservedBufferData> ReservedData = MakeUnique<FMetalReservedBufferData>();
	ReservedData->SparseBuffer = MoveTemp(SparseBuffer);
	ReservedData->VirtualSizeInBytes = VirtualSizeInBytes;
	return ReservedData;
}

void FMetalDevice::ReleaseReservedBuffer(TUniquePtr<FMetalReservedBufferData> ReservedData)
{
	check(ReservedData);

	const uint32 NumCommittedTiles = ReservedData->NumCommittedTiles.load(std::memory_order_relaxed);
	if (NumCommittedTiles > 0)
	{
		UE::RHICore::UpdateReservedResourceStatsOnCommit(int64(NumCommittedTiles) * GRHIGlobals.ReservedResources.TileSizeInBytes, true /* bBuffer */, false /* bCommitting */);
	}

	auto RemoveResidency = [](FMetalDevice& InDevice, const FMetalReservedBufferData& InReservedData)
	{
		FMetalCommandQueueBase& Queue = InDevice.GetReservedResourceResidencyQueue();
		Queue.RemoveResidencyDeferred((MTL::Allocation*)InReservedData.SparseBuffer.get());
		for (const FMetalReservedBufferData::FBackingHeap& BackingHeap : InReservedData.BackingHeaps)
		{
			Queue.RemoveResidencyDeferred(BackingHeap.Heap.get());
		}
		// Each commit that unmapped a heap held a reference to the buffer until it retired.
		for (const FMetalReservedBufferData::FPendingReleaseHeap& PendingHeap : InReservedData.PendingReleaseHeaps)
		{
			Queue.RemoveResidencyDeferred(PendingHeap.Heap.get());
		}
	};

	// The deferred-delete queue is no longer drained during shutdown, after the GPU has idled.
	if (!GIsMetalInitialized || !GDynamicRHI)
	{
		RemoveResidency(*this, *ReservedData);
		return;
	}

	// Residency removal can evict before deallocation, so it must wait for the GPU like the release itself.
	FMetalDynamicRHI::Get().DeferredDelete([DevicePtr = this, Retained = MoveTemp(ReservedData), RemoveResidency]()
	{
		RemoveResidency(*DevicePtr, *Retained);
	});
}

MTLTexturePtr FMetalDevice::CreateReservedTexture(MTL::TextureDescriptor* Descriptor)
{
	LLM_SCOPE_METAL(ELLMTagMetal::Textures);
	LLM_PLATFORM_SCOPE_METAL(ELLMTagMetal::Textures);

	check(SupportsReservedResources());
	check(Descriptor->storageMode() == MTL::StorageModePrivate && Descriptor->placementSparsePageSize() == MTL::SparsePageSize64);

	MTLTexturePtr Texture = NS::TransferPtr(GetDevice()->newTexture(Descriptor));
	if (!Texture)
	{
		return nullptr;
	}
	check(Texture->isSparse());

	// allocatedSize() is only the page table, so that is all LLM sees.
#if STATS || ENABLE_LOW_LEVEL_MEM_TRACKER
	MetalLLM::LogAllocTexture(Texture.get());
#endif

	GetReservedResourceResidencyQueue().AddResidencyDeferred((MTL::Allocation*)Texture.get());

	return Texture;
}

void FMetalDevice::ReleaseReservedTexture(MTLTexturePtr Texture)
{
#if STATS || ENABLE_LOW_LEVEL_MEM_TRACKER
	MetalLLM::LogFreeTexture(Texture.get());
#endif

	// The deferred-delete queue is no longer drained during shutdown, after the GPU has idled.
	if (!GIsMetalInitialized || !GDynamicRHI)
	{
		GetReservedResourceResidencyQueue().RemoveResidencyDeferred((MTL::Allocation*)Texture.get());
		return;
	}

	// Residency removal can evict before deallocation, so it must wait for the GPU like the delete itself.
	FMetalDynamicRHI::Get().DeferredDelete([DevicePtr = this, Retained = MoveTemp(Texture)]()
	{
		DevicePtr->GetReservedResourceResidencyQueue().RemoveResidencyDeferred((MTL::Allocation*)Retained.get());
	});
}

FMetalBufferPtr FMetalDevice::CreatePooledBuffer(FMetalPooledBufferArgs const& Args)
{
	NS::UInteger CpuResourceOption = ((NS::UInteger)Args.CpuCacheMode) << MTL::ResourceCpuCacheModeShift;
	
	uint32 RequestedBufferOffsetAlignment = BufferOffsetAlignment;
	
	if(EnumHasAnyFlags(Args.Flags, BUF_UnorderedAccess | BUF_ShaderResource))
	{
		// Buffer backed linear textures have specific align requirements
		// We don't know upfront the pixel format that may be requested for an SRV so we can't use minimumLinearTextureAlignmentForPixelFormat:
		RequestedBufferOffsetAlignment = BufferBackedLinearTextureOffsetAlignment;
	}
	
	MTL::ResourceOptions HazardTrackingMode = MTL::ResourceHazardTrackingModeUntracked;
	static bool bSupportsHeaps = SupportsFeature(EMetalFeaturesHeaps);
	if(bSupportsHeaps)
	{
		HazardTrackingMode = bIsMetal4Device ? 
								MTL::ResourceHazardTrackingModeUntracked :
								MTL::ResourceHazardTrackingModeTracked;
	}
	
    FMetalBufferPtr Buffer = Heap.CreateBuffer(Args.Size, RequestedBufferOffsetAlignment, Args.Flags, FMetalCommandQueueBase::GetCompatibleResourceOptions((MTL::ResourceOptions)(CpuResourceOption | HazardTrackingMode | ((NS::UInteger)Args.Storage << MTL::ResourceStorageModeShift))), false, Args.Owner);
	
    check(Buffer);

    MTL::Buffer* MTLBuffer = Buffer->GetMTLBuffer();
	if (GMetalResourcePurgeOnDelete && !MTLBuffer->heap())
	{
        MTLBuffer->setPurgeableState(MTL::PurgeableStateNonVolatile);
	}
	
	return Buffer;
}

MTLEventPtr FMetalDevice::CreateEvent()
{
	MTLEventPtr Event = NS::TransferPtr(Device->newEvent());
	return Event;
}

MTLSharedEventPtr FMetalDevice::CreateSharedEvent()
{
	MTLSharedEventPtr Event = NS::TransferPtr(Device->newSharedEvent());
	return Event;
}

#if METAL_DEBUG_OPTIONS
void FMetalDevice::AddActiveBuffer(MTL::Buffer* Buffer, const NS::Range& Range)
{
    if(GetRuntimeDebuggingLevel() >= EMetalDebugLevelValidation)
    {
        FScopeLock Lock(&ActiveBuffersMutex);
        
        NS::Range DestRange = NS::Range::Make(Range.location, Range.length);
        TArray<NS::Range>* Ranges = ActiveBuffers.Find(Buffer);
        if (!Ranges)
        {
            ActiveBuffers.Add(Buffer, TArray<NS::Range>());
            Ranges = ActiveBuffers.Find(Buffer);
        }
        Ranges->Add(DestRange);
    }
}

static bool operator==(NSRange const& A, NSRange const& B)
{
    return NSEqualRanges(A, B);
}

void FMetalDevice::RemoveActiveBuffer(MTL::Buffer* Buffer, const NS::Range& Range)
{
    if(GetRuntimeDebuggingLevel() >= EMetalDebugLevelValidation)
    {
        FScopeLock Lock(&ActiveBuffersMutex);
        
        TArray<NS::Range>& Ranges = ActiveBuffers.FindChecked(Buffer);
        int32 i = Ranges.RemoveSingle(Range);
        check(i > 0);
    }
}

bool FMetalDevice::ValidateIsInactiveBuffer(MTL::Buffer* Buffer, const NS::Range& DestRange)
{
    if(GetRuntimeDebuggingLevel() >= EMetalDebugLevelValidation)
    {
        FScopeLock Lock(&ActiveBuffersMutex);
        
        TArray<NS::Range>* Ranges = ActiveBuffers.Find(Buffer);
        if (Ranges)
        {
            for (NS::Range Range : *Ranges)
            {
                if(DestRange.location < Range.location + Range.length ||
                   Range.location < DestRange.location + DestRange.length)
                {
                    continue;
                }
                
                UE_LOGF(LogMetal, Error, "ValidateIsInactiveBuffer failed on overlapping ranges ({%d, %d} vs {%d, %d}) of buffer %p.", (uint32)Range.location, (uint32)Range.length, (uint32)DestRange.location, (uint32)DestRange.length, Buffer);
                return false;
            }
        }
    }
    return true;
}
#endif
