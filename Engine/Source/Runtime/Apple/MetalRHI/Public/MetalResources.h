// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalResources.h: Metal resource RHI definitions.
=============================================================================*/

#pragma once

#include "MetalRHIPrivate.h"
#include "BoundShaderStateCache.h"
#include "MetalShaderResources.h"
#include "MetalSubmission.h"
#include "RHIPoolAllocator.h"
#include "ShaderCodeArchive.h"
#include "HAL/CriticalSection.h"
#include "Templates/RefCounting.h"
#include "Templates/TypeHash.h"
#include "Templates/UniquePtr.h"

#include <atomic>

#define UE_METAL_RHI_SUPPORT_CLEAR_UAV_WITH_BLIT_ENCODER 1

class FMetalRHICommandContext;
class FMetal4CommandQueue;

class FMetalContext;
class FMetalShaderPipeline;
class FMetalCommandBuffer;

struct FMetalRenderPipelineHash
{
	friend uint32 GetTypeHash(FMetalRenderPipelineHash const& Hash)
	{
		return HashCombine(GetTypeHash(Hash.RasterBits), GetTypeHash(Hash.TargetBits));
	}
	
	friend bool operator==(FMetalRenderPipelineHash const& Left, FMetalRenderPipelineHash const& Right)
	{
		return Left.RasterBits == Right.RasterBits && Left.TargetBits == Right.TargetBits;
	}
	
	uint64 RasterBits;
	uint64 TargetBits;
};

class FMetalSubBufferHeap;
class FMetalSubBufferMagazine;
class FMetalDevice;

inline uint32 GetTypeHash(const MTL::Buffer* BufferPtr)
{
    return GetTypeHash((void*)BufferPtr);
}

class IMetalBufferAllocator;

class FMetalBuffer : public TRefCountingMixin<FMetalBuffer>
{
public:
	enum class FreePolicy
	{
		Owner, // FMetalBuffer owns releasing memory
		BufferAllocator, // Owned by allocator
		Temporary, // Temporary buffer that does not need a release
	};	
	
	FMetalBuffer(MTL::Buffer* Handle, FreePolicy Allocation);
	FMetalBuffer(MTL::Buffer* Handle, NS::Range Range, IMetalBufferAllocator* InAllocator);
	FMetalBuffer(MTL::Buffer* Handle, NS::Range Range, IMetalBufferAllocator* InAllocator, uint64_t InGPUAddress);

	virtual ~FMetalBuffer();
    
    uint32 GetOffset()
    {
        return SubRange.location;
    }
    
    uint32 GetLength()
    {
        return SubRange.length;
    }
	
    const NS::Range& GetRange()
    {
        return SubRange;
    }
    
	friend uint32 GetTypeHash(FMetalBuffer const& Hash)
	{
		return HashCombine(GetTypeHash(Hash.Buffer), GetTypeHash((uint64)Hash.SubRange.location));
	}
    
    void* Contents()
    {
        check(Buffer->length() >= GetOffset() + GetLength());
        return ((uint8_t*)Buffer->contents()) + GetOffset();
    }
	
	uint64_t GetGPUAddress()
	{
		if (GPUAddress == 0)
		{
			GPUAddress = Buffer->gpuAddress() + GetOffset();
		}

		return GPUAddress;
	}
	
	MTL::Buffer* GetMTLBuffer() {return Buffer;};

	IMetalBufferAllocator* GetAllocator() const { return Allocator; }
    
    void MarkDeleted()
    {
        bMarkedDeleted = true;
    }
	
	void SetLabel(const char* Name)
	{
		NS::SharedPtr<NS::String> Label = NS::TransferPtr(NS::String::alloc()->init(Name, NS::UTF8StringEncoding));
		Buffer->setLabel(Label.get());
	}

private:

	// Frees the underlying Metal resource according to OnFreePolicy.
	void FreeResource();

	MTL::Buffer* Buffer;
	IMetalBufferAllocator* Allocator;

    NS::Range SubRange;

	uint64_t GPUAddress;

	FreePolicy OnFreePolicy;
    bool bMarkedDeleted = false;
};

typedef TRefCountPtr<FMetalBuffer> FMetalBufferPtr;

#if METAL_RHI_RAYTRACING
class FMetalAccelerationStructure
{
public:
	FMetalAccelerationStructure(MTLAccelerationStructurePtr InAccelerationStructure, uint32_t InSize) :
		AccelerationStructure(InAccelerationStructure),
		Size(InSize),
		GPUResourceID(InAccelerationStructure ? InAccelerationStructure->gpuResourceID()._impl : 0)
	{
	}

	~FMetalAccelerationStructure();

