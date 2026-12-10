// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	RenderTargetPool.h: Scene render target pool manager.
=============================================================================*/

#pragma once

#include "RenderResource.h"
#include "RendererInterface.h"
#include "RenderGraphResources.h"
#include "Async/RecursiveMutex.h"

namespace UE::RenderCore::Private
{
	/** Pooled allocations count as handed off only while their serial matches. Written only on the rendering thread when a graph is created. */
	extern uint32 GEarlyAsyncComputeHandoffSerial;

	/** Whether graphs track handoffs, so new allocations can be stamped as handed off. Written with the serial. */
	extern bool GEarlyAsyncComputeHandoffsEnabled;

	inline bool IsHandedOff(const FRDGEarlyAsyncComputePoolState& PoolState)
	{
		return PoolState.HandoffSerial == GEarlyAsyncComputeHandoffSerial;
	}

	inline FRDGEarlyAsyncComputePoolState MakeEarlyAsyncComputePoolState(ERDGEarlyAsyncComputePoolFlags Flags)
	{
		return
		{
			.HandoffSerial = GEarlyAsyncComputeHandoffsEnabled && EnumHasAnyFlags(Flags, ERDGEarlyAsyncComputePoolFlags::HandedOff) ? GEarlyAsyncComputeHandoffSerial : 0u,
			.bAccessedEarly = EnumHasAnyFlags(Flags, ERDGEarlyAsyncComputePoolFlags::AccessedEarly)
		};
	}

	inline ERDGEarlyAsyncComputePoolFlags ReadEarlyAsyncComputePoolFlags(const FRDGEarlyAsyncComputePoolState& PoolState)
	{
		ERDGEarlyAsyncComputePoolFlags Flags = ERDGEarlyAsyncComputePoolFlags::None;

		if (IsHandedOff(PoolState))
		{
			Flags |= ERDGEarlyAsyncComputePoolFlags::HandedOff;
		}

		if (PoolState.bAccessedEarly)
		{
			Flags |= ERDGEarlyAsyncComputePoolFlags::AccessedEarly;
		}

		return Flags;
	}

	/**
	 * Called when a graph is created. Graphs that don't track handoffs may access handed off allocations, so disabling invalidates them.
	 * Pool calls on other threads read the state, so it's only written when it changes.
	 */
	inline void SetEarlyAsyncComputeHandoffsEnabled(bool bEnabled)
	{
		if (GEarlyAsyncComputeHandoffsEnabled == bEnabled)
		{
			return;
		}

		if (!bEnabled)
		{
			constexpr uint32 MaxHandoffSerial = (1u << 31) - 1;
			GEarlyAsyncComputeHandoffSerial = GEarlyAsyncComputeHandoffSerial % MaxHandoffSerial + 1;
		}

		GEarlyAsyncComputeHandoffsEnabled = bEnabled;
	}

	/** Whether a pooled resource released with ReleaseFences can be acquired with AcquireFences. */
	inline bool IsPooledResourceFree(const TOptional<FRHITransientAllocationFences>& ReleaseFences, const FRDGEarlyAsyncComputePoolState& PoolState, const FRHITransientAllocationFences& AcquireFences, bool bOverlapsPreviousGraph)
	{
		if (!ReleaseFences || FRHITransientAllocationFences::Contains(*ReleaseFences, AcquireFences))
		{
			return false;
		}

		// A resource released by an earlier graph keeps its last state, which work overlapping the previous graph can only rely on after a handoff.
		const bool bReleasedInGraph = ReleaseFences->GetPipelines() != ERHIPipeline::None;
		return !bOverlapsPreviousGraph || bReleasedInGraph || IsHandedOff(PoolState);
	}
}

class FRDGBufferPool : public FRenderResource
{
public:
	FRDGBufferPool() = default;

	/** Call once per frame to trim elements from the pool. */
	RENDERCORE_API void TickPoolElements();

	RENDERCORE_API TRefCountPtr<FRDGPooledBuffer> FindFreeBuffer(FRHICommandListBase& RHICmdList, const FRDGBufferDesc& Desc, const TCHAR* InDebugName, ERDGPooledBufferAlignment Alignment = ERDGPooledBufferAlignment::Page);

	TRefCountPtr<FRDGPooledBuffer> FindFreeBuffer(const FRDGBufferDesc& Desc, const TCHAR* InDebugName, ERDGPooledBufferAlignment Alignment = ERDGPooledBufferAlignment::Page)
	{
		return FindFreeBuffer(FRHICommandListImmediate::Get(), Desc, InDebugName, Alignment);
	}

	RENDERCORE_API void DumpMemoryUsage(FOutputDevice& OutputDevice);

private:
	RENDERCORE_API void ReleaseRHI() override;

	FRDGPooledBuffer* CreateBuffer(FRHICommandListBase& RHICmdList, const FRDGBufferDesc& Desc, uint32 DescHash, const TCHAR* InDebugName, ERDGEarlyAsyncComputePoolFlags PoolFlags);

