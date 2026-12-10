// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalDevice.h: Metal RHI device definitions.
=============================================================================*/

#pragma once

#include "MetalViewport.h"
#include "MetalCommandQueue.h"
#include "MetalBuffer.h"
#include "MetalCaptureManager.h"
#include "MetalTempAllocator.h"
#include "MetalStateCache.h"
#include "MetalCounterSampler.h"
#include "Metal4TimestampPool.h"

#include <atomic>
#include "MetalCompiler.h"

#if PLATFORM_IOS
#include "IOS/IOSView.h"
#endif
#include "Containers/LockFreeList.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"

class FMetalShaderBundleResources;
class FMetalSyncPoint;

// Defines a unique command queue type within a Metal Device (owner by the command list managers).
// Currently only implements direct
enum class EMetalQueueType
{
	Direct = 0,
	Count,
};

/**
 * Enumeration of features which are present only on some OS/device combinations.
 * These have to be checked at runtime as well as compile time to ensure backward compatibility.
 */
typedef NS_OPTIONS(uint32, EMetalFeatures)
{
	/** Supports NSUInteger counting visibility queries */
	EMetalFeaturesCountingQueries = 1 << 1,
	/** Supports base vertex/instance for draw calls */
	EMetalFeaturesBaseVertexInstance = 1 << 2,
	/** Supports indirect buffers for draw calls */
	EMetalFeaturesIndirectBuffer = 1 << 3,
	/** Supports layered rendering */
	EMetalFeaturesLayeredRendering = 1 << 4,
	/** Supports framework-level validation */
	EMetalFeaturesValidation = 1 << 5,
	/** Supports the explicit MTLHeap APIs */
	EMetalFeaturesHeaps = 1 << 6,
	/** Supports the use of cubemap arrays */
	EMetalFeaturesCubemapArrays = 1 << 10,
	/** Supports the specification of multiple viewports and scissor rects */
	EMetalFeaturesMultipleViewports = 1 << 11,
	/** Supports minimum on-glass duration for drawables */
	EMetalFeaturesPresentMinDuration = 1 << 12,
	/** Supports efficient buffer-blits */
	EMetalFeaturesEfficientBufferBlits = 1 << 13,
	/** Supports any kind of buffer sub-allocation */
	EMetalFeaturesBufferSubAllocation = 1 << 14,
	/** Supports private buffer sub-allocation */
	EMetalFeaturesPrivateBufferSubAllocation = 1 << 15,
	/** Supports tile shaders */
	EMetalFeaturesTileShaders = 1 << 16,
	/** Supports counter sampling on encoder stages */
	EMetalFeaturesStageCounterSampling = 1 << 17,
	/** Supports counter sampling on the stage boundary */
	EMetalFeaturesBoundaryCounterSampling = 1 << 18,
	/** Whether the device supports ray tracing */
	EMetalFeaturesRayTracing = 1 << 19,
};

/**
 * EMetalDebugLevel: Level of Metal debug features to be enabled.
 */
enum EMetalDebugLevel
{
	EMetalDebugLevelOff,
	EMetalDebugLevelFastValidation,
	EMetalDebugLevelResetOnBind,
	EMetalDebugLevelConditionalSubmit,
	EMetalDebugLevelValidation,
	EMetalDebugLevelWaitForComplete,
};

/**
 * EMetalShaderValidationType: Type of Metal Shader Validation to perform
 */
enum class EMetalShaderValidationType
{
	All,
	ComputeOnly,
	RenderPipelineOnly,
	ShaderName,
};

class FMetal4ArgumentTablePool;
class FMetalBindlessDescriptorManager;
class FMetalStaticSamplers;
class FMetalRayTracingPipelineCache;
struct FMetalReservedBufferData;

class FMetalDevice
{
public:
	static FMetalDevice* CreateDevice();
	virtual ~FMetalDevice();
	
	void PostInit();
	
	void EnumerateFeatureSupport();
	inline bool SupportsFeature(EMetalFeatures InFeature) { return ((Features & InFeature) != 0); }
	