	uint32_t GetSize() const
	{
		return Size;
	}

	uint64 GetGPUResourceID() const
	{
		return GPUResourceID;
	}
	
	void SetLabel(const FString& Label)
	{
		IndirectArgumentBuffer->GetMTLBuffer()->setLabel(FStringToNSString(Label));
		AccelerationStructure->setLabel(FStringToNSString(Label));
	}
	
	void SetIndirectArgumentBuffer(FMetalBufferPtr IndirectArgs);
	void SetHitContributionsBuffer(FMetalBufferPtr InHitContributionsBuffer)
	{
		HitContributionsBuffer = InHitContributionsBuffer;
	}
	
	FMetalBufferPtr GetIndirectArgumentBuffer()
	{
		return IndirectArgumentBuffer;
	}
	
	MTLAccelerationStructurePtr GetAccelerationStructure()
	{
		return AccelerationStructure;
	}
	
	FMetalBufferPtr GetHitContributionsBuffer()
	{
		return HitContributionsBuffer;
	}
	
private:
	MTLAccelerationStructurePtr AccelerationStructure;
	uint32_t Size;

	uint64 GPUResourceID;

	FMetalBufferPtr IndirectArgumentBuffer;
	FMetalBufferPtr HitContributionsBuffer;
};
#endif

struct FMetalTextureCreateDesc : public FRHITextureCreateDesc
{
	FMetalTextureCreateDesc(FMetalDevice& Device, FRHITextureCreateDesc const& CreateDesc);
    FMetalTextureCreateDesc(FMetalTextureCreateDesc const& Other);
    FMetalTextureCreateDesc& operator=(const FMetalTextureCreateDesc& Other);
    
	MTLTextureDescriptorPtr Desc;
    MTL::PixelFormat MTLFormat;
	bool bIsRenderTarget = false;
	uint8 FormatKey = 0;
};

class FMetalResourceViewBase;
class FMetalShaderResourceView;
class FMetalUnorderedAccessView;

class FMetalViewableResource
{
public:
	~FMetalViewableResource()
	{
		checkf(!HasLinkedViews(), TEXT("All linked views must have been removed before the underlying resource can be deleted."));
	}

	bool HasLinkedViews() const
	{
		return LinkedViews != nullptr;
	}

	void UpdateLinkedViews(FMetalRHICommandContext* Context);

private:
	friend FMetalShaderResourceView;
	friend FMetalUnorderedAccessView;
	friend FMetalResourceViewBase;
	FMetalResourceViewBase* LinkedViews = nullptr;
};

inline uint32 GetTypeHash(const MTLTexturePtr& TexturePtr)
{
    return GetTypeHash(TexturePtr.get());
}

// Metal RHI texture resource
class METALRHI_API FMetalSurface : public FRHITexture, public FMetalViewableResource, public FRHIPoolResource
{
public:
	/**
	 * Constructor that will create Texture and Color/DepthBuffers as needed
	 */
	FMetalSurface(FMetalDevice& Device, FMetalTextureCreateDesc const& CreateDesc, MTL::Heap* InPlacementHeap = nullptr, uint64 InPlacementOffset = 0);

	/**
	Relocate this surface's pooled backing to Request.NewData's pool and offset: recreate the
	MTL::Texture there, then refresh every linked view (which also repoints their bindless
	descriptors). The data copy is scheduled by the caller, not here.
	*/
	bool OnAllocationMoved(const FRHIPoolMoveRequest& Request);

	/**
	 * Destructor
	 */
	virtual ~FMetalSurface();
	
protected:
	/** 
	 * Constructor for derived classes
	 */
	FMetalSurface(FMetalDevice& MetalDevice, MTLTexturePtr InTexture, FRHITextureCreateDesc const& CreateDesc)
		: FRHITexture		(CreateDesc)
		, Device			(MetalDevice)
		, FormatKey			(0)
		, Texture			(InTexture)
		, Viewport          (nullptr)
		, TotalTextureSize	(0)
	{}
	
public:

	void Initialize(FRHICommandListBase& RHICmdList);

	/** @returns A newly allocated buffer object large enough for the surface within the texture specified. */
	FMetalBufferPtr AllocSurface(const FRHILockTextureArgs& Arguments, uint32 MipBytes, uint32 DestStride);

	/** Apply the data in Buffer to the surface specified.
	 * Will also handle destroying SourceBuffer appropriately.
	 */
	void UpdateSurfaceAndDestroySourceBuffer(FMetalRHICommandContext* Context, FMetalBufferPtr SourceBuffer, uint32 MipIndex, uint32 ArrayIndex);
	
