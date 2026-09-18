// Copyright Epic Games, Inc. All Rights Reserved.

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
	/** Supports MSAA Depth Resolves */
	EMetalFeaturesMSAADepthResolve = 1 << 8,
	/** Supports Store & Resolve in a single store action */
	EMetalFeaturesMSAAStoreAndResolve = 1 << 9,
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
class FMetalRayTracingCompactionRequestHandler;
class FMetalRayTracingPipelineCache;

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
	
	FORCEINLINE void ForceHeapSupport()
	{
		Features |= EMetalFeaturesHeaps;
	}

	// True if this device supports Metal 4 APIs.
	FORCEINLINE bool IsMetal4Device() const
	{
		return bIsMetal4Device;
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
	
	/** A sempahore used to ensure that wait for previous frames to complete if more are in flight than we permit */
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

	bool bShaderValidationEnabled = false;

	/** Whether this device supports Metal 4 APIs (macOS 26+ / iOS 26+ on M1/A14+) */
	bool bIsMetal4Device = false;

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
	FMetalRayTracingCompactionRequestHandler* RayTracingCompactionRequestHandler;
	FMetalRayTracingPipelineCache* RayTracingPipelineCache;
	
	void InitializeRayTracing();
	void CleanUpRayTracing();
	
public:
	void UpdateRayTracing(FMetalRHICommandContext& Context);

	inline FMetalRayTracingCompactionRequestHandler* GetRayTracingCompactionRequestHandler() const { return RayTracingCompactionRequestHandler; }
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