	inline FMetalResourceHeap& GetResourceHeap(void) { return Heap; }
	
	void EndDrawingViewport(const FRHIPresentArgsWithStats& InPresentArgs);
	
	MTLTexturePtr CreateTexture(FMetalSurface* Surface, MTL::TextureDescriptor* Descriptor);

	/**
	 * Creates the placement sparse MTLBuffer behind a reserved buffer, with no tiles mapped, and makes it resident.
	 * VirtualSizeInBytes must be a whole number of 64 KB tiles. Returns nullptr if Metal fails to create the buffer.
	 */
	TUniquePtr<FMetalReservedBufferData> CreateReservedBuffer(uint64 VirtualSizeInBytes);

	/** Releases a reserved buffer's sparse buffer and backing heaps once the GPU is done with them, and updates the stats.
	 *  Call from the owning buffer's destructor, not from the submission thread. */
	void ReleaseReservedBuffer(TUniquePtr<FMetalReservedBufferData> ReservedData);

	/**
	 * Creates an uncommitted (placement sparse, private, 64 KB page) texture and makes it resident. Not through
	 * FMetalResourceHeap, whose allocations are all backed. Returns nullptr if Metal fails to create the texture.
	 */
	MTLTexturePtr CreateReservedTexture(MTL::TextureDescriptor* Descriptor);

	/**
	 * Releases a texture from CreateReservedTexture once the GPU is done with it. It must not go through
	 * DeferredDelete(MTLTexturePtr): FMetalResourceHeap::ReleaseTexture would recycle it into the texture pools.
	 */
	void ReleaseReservedTexture(MTLTexturePtr Texture);

	/** Every residency change for reserved resources goes through this one queue, so an add and its remove are never split. */
	FMetalCommandQueueBase& GetReservedResourceResidencyQueue();

	/** Tile capacity of the largest backing heap a reserved buffer commit creates (rhi.Metal.ReservedResources.HeapSizeMB). */
	uint32 GetMaxTilesPerReservedBackingHeap() const;

	/** Creates a placement heap of NumTiles 64 KB tiles for reserved resources and makes it resident. */
	NS::SharedPtr<MTL::Heap> CreateReservedBackingHeap(uint32 NumTiles);

	FMetalBufferPtr CreatePooledBuffer(FMetalPooledBufferArgs const& Args);
	MTLEventPtr CreateEvent();
	MTLSharedEventPtr CreateSharedEvent();
	
	void DrainHeap();
	void GarbageCollect();
	
	FMetalTempAllocator* GetTransferAllocator()
	{
		return TransferBufferAllocator;
	}
    
    FMetalTempAllocator* GetUniformAllocator()
    {
        return UniformBufferAllocator;
    }
    
    uint32 GetFrameNumberRHIThread()
    {
        return FrameNumberRHIThread;
    }
	
	FMetalCommandQueueBase& GetCommandQueue(EMetalQueueType QueueType)
	{
		check(QueueType < EMetalQueueType::Count);
		return *CommandQueues[(uint32_t)QueueType];
	}
	
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
    FMetalBindlessDescriptorManager* GetBindlessDescriptorManager()
    {
        return BindlessDescriptorManager;
    }
	
	FMetalStaticSamplers* GetStaticSamplers()
	{
		return StaticSamplers;
	}
#endif
	
#if METAL_DEBUG_OPTIONS
    void AddActiveBuffer(MTL::Buffer* Buffer, const NS::Range& Range);
    void RemoveActiveBuffer(MTL::Buffer* Buffer, const NS::Range& Range);
	bool ValidateIsInactiveBuffer(MTL::Buffer* Buffer, const NS::Range& Range);
#endif
	
	MTL::Device* GetDevice()
	{
		return Device;
	}

	/** Minimum linear texture alignment. A device constant, so the driver is only asked once per format. */
	uint32 GetMinimumLinearTextureAlignment(MTL::PixelFormat Format);
	uint32 GetMinimumLinearTextureAlignment(EPixelFormat Format);