	/**
	 * Locks one of the texture's mip-maps.
	 * @param ArrayIndex Index of the texture array/face in the form Index*6+Face
	 * @return A pointer to the specified texture data.
	 */
	FRHILockTextureResult Lock(const FRHILockTextureArgs& Arguments, bool bSingleLayer);
	
	/** Unlocks a previously locked mip-map.
	 * @param ArrayIndex Index of the texture array/face in the form Index*6+Face
	 */
	void Unlock(const FRHILockTextureArgs& Arguments);
	
	/**
	 * Locks one of the texture's mip-maps.
	 * @param ArrayIndex Index of the texture array/face in the form Index*6+Face
	 * @return A pointer to the specified texture data.
	 */
	FRHILockTextureResult AsyncLock(FRHICommandListBase& RHICmdList, const FRHILockTextureArgs& Arguments);
	
	/**
	 * Returns how much memory a single mip uses, and optionally returns the stride
	 */
	uint32 GetMipSize(uint32 MipIndex, uint32* Stride, bool bSingleLayer);

	/**
	 * Returns how much memory is used by the surface
	 */
	uint32 GetMemorySize();

	/** Returns the number of faces for the texture */
	uint32 GetNumFaces();
	
	/** Gets the drawable texture if this is a back-buffer surface. */
	MTLTexturePtr GetDrawableTexture();
	void 		  ReleaseDrawableTexture();
	
    MTLTexturePtr GetCurrentTexture();


	virtual void* GetTextureBaseRHI() override final
	{
		return this;
	}

	virtual void* GetNativeResource() const override final
	{
		return Texture.get();
	}

#if RHI_ENABLE_RESOURCE_INFO
	virtual bool GetResourceInfo(FRHIResourceInfo& OutResourceInfo) const override
	{
		OutResourceInfo = FRHIResourceInfo{};
		OutResourceInfo.Name = GetName();
		OutResourceInfo.Type = GetType();
		OutResourceInfo.VRamAllocation.AllocationSize = TotalTextureSize;
		OutResourceInfo.IsTransient = bHeapPlaced;
		return true;
	}
#endif

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
    virtual FRHIDescriptorHandle GetDefaultBindlessHandle() const override final
    {
        return BindlessHandle;
    }
#endif // PLATFORM_SUPPORTS_BINDLESS_RENDERING

	FMetalDevice& Device;
	uint8 FormatKey;

	// The Metal texture, multisampled when NumSamples > 1.
	MTLTexturePtr Texture;
	
	// Used for atomics
	FMetalBufferPtr BackingBuffer;
	
	// For back-buffers, the owning viewport.
	class FMetalViewport* Viewport;

	// Set only when Texture came from a pool.
	class FMetalPoolAllocator* PoolAllocator = nullptr;

	// Retained so a relocated texture can be recreated exactly.
	MTLTextureDescriptorPtr TextureDescriptor;

	// True while a Lock()/Unlock() pair is outstanding on any mip/slice.
	bool HasOutstandingLock() const { return OutstandingLockCount > 0; }

	// Blocks relocation for the scope, for CPU-visible reads of Texture that don't go through
	// Lock()/Unlock() (e.g. a blit-based readback holding a raw MTL::Texture* across a GPU flush).
	struct FScopedTextureAccess
	{
		explicit FScopedTextureAccess(FMetalSurface& InSurface) : Surface(InSurface) { ++Surface.OutstandingLockCount; }
		~FScopedTextureAccess() { check(Surface.OutstandingLockCount > 0); --Surface.OutstandingLockCount; }

		FScopedTextureAccess(const FScopedTextureAccess&) = delete;
		FScopedTextureAccess& operator=(const FScopedTextureAccess&) = delete;

	private:
		FMetalSurface& Surface;
	};

private:
	/** Safely releases the texture when not in use
	 * @param MTLTexturePtr Texture from surface to be released
	 */
	void SafeRelease(MTLTexturePtr Texture);
	
	FCriticalSection DrawableMutex;
	
protected:

	// Non-zero while a Lock()/Unlock() pair is outstanding on any mip/slice.
	int32 OutstandingLockCount = 0;

	// how much memory is allocated for this texture
	uint64 TotalTextureSize;

	// True when Texture is placed in an RDG transient placement heap. The heap accounts for the placed
	// bytes (as in D3D12), so they are excluded from the global texture stats.
	bool bHeapPlaced = false;

	// Bytes of this surface reported to the global texture stats: everything for a standalone surface,
	// only the allocations made outside the heap (the MSAA target) for a heap-placed one.
	uint64 StatTrackedTextureSize = 0;

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
	FRHIDescriptorHandle 	BindlessHandle;
#endif
};

