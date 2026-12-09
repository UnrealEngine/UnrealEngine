// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Queue.h"
#include "RenderGraphResources.h"
#include "Tasks/Task.h"

class FRDGBuilder;

class FNiagaraGpuReadbackManager
{
public:
	typedef TFunction<void(TConstArrayView<TPair<void*, uint32>>)> FCompletionCallback;

protected:
	struct FPendingReadback
	{
		TArray<TPair<FStagingBufferRHIRef, uint32>, TInlineAllocator<1>>	StagingBuffers;
		FGPUFenceRHIRef														Fence;
		FCompletionCallback													Callback;
		UE::Tasks::FTask													RecordTask;
	};

public:
	struct FRDGBufferRequest
	{
		FRDGBufferRequest() {}
		FRDGBufferRequest(FRDGBufferRef InBuffer, uint32 InOffset, uint32 InSize) : Buffer(InBuffer), Offset(InOffset), Size(InSize) {}

		FRDGBufferRef	Buffer = nullptr;
		uint32			Offset = 0;
		uint32			Size = 0;
	};

	struct FBufferRequest
	{
		FBufferRequest() {}
		FBufferRequest(FRHIBuffer* InBuffer, uint32 InOffset, uint32 InSize) : Buffer(InBuffer), Offset(InOffset), Size(InSize) {}

		FRHIBuffer*	Buffer = nullptr;
		uint32		Offset = 0;
		uint32		Size = 0;
	};

public:
	NIAGARA_API FNiagaraGpuReadbackManager();
	NIAGARA_API ~FNiagaraGpuReadbackManager();

	// Tick call which polls for completed readbacks
	NIAGARA_API void Tick(FRHICommandListImmediate& RHICmdList);
	
private:
	// Internal tick impl
	void TickInternal(FRHICommandListImmediate& RHICmdList, bool bAssumeGpuIdle);

public:
	// Wait for all pending readbacks to complete
	NIAGARA_API void WaitCompletion(FRHICommandListImmediate& RHICmdList);

	// Enqueue a readback of a single buffer
	NIAGARA_API void EnqueueReadback(FRDGBuilder& GraphBuilder, FRDGBufferRef Buffer, FCompletionCallback Callback);
	NIAGARA_API void EnqueueReadback(FRDGBuilder& GraphBuilder, FRDGBufferRef Buffer, uint32 Offset, uint32 NumBytes, FCompletionCallback Callback);

	// Enqueue a readback of multiple buffers
	NIAGARA_API void EnqueueReadbacks(FRDGBuilder& GraphBuilder, TConstArrayView<FRDGBufferRef> Buffers, FCompletionCallback Callback);
	NIAGARA_API void EnqueueReadbacks(FRDGBuilder& GraphBuilder, TConstArrayView<FRDGBufferRequest> BufferRequest, FCompletionCallback Callback);

	/**
	 * Enqueue a readback of non graph buffers, recorded by a pass of GraphBuilder between TransitionsBefore and TransitionsAfter.
	 * The requested buffers must stay alive until the graph has executed.
	 */
	NIAGARA_API void EnqueueReadbacks(FRDGBuilder& GraphBuilder, FRDGEventName&& PassName, TConstArrayView<FBufferRequest> BufferRequests, TConstArrayView<FRHITransitionInfo> TransitionsBefore, TConstArrayView<FRHITransitionInfo> TransitionsAfter, FCompletionCallback Callback);

	// Enqueue a readback recorded on RHICmdList now, render thread only
	NIAGARA_API void EnqueueReadback(FRHICommandList& RHICmdList, FRHIBuffer* Buffer, FCompletionCallback Callback);
	NIAGARA_API void EnqueueReadback(FRHICommandList& RHICmdList, FRHIBuffer* Buffer, uint32 Offset, uint32 NumBytes, FCompletionCallback Callback);
	NIAGARA_API void EnqueueReadbacks(FRHICommandList& RHICmdList, TConstArrayView<FRHIBuffer*> Buffers, FCompletionCallback Callback);
	NIAGARA_API void EnqueueReadbacks(FRHICommandList& RHICmdList, TConstArrayView<FBufferRequest> BufferRequest, FCompletionCallback Callback);

private:
	void EnqueueAfterExecute(FRDGBuilder& GraphBuilder, FPendingReadback&& Readback);

	TQueue<FPendingReadback> PendingReadbacks;

	static const FName FenceName;
};