	inline int32 GetRuntimeDebuggingLevel(void) const
	{
		return RuntimeDebuggingLevel;
	}
	
	void IncrementFrameRHIThread()
	{
		FrameNumberRHIThread++;
	}
	
	dispatch_semaphore_t& GetFrameSemaphore()
	{
		return FrameSemaphore;
	}
	
	FMetalCounterSampler* GetCounterSampler()
	{
		return CounterSampler;
	}

	// Null on Metal 3 devices.
	FMetal4TimestampPool* GetTimestampPool()
	{
		return TimestampPool;
	}

	bool IsShaderValidationEnabled()
	{
		return bShaderValidationEnabled;
	}

	FORCEINLINE FMetal4ArgumentTablePool* GetArgumentTablePool()
	{
		return ArgumentTablePool;
	}

	/** Null when native shader bundle dispatch is unavailable (r.Metal.ShaderBundles below 2, Metal 3, or no encode kernel). */
	FMetalShaderBundleResources* GetShaderBundleResources() const
	{
		return ShaderBundleResources;
	}

	/** Called at RHI init once r.Metal.ShaderBundles and bindless are resolved, before any context dispatches a bundle. */
	void InitShaderBundleResources();

	/** Called at RHI shutdown once the GPU is idle and the submission pipe is shut down. */
	void ShutdownShaderBundleResources();
	
	FORCEINLINE void ForceHeapSupport()
	{
		Features |= EMetalFeaturesHeaps;
	}

	// True if this device supports Metal 4 APIs.
	FORCEINLINE bool IsMetal4Device() const
	{
		return bIsMetal4Device;
	}

	/** True on a Metal 4 device with placement sparse support when rhi.Metal.ReservedResources is enabled.
	 *  FMetalDynamicRHI copies it to GRHIGlobals.ReservedResources.Supported. */
	/** A reserved texture without ImmediateCommit on a supporting device: placement sparse and never backed. */
	bool IsUncommittedReservedTexture(const FRHITextureDesc& Desc) const;

	/** A reserved texture that is fully backed: ImmediateCommit, or the device doesn't support reserved resources. */
	bool IsCommittedReservedTexture(const FRHITextureDesc& Desc) const;

	FORCEINLINE bool SupportsReservedResources() const
	{
		return bSupportsReservedResources;
	}

	/** Turns reserved resources off before any are created, when the final shader platform can't use them. */
	void DisableReservedResources()
	{
		bSupportsReservedResources = false;
	}

	/**
	 * Returns a cached "always-pass, no depth-write, no stencil" depth-stencil state object.
	 * Metal 4 devices use this as the fallback bound on render encoders when the engine passes
	 * a nullptr DSS
	 */
	FORCEINLINE MTL::DepthStencilState* GetDefaultDepthStencilState() const
	{
		return DefaultDepthStencilState;
	}

	/**
	 * Returns the compiler appropriate for this device (Metal 3 or Metal 4).
	 * The returned compiler lifetime is managed by FMetalDevice.
	 */
	IMetalCompiler* GetCompiler()
	{
		return Compiler.Get();
	}

private:
	FMetalDevice(MTL::Device* MetalDevices);
	
	void FlushFreeList(bool const bFlushFences = true);
	
private:
	MTL::Device* Device;

	// Indexed by MTL::PixelFormat, whose values reach the 500s. Zero means not yet resolved.
	static constexpr uint32 MaxCachedPixelFormats = 1024;
	std::atomic<uint32> LinearTextureAlignment[MaxCachedPixelFormats] = {};

	TArray<FMetalCommandQueueBase*, TInlineAllocator<(uint32)EMetalQueueType::Count>> CommandQueues;
	
	/** A semaphore used to ensure that wait for previous frames to complete if more are in flight than we permit */
	dispatch_semaphore_t FrameSemaphore;
	
	// Argument Table Pool used for Metal 4
	FMetal4ArgumentTablePool* ArgumentTablePool = nullptr;
	
	/** Dynamic memory heap */
	FMetalResourceHeap Heap;
	