/** 
 * Derived class that can be used for creating surfaces with external textures 
 */
class METALRHI_API FMetalExternalSurface : public FMetalSurface
{
public:
	FMetalExternalSurface(FMetalDevice& MetalDevice, MTLTexturePtr InTexture, FRHITextureCreateDesc const& CreateDesc, TUniqueFunction<void()>&& InOnDeleteFunction);
	~FMetalExternalSurface();

private:	
	TUniqueFunction<void()> OnDeleteFunction;
};

class FMetalBufferData
{
public:
    ~FMetalBufferData();
    void InitWithSize(uint32 Size);
    
	uint8* Data = nullptr;
	uint32 Len = 0;
};

/**
 * Physical backing of a reserved buffer: a placement sparse MTLBuffer whose first NumCommittedTiles 64 KB tiles
 * are mapped, in order, onto the tiles of BackingHeaps.
 */
struct FMetalReservedBufferData
{
	NS::SharedPtr<MTL::Buffer> SparseBuffer;

	/** Size of SparseBuffer: the requested size, padded as the RHI buffer pads it, rounded up to whole tiles. */
	uint64 VirtualSizeInBytes = 0;

	struct FBackingHeap
	{
		NS::SharedPtr<MTL::Heap> Heap;

		/** Tiles the heap was created for; MTL::Heap::size() may be larger. */
		uint32 NumTiles = 0;
	};
	TArray<FBackingHeap> BackingHeaps;

	/** Unmapped tiles at the end of the last backing heap. */
	uint32 NumSlackTiles = 0;

	/**
	 * A backing heap that a shrink left with no mapped tiles. Earlier GPU work may still read it, so it is only released once
	 * the commit that unmapped it retires.
	 */
	struct FPendingReleaseHeap
	{
		NS::SharedPtr<MTL::Heap> Heap;
		uint32 NumTiles = 0;

		/** Matches the id the unmapping commit records, so a heap reused and unmapped again waits for the later commit. */
		uint64 ReleaseId = 0;
	};

	/** Guarded by PendingReleaseHeapsCS: commits add and reuse heaps on the submission thread, retirement releases them on the interrupt thread. */
	TArray<FPendingReleaseHeap> PendingReleaseHeaps;
	uint64 NextHeapReleaseId = 0;
	FCriticalSection PendingReleaseHeapsCS;

	/** Written by the submission thread only. Atomic so stats queries on other threads read a whole value. */
	std::atomic<uint32> NumCommittedTiles = 0;

	/**
	 * Committed size, in tiles, of the last commit recorded. Commits are only recorded on the graphics context, which
	 * records them in submission order, so one that asks for the same size changes nothing and is dropped there.
	 */
	uint32 NumRequestedTiles = 0;
};

class FMetalRHIBuffer final : public FRHIBuffer, public FMetalViewableResource, public FRHIPoolResource
{
public:
	/**
	Relocate this buffer's pooled backing to Request.NewData's pool and offset: recreate the
	MTL::Buffer there, then refresh every linked view (which also repoints their bindless
	descriptors).
	*/
	bool OnAllocationMoved(const FRHIPoolMoveRequest& Request);
	FMetalRHIBuffer(FRHICommandListBase& RHICmdList, FMetalDevice& MetalDevice, const FRHIBufferCreateDesc& CreateDesc, FResourceArrayUploadInterface* InResourceArray);
	FMetalRHIBuffer(FRHICommandListBase& RHICmdList, FMetalDevice& MetalDevice, const FRHIBufferCreateDesc& CreateDesc, MTL::Heap* InPlacementHeap, uint64 InPlacementOffset);

	virtual ~FMetalRHIBuffer();

	bool RequiresTransferBuffer();

	static void GetAllocationSizeAndAlignment(EBufferUsageFlags InUsage, uint32 InSize, uint32& OutAllocSize, uint32& OutAlignment);

	/** Allocates a backing store without adopting it. Pass the result to SetupBackingBuffer, or drop it to release the allocation. */
	FMetalBufferPtr CreateBackingBuffer();

	/** Adopts InBuffer as the current backing store, deferred-deleting the outgoing one. */
	void SetupBackingBuffer(FMetalBufferPtr&& InBuffer);

	void AllocateBuffer();
	void ReleaseBuffer();

	/**
	 * Completes an orphan-on-write lock whose replacement backing store was allocated up front and
	 * written directly by the caller. Must run bottom-of-pipe: it relinks views.
	 * When WriteOffset is nonzero, bytes outside [WriteOffset, WriteOffset + WriteSize) are copied from the outgoing backing on the GPU.
	 */
	void SetupWriteLockBuffer(FRHICommandListBase& RHICmdList, FMetalBufferPtr&& InBuffer, uint32 WriteOffset, uint32 WriteSize);
	