	template <typename T>
	TRefCountPtr<FRDGPooledBuffer> FindOrCreateBuffer(FRHICommandListBase& RHICmdList, const FRDGBufferDesc& Desc, const TCHAR* InDebugName, ERDGPooledBufferAlignment Alignment, T&& Predicate, ERDGEarlyAsyncComputePoolFlags NewBufferPoolFlags);

	/** Graphs may reuse handed off buffers. With bOverlapsPreviousGraph, only reuses those, so work overlapping earlier graphs may write them. */
	TRefCountPtr<FRDGPooledBuffer> FindFreeBuffer(FRHICommandListBase& RHICmdList, const FRDGBufferDesc& Desc, const TCHAR* InDebugName, ERDGPooledBufferAlignment Alignment, bool bOverlapsPreviousGraph);

	FRDGPooledBuffer* ScheduleAllocation(
		FRHICommandListBase& RHICmdList,
		const FRDGBufferDesc& Desc,
		const TCHAR* Name,
		ERDGPooledBufferAlignment Alignment,
		const FRHITransientAllocationFences& Fences,
		bool bOverlapsPreviousGraph);

	void ScheduleDeallocation(FRDGPooledBuffer* PooledBuffer, const FRHITransientAllocationFences& Fences);

	void FinishSchedule(FRHICommandListBase& RHICmdList, FRDGPooledBuffer* PooledBuffer);

	template <typename T>
	FRDGPooledBuffer* TryFindPooledBuffer(const FRDGBufferDesc& Desc, uint32 DescHash, T&& Predicate);

	FRDGPooledBuffer* TryFindPooledBuffer(const FRDGBufferDesc& Desc, uint32 DescHash)
	{
		return TryFindPooledBuffer(Desc, DescHash, [](FRDGPooledBuffer*) { return true; });
	}

	mutable UE::FRecursiveMutex Mutex;

	/** Elements can be 0, we compact the buffer later. */
	TArray<TRefCountPtr<FRDGPooledBuffer>> AllocatedBuffers;
	TArray<uint32> AllocatedBufferHashes;

	/** Buffers early async compute work wanted that a graph released after its handoff. The next graph with a handoff hands them off. */
	TArray<TRefCountPtr<FRDGPooledBuffer>> PendingHandoffBuffers;

	uint32 FrameCounter = 0;

	friend class FRDGBuilder;
};

/** The global render targets for easy shading. */
extern RENDERCORE_API TGlobalResource<FRDGBufferPool> GRenderGraphResourcePool;

enum class ERDGTransientResourceLifetimeState
{
	Deallocated,
	Allocated,
	PendingDeallocation
};

class FRDGTransientRenderTarget final : public IPooledRenderTarget
{
public:
	uint32 AddRef() const override;
	uint32 Release() override;
	uint32 GetRefCount() const override { return RefCount; }

	bool IsFree() const override { return false; }
	bool IsTracked() const override { return true; }
	uint32 ComputeMemorySize() const override { return 0; }

	const FPooledRenderTargetDesc& GetDesc() const override { return Desc; }

	FRHITransientTexture* GetTransientTexture() const override
	{
		check(LifetimeState == ERDGTransientResourceLifetimeState::Allocated);
		return Texture;
	}

	void Reset()
	{
		Texture = nullptr;
		RenderTargetItem.ShaderResourceTexture = nullptr;
		RenderTargetItem.TargetableTexture = nullptr;
	}

private:
	FRDGTransientRenderTarget() = default;

	FRHITransientTexture* Texture;
	FPooledRenderTargetDesc Desc;
	ERDGTransientResourceLifetimeState LifetimeState;
	mutable int32 RefCount = 0;

	friend class FRDGTransientResourceAllocator;
};

class FRDGTransientResourceAllocator : public FRenderResource
{
public:
	IRHITransientResourceAllocator* Get() { return Allocator; }

	TRefCountPtr<FRDGTransientRenderTarget> AllocateRenderTarget(FRHITransientTexture* Texture);

	void Release(TRefCountPtr<FRDGTransientRenderTarget>&& RenderTarget, const FRHITransientAllocationFences& Fences);

	void ReleasePendingDeallocations();

	bool IsValid() const { return Allocator != nullptr; }

private:
	void InitRHI(FRHICommandListBase& RHICmdList) override;
	void ReleaseRHI() override;

	void AddPendingDeallocation(FRDGTransientRenderTarget* RenderTarget);

	IRHITransientResourceAllocator* Allocator = nullptr;

	FCriticalSection CS;
	TArray<FRDGTransientRenderTarget*> FreeList;
	TArray<FRDGTransientRenderTarget*> PendingDeallocationList;
	TArray<FRDGTransientRenderTarget*> DeallocatedList;

	friend class FRDGTransientRenderTarget;
};

extern RENDERCORE_API TGlobalResource<FRDGTransientResourceAllocator, FRenderResource::EInitPhase::Pre> GRDGTransientResourceAllocator;