	/** GPU Frame Capture Manager */
	FMetalCaptureManager* CaptureManager;
	
    FMetalTempAllocator* UniformBufferAllocator;
	FMetalTempAllocator* TransferBufferAllocator;
	
#if METAL_DEBUG_OPTIONS
    FCriticalSection ActiveBuffersMutex;

    /** These are the active buffers that cannot be CPU modified */
    TMap<MTL::Buffer*, TArray<NS::Range>> ActiveBuffers;
#endif
	
	/** Critical section for FreeList */
	FCriticalSection FreeListMutex;
	
	/** Event for coordinating pausing of render thread to keep inline with the ios display link. */
	FEvent* FrameReadyEvent;
	
	/** Internal frame counter, used to ensure that we only drain the buffer pool one after each frame within RHIEndFrame. */
	uint32 FrameCounter = 0;
	
	/** Bitfield of supported Metal features with varying availability depending on OS/device */
	uint64 Features = 0;
	
	/** PSO cache manager */
	FMetalPipelineStateCacheManager* PSOManager;

    /** Thread index owned by the RHI Thread. Monotonically increases every call to EndFrame() */
    uint32 FrameNumberRHIThread = 0;

	int32 RuntimeDebuggingLevel = 0;
	
	FMetalCounterSampler* CounterSampler = nullptr;

	FMetal4TimestampPool* TimestampPool = nullptr;

	FMetalShaderBundleResources* ShaderBundleResources = nullptr;

	bool bShaderValidationEnabled = false;

	/** Whether this device supports Metal 4 APIs (macOS 26+ / iOS 26+ on M1/A14+) */
	bool bIsMetal4Device = false;

	/** See SupportsReservedResources(). Resolved once in EnumerateFeatureSupport. */
	bool bSupportsReservedResources = false;

	/** Cached "always-pass, no-write" DSS used as fallback for MTL4 SetDepthStencilState(null). */
	MTL::DepthStencilState* DefaultDepthStencilState = nullptr;

	/** Compiler abstraction - either FMetal3Compiler or FMetal4Compiler */
	TUniquePtr<IMetalCompiler> Compiler;

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
    /** Bindless Descriptor Heaps manager. */
    FMetalBindlessDescriptorManager* BindlessDescriptorManager;
	FMetalStaticSamplers* StaticSamplers;
#endif

#if METAL_RHI_RAYTRACING
	FMetalRayTracingPipelineCache* RayTracingPipelineCache;

	void InitializeRayTracing();
	void CleanUpRayTracing();

public:
	inline FMetalRayTracingPipelineCache* GetRayTracingPipelineCache() const { return RayTracingPipelineCache; }
	
	// Dummy Index buffer used when creating descriptors
	FMetalBufferPtr DummyIndexBuffer;
#endif // METAL_RHI_RAYTRACING
};

class FMetal4ArgumentTablePool
{
public:
	FMetal4ArgumentTablePool(FMetalDevice& InDevice);
	~FMetal4ArgumentTablePool();
	
	MTL4ArgumentTablePtr AllocateArgumentTable();
	void FreeArgumentTable(MTL4ArgumentTablePtr ArgumentTable);
	
private:
	FMetalDevice& Device;
	NS::SharedPtr<MTL4::ArgumentTableDescriptor> ArgumentTableDesc;
	
	FCriticalSection PoolLock;

	/** Free argument tables available for reuse */
	TQueue< MTL4ArgumentTablePtr> FreeArgumentTables;
};

/**
 * One record of a native compute bundle dispatch, written by the CPU and read by the encode kernel.
 * Layout must match FBundleEntry in the kernel source (MetalDevice.cpp).
 */
struct FMetalShaderBundleComputeEntry
{
	/** GPU address of the record's top-level argument buffer (MSC root CBV table). */
	uint64 TopLevelArgumentBuffer = 0;
	uint32 PipelineIndex = 0;
	uint32 RecordIndex = 0;
	uint32 ThreadsPerThreadgroupX = 1;
	uint32 ThreadsPerThreadgroupY = 1;
	uint32 ThreadsPerThreadgroupZ = 1;
	uint32 Padding = 0;
};
static_assert(sizeof(FMetalShaderBundleComputeEntry) == 32, "Must match the encode kernel's FBundleEntry");