	/**
	 * Prepare a CPU accessible buffer for uploading to GPU memory
	 */
	void* Lock(FRHICommandListBase& RHICmdList, EResourceLockMode LockMode, uint32 Offset, uint32 Size);
	
	/**
	 * Prepare a CPU accessible buffer for uploading to GPU memory
	 */
	void Unlock(FRHICommandListBase& RHICmdList);
	
	void UploadTransferBuffer(FRHICommandListBase& RHICmdList, FMetalBufferPtr&& InTransferBuffer, uint32 UploadOffset, uint32 UploadSize);

	bool IsReservedBuffer() const
	{
		return ReservedData.IsValid();
	}

	/** Fatal unless a reserved buffer lock's range can be copied with 4-byte blits without touching its neighbours. */
	void CheckReservedLockRange(uint32 Offset, uint32 InSize) const;

	/** Prepares a texture buffer descriptor for a typed view of this buffer. */
	void SetupTypedViewDescriptor(MTL::TextureDescriptor* Desc) const;

	/** Null unless the buffer is reserved. Its mappings only change on the submission thread. */
	FMetalReservedBufferData* GetReservedBufferData() const
	{
		return ReservedData.Get();
	}

	/** Maps or unmaps tiles so that the first CommitSizeInBytes bytes are backed. Submission thread only.
	 *  Appends to OutHeapReleaseIds the ReleaseId of each backing heap it unmapped completely. */
	void CommitReservedSize(FMetal4CommandQueue& Queue, uint64 CommitSizeInBytes, TArray<uint64>& OutHeapReleaseIds);

	/** Releases the heaps in HeapReleaseIds that no grow has reused. Call once the commit's payload has completed on the GPU. */
	void ReleaseRetiredReservedHeaps(TConstArrayView<uint64> HeapReleaseIds);

	/** Bytes of a reserved buffer currently backed by physical memory. */
	uint64 GetReservedBufferCommittedSize() const;

	// We need to allocate here because buffer backed textures can be created without an Allocated buffer
	const FMetalBufferPtr& GetCurrentBuffer()
	{
		if(!CurrentBuffer)
		{
			AllocateBuffer();
		}
		return CurrentBuffer;
	}
	
	const FMetalBufferPtr& GetCurrentBufferOrNull() const
	{
		return CurrentBuffer;
	}

#if RHI_ENABLE_RESOURCE_INFO
	virtual bool GetResourceInfo(FRHIResourceInfo& OutResourceInfo) const override
	{
		OutResourceInfo = FRHIResourceInfo{};
		OutResourceInfo.Name = GetName();
		OutResourceInfo.Type = GetType();
		if (IsReservedBuffer())
		{
			OutResourceInfo.VRamAllocation.AllocationSize = GetReservedBufferCommittedSize();
		}
		else if (CurrentBuffer)
		{
			OutResourceInfo.VRamAllocation.AllocationSize = CurrentBuffer->GetLength();
		}
#if METAL_RHI_RAYTRACING
		else if (AccelerationStructure)
		{
			OutResourceInfo.VRamAllocation.AllocationSize = AccelerationStructure->GetSize();
		}
#endif // METAL_RHI_RAYTRACING
		OutResourceInfo.IsTransient = PlacementHeap != nullptr;
		return true;
	}
#endif

	// 16- or 32-bit; used for index buffers only.
	MTL::IndexType GetIndexType() const
	{
		return GetStride() == 2 ? MTL::IndexTypeUInt16 : MTL::IndexTypeUInt32;
	}
	
#if METAL_RHI_RAYTRACING
	bool IsAccelerationStructure() const
	{
		return AccelerationStructure != nullptr;
	}
    FMetalAccelerationStructure* AccelerationStructure = nullptr;
#endif // METAL_RHI_RAYTRACING

	/**
	 * Whether to allocate the resource from private memory.
	 */
	bool UsePrivateMemory() const;
	
    void TakeOwnership(FMetalRHIBuffer& Other);
    void ReleaseOwnership();

	FMetalDevice& Device;

	// A temporary shared/CPU accessible buffer for upload/download
	FMetalBufferPtr TransferBuffer;
	FMetalBufferPtr CurrentBuffer;

	// Initial buffer size.
	uint32 Size;

	// offset into the buffer (for lock usage)
	uint32 LockOffset = 0;

	// Sizeof outstanding lock.
	uint32 LockSize = 0;

	// Storage mode
	MTL::StorageMode Mode;

	MTL::Heap* PlacementHeap = nullptr;
	uint64 PlacementOffset = 0;

	// Current lock mode. RLM_Num indicates this buffer is not locked.
	EResourceLockMode CurrentLockMode = RLM_Num;
	
	// A UAV buffer could be in flight on a command list before its first lock, so only its initial data write may skip the rename.
	bool bMemoryUntouched;

#if ENABLE_LOW_LEVEL_MEM_TRACKER || UE_MEMORY_TRACE_ENABLED
	void UpdateAllocationTags(); 
#endif

private:
	FMetalRHIBuffer(FRHICommandListBase& RHICmdList, FMetalDevice& MetalDevice, const FRHIBufferCreateDesc& CreateDesc,
					FResourceArrayUploadInterface* InResourceArray, MTL::Heap* InPlacementHeap, uint64 InPlacementOffset);

	// Allocate the CPU accessible buffer for data transfer.
	void AllocTransferBuffer(bool bOnRHIThread, uint32 InSize, EResourceLockMode LockMode);

	/** Creates the sparse backing of a reserved buffer, with nothing committed. Called once, from the constructor. */
	void CreateReservedBuffer();

	void* LockReservedBuffer(FRHICommandListBase& RHICmdList, EResourceLockMode InLockMode, uint32 Offset, uint32 InSize);
	void UnlockReservedBuffer(FRHICommandListBase& RHICmdList);

	/** Bottom of pipe. Copies InTransferBuffer into the buffer in order with the command list's other work. */
	void CopyToReservedBuffer(FRHICommandListBase& RHICmdList, FMetalBufferPtr&& InTransferBuffer, uint32 DestinationOffset, uint32 CopySize);

	/** Set only for reserved buffers; see IsReservedBuffer(). Destroyed with the buffer, never transferred. */
	TUniquePtr<FMetalReservedBufferData> ReservedData;
};

class FMetalResourceViewBase : public TIntrusiveLinkedList<FMetalResourceViewBase>
{
public:
	struct FBufferView
	{
		FMetalBufferPtr Buffer;
		uint32 Offset;
		uint32 Size;
		
		FBufferView(FMetalBufferPtr Buffer, uint32 Offset, uint32 Size)
		: Buffer(Buffer)
		, Offset(Offset)
		, Size(Size)
		{}
	};

	struct FTextureBufferBacked
	{
		MTLTexturePtr Texture;
		FMetalBufferPtr Buffer;
		uint32 Offset;
		uint32 Size;
		EPixelFormat Format;
		bool bIsBuffer;
		
		FTextureBufferBacked(MTLTexturePtr Texture, FMetalBufferPtr Buffer, uint32 Offset, uint32 Size, EPixelFormat Format, bool bIsBuffer)
		: Texture(Texture)
		, Buffer(Buffer)
		, Offset(Offset)
		, Size(Size)
		, Format(Format)
		, bIsBuffer(bIsBuffer)
		{}
	};

	typedef TVariant<FEmptyVariantState
	, MTLTexturePtr
	, FBufferView
	, FTextureBufferBacked
#if METAL_RHI_RAYTRACING
	, FMetalAccelerationStructure*
#endif
	> TStorage;

	enum class EMetalType
	{
		Null                  = TStorage::IndexOfType<FEmptyVariantState>(),
		TextureView           = TStorage::IndexOfType<MTLTexturePtr>(),
		BufferView            = TStorage::IndexOfType<FBufferView>(),
		TextureBufferBacked   = TStorage::IndexOfType<FTextureBufferBacked>(),
#if METAL_RHI_RAYTRACING
		AccelerationStructure  = TStorage::IndexOfType<FMetalAccelerationStructure*>()
#endif
	};

	// The Metal objects behind a view, built by UE::MetalViewUtils.
	struct FViewData
	{
		TStorage Storage;
		bool bOwnsResource = true;

		void InitAsTextureView(MTLTexturePtr Texture)
		{
			Storage.Emplace<MTLTexturePtr>(Texture);
		}

		void InitAsBufferView(FMetalBufferPtr Buffer, uint32 Offset, uint32 Size)
		{
			Storage.Emplace<FBufferView>(Buffer, Offset, Size);
			bOwnsResource = false;
		}

		void InitAsTextureBufferBacked(MTLTexturePtr Texture, FMetalBufferPtr Buffer, uint32 Offset, uint32 Size, EPixelFormat Format, bool bIsBuffer)
		{
			Storage.Emplace<FTextureBufferBacked>(Texture, Buffer, Offset, Size, Format, bIsBuffer);
		}

#if METAL_RHI_RAYTRACING
		void InitAsAccelerationStructure(FMetalAccelerationStructure* AccelerationStructure)
		{
			Storage.Emplace<FMetalAccelerationStructure*>(AccelerationStructure);
		}
#endif
	};

protected:
	FMetalResourceViewBase(FMetalDevice& InDevice) : Device(InDevice)
	{}

public:
	virtual ~FMetalResourceViewBase();