/** Parameters of one encode kernel dispatch. Layout must match FBundleEncodeParams in the kernel source. */
struct FMetalShaderBundleEncodeParams
{
	MTL::ResourceID CommandBuffer = {};
	uint64 Entries = 0;
	uint64 Pipelines = 0;
	/** The execution range that the kernel's command count is appended to. */
	uint64 ExecutionRange = 0;
	uint64 RecordArgBuffer = 0;
	uint64 ResourceHeap = 0;
	uint64 SamplerHeap = 0;
	uint32 NumEntries = 0;
	uint32 ArgOffset = 0;
	uint32 ArgStride = 0;
	uint32 Padding = 0;
};
static_assert(sizeof(FMetalShaderBundleEncodeParams) == 72, "Must match the encode kernel's FBundleEncodeParams");

/**
 * Device-wide state for native compute bundle dispatch (r.Metal.ShaderBundles=2): the MSL encode kernel, compiled from
 * source, a pool of indirect command buffers, and the background builds of indirect command buffer pipeline variants.
 */
class FMetalShaderBundleResources
{
public:
	static constexpr uint32 EncodeThreadgroupSize = 64;
	static constexpr uint32 MaxKernelBufferBindCount = 3;

	explicit FMetalShaderBundleResources(FMetalDevice& InDevice);
	~FMetalShaderBundleResources();

	/** Builds the encode kernel. Returns false when native dispatch is unavailable. */
	bool Init();

	/** Waits for pipeline variant builds and refuses new ones, then releases the pool and the kernel. */
	void Shutdown();

	/** Runs an indirect command buffer pipeline variant build on a background task that Shutdown() waits for. Ignored after Shutdown(). */
	void LaunchPipelineVariantBuild(TUniqueFunction<void()>&& Build);

	MTL::ComputePipelineState* GetEncodePipeline() const
	{
		return EncodePipeline.get();
	}

	/** The most commands a pooled indirect command buffer holds; larger bundles must take the per-record loop. */
	static constexpr uint32 GetMaxCommands()
	{
		return MinBucketCommands << (NumBuckets - 1);
	}

	/** Returns a dispatch indirect command buffer holding at least NumCommands commands (at most GetMaxCommands()), or nullptr if a new one cannot be created. */
	MTL::IndirectCommandBuffer* AcquireCommandBuffer(uint32 NumCommands);

	/**
	 * Returns the buffer to the pool once CompletionSyncPoint signals, unless Shutdown() released the pool first, and keeps
	 * the pipelines its commands use alive and resident until then. Pass the executing context's sync point; other
	 * contexts may submit their work earlier.
	 */
	void ReleaseCommandBufferOnCompletion(MTL::IndirectCommandBuffer* CommandBuffer, TArray<FMetalShaderPipelinePtr>&& Pipelines, FMetalSyncPoint& CompletionSyncPoint);

private:
	static uint32 GetBucketIndex(uint32 NumCommands);

	// 64 to 64K commands. Nanite bundles have one record per shading group or raster bin, far below the top bucket. Metal
	// documents no command limit per indirect command buffer or per execution range below this.
	static constexpr uint32 MinBucketCommands = 64;
	static constexpr uint32 NumBuckets = 11;

	FMetalDevice& Device;
	MTLComputePipelineStatePtr EncodePipeline;

	/** Guards everything below. Pipeline variant builds never take it, so Shutdown() waits for them outside it. */
	FCriticalSection Lock;
	bool bShutdown = false;
	TArray<UE::Tasks::FTask> PipelineVariantBuilds;
	TArray<MTL::IndirectCommandBuffer*> FreeCommandBuffers[NumBuckets];
	TArray<MTL::IndirectCommandBuffer*> AllCommandBuffers;
};