	EMetalType GetMetalType() const
	{
		return static_cast<EMetalType>(Storage.GetIndex());
	}

	const MTLTexturePtr& GetTextureView() const
	{
		check(GetMetalType() == EMetalType::TextureView);
		return Storage.Get<MTLTexturePtr>();
	}

	const FBufferView& GetBufferView() const
	{
		check(GetMetalType() == EMetalType::BufferView);
		return Storage.Get<FBufferView>();
	}

	const FTextureBufferBacked& GetTextureBufferBacked() const
	{
		check(GetMetalType() == EMetalType::TextureBufferBacked);
		return Storage.Get<FTextureBufferBacked>();
	}

#if METAL_RHI_RAYTRACING
	FMetalAccelerationStructure* const& GetAccelerationStructure() const
	{
		check(GetMetalType() == EMetalType::AccelerationStructure);
		return Storage.Get<FMetalAccelerationStructure*>();
	}
#endif

	// TODO: This is kinda awkward; should probably be refactored at some point.
	TArray<TTuple<MTL::Resource*, MTL::ResourceUsage>> ReferencedResources;

	virtual void UpdateView(FMetalRHICommandContext* Context, const bool bConstructing) = 0;

protected:
	void SetViewData(FViewData&& InData);

	// Registers for UpdateView calls when the resource is renamed or moved.
	void LinkToResource(FMetalViewableResource* Resource)
	{
		LinkHead(Resource->LinkedViews);
	}
	
	void Invalidate();
	
	FMetalDevice& Device;
	bool bOwnsResource = true;
	
private:
	TStorage Storage;
};

class FMetalShaderResourceView final : public FRHIShaderResourceView, public FMetalResourceViewBase
{
public:
	FMetalShaderResourceView(FMetalDevice& Device, FRHICommandListBase& RHICmdList,
							FRHIViewableResource* InResource, FRHIViewDesc const& InViewDesc);
	~FMetalShaderResourceView();
	FMetalViewableResource* GetBaseResource() const;

	virtual void UpdateView(FMetalRHICommandContext* Context, const bool bConstructing) override;

#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
public:
	FRHIDescriptorHandle BindlessHandle;
	
    virtual FRHIDescriptorHandle GetBindlessHandle() const override
    {
        return BindlessHandle;
    }
	
	TRefCountPtr<FMetalSurface> SurfaceOverride;

	void SetSurfaceOverride(FMetalSurface* NewSurface)
	{
		Unlink();
		SurfaceOverride = NewSurface;
		if (SurfaceOverride)
		{
			LinkHead(SurfaceOverride->LinkedViews);
		}
	}
#endif // PLATFORM_SUPPORTS_BINDLESS_RENDERING
};

class FMetalUnorderedAccessView final : public FRHIUnorderedAccessView, public FMetalResourceViewBase
{
public:
	FMetalUnorderedAccessView(FMetalDevice& Device, FRHICommandListBase& RHICmdList,
							  FRHIViewableResource* InResource, FRHIViewDesc const& InViewDesc);
	~FMetalUnorderedAccessView();
	FMetalViewableResource* GetBaseResource() const;

	virtual void UpdateView(FMetalRHICommandContext* Context, const bool bConstructing) override;

	void ClearUAV(TRHICommandList_RecursiveHazardous<FMetalRHICommandContext>& RHICmdList, const void* ClearValue, bool bFloat);
#if UE_METAL_RHI_SUPPORT_CLEAR_UAV_WITH_BLIT_ENCODER
	void ClearUAVWithBlitEncoder(TRHICommandList_RecursiveHazardous<FMetalRHICommandContext>& RHICmdList, uint32 Pattern);
#endif
	
#if PLATFORM_SUPPORTS_BINDLESS_RENDERING
private:
    FRHIDescriptorHandle BindlessHandle;

public:
    virtual FRHIDescriptorHandle GetBindlessHandle() const override
    {
        return BindlessHandle;
    }
#endif // PLATFORM_SUPPORTS_BINDLESS_RENDERING
};

class FMetalShaderBundle final : public FRHIShaderBundle
{
public:
	explicit FMetalShaderBundle(const FShaderBundleCreateInfo& CreateInfo)
		: FRHIShaderBundle(CreateInfo)
	{
	}
};

class FMetalGPUFence final : public FRHIGPUFence
{
public:
	FMetalGPUFence(FMetalDevice& Device, FName InName);
	~FMetalGPUFence();
	
	virtual void Clear() override;
	virtual bool Poll() const override;
	virtual void Wait(FRHICommandListImmediate& RHICmdList, FRHIGPUMask GPUMask) const override;

private:
	FMetalSyncPointRef SyncPoint;
	MTLSharedEventPtr SharedEvent;
	FMetalDevice* Device = nullptr;
	
	friend class FMetalDynamicRHI;
};

class FMetalShaderLibrary;
class FMetalGraphicsPipelineState;
class FMetalComputePipelineState;
class FMetalVertexDeclaration;
class FMetalVertexShader;
class FMetalGeometryShader;
class FMetalPixelShader;
class FMetalComputeShader;
class FMetalRHIStagingBuffer;
class FMetalRHIRenderQuery;
class FMetalSuballocatedUniformBuffer;
#if METAL_RHI_RAYTRACING
class FMetalRayTracingScene;
class FMetalRayTracingGeometry;
class FMetalRayTracingShaderBindingTable;
class FMetalRayTracingPipelineState;
class FMetalRayShader;
#endif // METAL_RHI_RAYTRACING
#if PLATFORM_SUPPORTS_MESH_SHADERS
class FMetalMeshShader;
class FMetalAmplificationShader;
#endif


template<>
struct TMetalResourceTraits<FRHIShaderLibrary>
{
	typedef FMetalShaderLibrary TConcreteType;
};
template<>
struct TMetalResourceTraits<FRHIVertexDeclaration>
{
	typedef FMetalVertexDeclaration TConcreteType;
};
template<>
struct TMetalResourceTraits<FRHIVertexShader>
{
	typedef FMetalVertexShader TConcreteType;
};
template<>
struct TMetalResourceTraits<FRHIGeometryShader>
{
	typedef FMetalGeometryShader TConcreteType;
};
template<>
struct TMetalResourceTraits<FRHIPixelShader>
{
	typedef FMetalPixelShader TConcreteType;
};
template<>
struct TMetalResourceTraits<FRHIComputeShader>
{
	typedef FMetalComputeShader TConcreteType;
};
#if PLATFORM_SUPPORTS_MESH_SHADERS
template<>
struct TMetalResourceTraits<FRHIMeshShader>
{
    typedef FMetalMeshShader TConcreteType;
};
template<>
struct TMetalResourceTraits<FRHIAmplificationShader>
{
    typedef FMetalAmplificationShader TConcreteType;
};
#endif
template<>
struct TMetalResourceTraits<FRHIRenderQuery>
{
	typedef FMetalRHIRenderQuery TConcreteType;
};
template<>
struct TMetalResourceTraits<FRHIUniformBuffer>
{
	typedef FMetalSuballocatedUniformBuffer TConcreteType;
};
template<>
struct TMetalResourceTraits<FRHIBuffer>
{
	typedef FMetalRHIBuffer TConcreteType;
};
template<>
struct TMetalResourceTraits<FRHIShaderResourceView>
{
	typedef FMetalShaderResourceView TConcreteType;
};
template<>
struct TMetalResourceTraits<FRHIUnorderedAccessView>
{
	typedef FMetalUnorderedAccessView TConcreteType;
};

template<>
struct TMetalResourceTraits<FRHIGraphicsPipelineState>
{
	typedef FMetalGraphicsPipelineState TConcreteType;
};
template<>
struct TMetalResourceTraits<FRHIComputePipelineState>
{
	typedef FMetalComputePipelineState TConcreteType;
};
template<>
struct TMetalResourceTraits<FRHIGPUFence>
{
	typedef FMetalGPUFence TConcreteType;
};
template<>
struct TMetalResourceTraits<FRHIStagingBuffer>
{
	typedef FMetalRHIStagingBuffer TConcreteType;
};
#if METAL_RHI_RAYTRACING
template<>
struct TMetalResourceTraits<FRHIRayTracingScene>
{
	typedef FMetalRayTracingScene TConcreteType;
};
template<>
struct TMetalResourceTraits<FRHIRayTracingGeometry>
{
	typedef FMetalRayTracingGeometry TConcreteType;
};
template<>
struct TMetalResourceTraits<FRHIShaderBindingTable>
{
	typedef FMetalRayTracingShaderBindingTable TConcreteType;
};
template<>
struct TMetalResourceTraits<FRHIRayTracingShader>
{
	typedef FMetalRayShader TConcreteType;
};
template<>
struct TMetalResourceTraits<FRHIRayTracingPipelineState>
{
	typedef FMetalRayTracingPipelineState TConcreteType;
};
#endif // METAL_RHI_RAYTRACING
