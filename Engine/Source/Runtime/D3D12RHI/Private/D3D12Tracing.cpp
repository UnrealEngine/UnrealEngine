// Copyright Epic Games, Inc. All Rights Reserved.

#include "D3D12Tracing.h"
#include "Trace/Trace.inl"
#include "HAL/PlatformTime.h"
#include "D3D12Device.h"
#include "D3D12Submission.h"

#if UE_RENDER_TRACING_ENABLED

RENDER_TRACE_EVENT_BEGIN(D3D12AssociateContext, Important | NoSync)
	UE_TRACE_EVENT_FIELD(uint64, PlatformContextID)
	UE_TRACE_EVENT_FIELD(uint64, RHIContextID)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(D3D12PayloadCreated)
	UE_TRACE_EVENT_FIELD(uint64, PayloadID)
	UE_TRACE_EVENT_FIELD(uint8, Queue)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(D3D12AddPayload)
	UE_TRACE_EVENT_FIELD(uint64, PlatformContextID)
	UE_TRACE_EVENT_FIELD(uint64, PayloadID)
UE_TRACE_EVENT_END()

enum ED3D12CommandListOpType
{
	D3D12CommandListOp_Open = 0,
	D3D12CommandListOp_Close = 1
};

RENDER_TRACE_EVENT_BEGIN(D3D12CommandListOp)
	UE_TRACE_EVENT_FIELD(uint64, PayloadID)
	UE_TRACE_EVENT_FIELD(uint64, D3D12CmdListID)
	UE_TRACE_EVENT_FIELD(uint8, Op)
UE_TRACE_EVENT_END()

enum ED3D12FenceOpType
{
	D3D12FenceOp_Wait = 0,
	D3D12FenceOp_Signal = 1
};

RENDER_TRACE_EVENT_BEGIN(D3D12SyncPointOp)
	UE_TRACE_EVENT_FIELD(uint64, PayloadID)
	UE_TRACE_EVENT_FIELD(uint64, SyncPointID)
	UE_TRACE_EVENT_FIELD(uint8, SyncPointType)
	UE_TRACE_EVENT_FIELD(uint8, Op)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(D3D12ManualFenceOp)
	UE_TRACE_EVENT_FIELD(uint64, PayloadID)
	UE_TRACE_EVENT_FIELD(uint64, FenceID)
	UE_TRACE_EVENT_FIELD(uint64, FenceVal)
	UE_TRACE_EVENT_FIELD(uint8, Op)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(D3D12ProcessSubmissionQueueEnter)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(D3D12SubmitYieldOnUnresolvedSyncPoint)
	UE_TRACE_EVENT_FIELD(uint8, Queue)
	UE_TRACE_EVENT_FIELD(uint64, PayloadID)
	UE_TRACE_EVENT_FIELD(uint64, SyncPointID)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(D3D12SubmitYieldOnUnresolvedManualFence)
	UE_TRACE_EVENT_FIELD(uint8, Queue)
	UE_TRACE_EVENT_FIELD(uint64, PayloadID)
	UE_TRACE_EVENT_FIELD(uint64, FenceID)
	UE_TRACE_EVENT_FIELD(uint64, FenceValue)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(D3D12SubmitWaitQueueFence)
	UE_TRACE_EVENT_FIELD(uint64, PayloadID)
	UE_TRACE_EVENT_FIELD(uint8, ExecutingQueue)
	UE_TRACE_EVENT_FIELD(uint8, WaitOnQueue)
	UE_TRACE_EVENT_FIELD(uint64, Value)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(D3D12SubmitWaitManualFence)
	UE_TRACE_EVENT_FIELD(uint64, PayloadID)
	UE_TRACE_EVENT_FIELD(uint8, ExecutingQueue)
	UE_TRACE_EVENT_FIELD(uint64, FenceID)
	UE_TRACE_EVENT_FIELD(uint64, Value)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(D3D12SubmitPlatformCommandLists)
	UE_TRACE_EVENT_FIELD(uint8, Queue)
	UE_TRACE_EVENT_FIELD(uint64[], PayloadIDs)
	UE_TRACE_EVENT_FIELD(uint64[], CmdListIDs)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(D3D12SubmitSignalManualFence)
	UE_TRACE_EVENT_FIELD(uint64, PayloadID)
	UE_TRACE_EVENT_FIELD(uint8, Queue)
	UE_TRACE_EVENT_FIELD(uint64, FenceID)
	UE_TRACE_EVENT_FIELD(uint64, Value)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(D3D12SubmitSignalQueueFence)
	UE_TRACE_EVENT_FIELD(uint64, PayloadID)
	UE_TRACE_EVENT_FIELD(uint8, Queue)
	UE_TRACE_EVENT_FIELD(uint64, Value)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(D3D12SubmitResolveSyncPoint)
	UE_TRACE_EVENT_FIELD(uint8, Queue)
	UE_TRACE_EVENT_FIELD(uint64, PayloadID)
	UE_TRACE_EVENT_FIELD(uint64, SyncPointID)
	UE_TRACE_EVENT_FIELD(uint64, Value)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(D3D12ProcessSubmissionQueueExit)
	UE_TRACE_EVENT_FIELD(uint8, Status)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(D3D12ProcessInterruptQueueEnter)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(D3D12InterruptQueueFenceSignaled)
	UE_TRACE_EVENT_FIELD(uint8, Queue)
	UE_TRACE_EVENT_FIELD(uint64, PendingPayloadID)
	UE_TRACE_EVENT_FIELD(uint64, CurrentFenceValue)
	UE_TRACE_EVENT_FIELD(uint64, LastCPUSignaledFenceValue)
UE_TRACE_EVENT_END()

RENDER_TRACE_EVENT_BEGIN(D3D12ProcessInterruptQueueExit)
	UE_TRACE_EVENT_FIELD(uint8, Status)
UE_TRACE_EVENT_END()

namespace RenderTracing
{

static uint8 GetRenderTraceQueueIndex(const FD3D12Queue& Queue)
{
	// No mGPU support for now, and only one queue per type.
	switch (Queue.QueueType)
	{
	case ED3D12QueueType::Direct: return 0;
	case ED3D12QueueType::Async: return 1;
	case ED3D12QueueType::Copy: return 2;
	default: checkNoEntry(); return 0;
	}
}

void D3D12AssociateContext(const FD3D12ContextCommon* D3D12Context, const IRHIComputeContext* RHIContext)
{
	if (!IsEnabled(ERenderTracingChannels::RHISubmission))
	{
		return;
	}

	RENDER_TRACE_LOG(D3D12AssociateContext)
		<< RENDER_TRACE_VALUE(D3D12AssociateContext, PlatformContextID, reinterpret_cast<uintptr_t>(D3D12Context))
		<< RENDER_TRACE_VALUE(D3D12AssociateContext, RHIContextID, reinterpret_cast<uintptr_t>(RHIContext));
}

void D3D12PayloadCreated(const FD3D12Payload* Payload, const FD3D12Queue& Queue)
{
	if (!IsEnabled(ERenderTracingChannels::RHISubmission))
	{
		return;
	}

	RENDER_TRACE_LOG(D3D12PayloadCreated)
		<< RENDER_TRACE_VALUE(D3D12PayloadCreated, PayloadID, reinterpret_cast<uintptr_t>(Payload))
		<< RENDER_TRACE_VALUE(D3D12PayloadCreated, Queue, GetRenderTraceQueueIndex(Queue));
}

void D3D12AddPayload(const FD3D12ContextCommon* D3D12Context, const FD3D12Payload* Payload)
{
	if (!IsEnabled(ERenderTracingChannels::RHISubmission))
	{
		return;
	}

	RENDER_TRACE_LOG(D3D12AddPayload)
		<< RENDER_TRACE_VALUE(D3D12AddPayload, PlatformContextID, reinterpret_cast<uintptr_t>(D3D12Context))
		<< RENDER_TRACE_VALUE(D3D12AddPayload, PayloadID, reinterpret_cast<uintptr_t>(Payload));
}

static void D3D12CommandListOp(const FD3D12Payload* Payload, const ID3D12CommandList* D3D12CmdList, ED3D12CommandListOpType OpType)
{
	if (!IsEnabled(ERenderTracingChannels::RHISubmission))
	{
		return;
	}

	RENDER_TRACE_LOG(D3D12CommandListOp)
		<< RENDER_TRACE_VALUE(D3D12CommandListOp, PayloadID, reinterpret_cast<uintptr_t>(Payload))
		<< RENDER_TRACE_VALUE(D3D12CommandListOp, D3D12CmdListID, reinterpret_cast<uintptr_t>(D3D12CmdList))
		<< RENDER_TRACE_VALUE(D3D12CommandListOp, Op, OpType);
}

void D3D12OpenCommandList(const FD3D12Payload* Payload, const ID3D12CommandList* D3D12CmdList)
{
	D3D12CommandListOp(Payload, D3D12CmdList, D3D12CommandListOp_Open);
}

void D3D12CloseCommandList(const FD3D12Payload* Payload, const ID3D12CommandList* D3D12CmdList)
{
	D3D12CommandListOp(Payload, D3D12CmdList, D3D12CommandListOp_Close);
}

static void D3D12SyncPointOp(const FD3D12Payload* Payload, const FD3D12SyncPoint* SyncPoint, ED3D12FenceOpType OpType)
{
	if (!IsEnabled(ERenderTracingChannels::RHISubmission))
	{
		return;
	}

	RENDER_TRACE_LOG(D3D12SyncPointOp)
		<< RENDER_TRACE_VALUE(D3D12SyncPointOp, PayloadID, reinterpret_cast<uintptr_t>(Payload))
		<< RENDER_TRACE_VALUE(D3D12SyncPointOp, SyncPointID, reinterpret_cast<uintptr_t>(SyncPoint))
		<< RENDER_TRACE_VALUE(D3D12SyncPointOp, SyncPointType, static_cast<uint8>(SyncPoint->GetType()))
		<< RENDER_TRACE_VALUE(D3D12SyncPointOp, Op, OpType);
}

void D3D12WaitSyncPoint(const FD3D12Payload* Payload, const FD3D12SyncPoint* SyncPoint)
{
	D3D12SyncPointOp(Payload, SyncPoint, D3D12FenceOp_Wait);
}

void D3D12SignalSyncPoint(const FD3D12Payload* Payload, const FD3D12SyncPoint* SyncPoint)
{
	D3D12SyncPointOp(Payload, SyncPoint, D3D12FenceOp_Signal);
}

static void D3D12ManualFenceOp(const FD3D12Payload* Payload, const ID3D12Fence* Fence, uint64 Value, ED3D12FenceOpType OpType)
{
	if (!IsEnabled(ERenderTracingChannels::RHISubmission))
	{
		return;
	}

	RENDER_TRACE_LOG(D3D12ManualFenceOp)
		<< RENDER_TRACE_VALUE(D3D12ManualFenceOp, PayloadID, reinterpret_cast<uintptr_t>(Payload))
		<< RENDER_TRACE_VALUE(D3D12ManualFenceOp, FenceID, reinterpret_cast<uintptr_t>(Fence))
		<< RENDER_TRACE_VALUE(D3D12ManualFenceOp, FenceVal, Value)
		<< RENDER_TRACE_VALUE(D3D12ManualFenceOp, Op, OpType);
}

void D3D12WaitManualFence(const FD3D12Payload* Payload, const ID3D12Fence* Fence, uint64 Value)
{
	D3D12ManualFenceOp(Payload, Fence, Value, D3D12FenceOp_Wait);
}

void D3D12SignalManualFence(const FD3D12Payload* Payload, const ID3D12Fence* Fence, uint64 Value)
{
	D3D12ManualFenceOp(Payload, Fence, Value, D3D12FenceOp_Signal);
}

void D3D12ProcessSubmissionQueueEnter()
{
	if (!IsEnabled(ERenderTracingChannels::RHISubmission))
	{
		return;
	}

	RENDER_TRACE_LOG(D3D12ProcessSubmissionQueueEnter);
}

void D3D12SubmitYieldOnUnresolvedSyncPoint(const FD3D12Queue& Queue, const FD3D12Payload* Payload, const FD3D12SyncPoint* SyncPoint)
{
	if (!IsEnabled(ERenderTracingChannels::RHISubmission))
	{
		return;
	}

	RENDER_TRACE_LOG(D3D12SubmitYieldOnUnresolvedSyncPoint)
		<< RENDER_TRACE_VALUE(D3D12SubmitYieldOnUnresolvedSyncPoint, Queue, GetRenderTraceQueueIndex(Queue))
		<< RENDER_TRACE_VALUE(D3D12SubmitYieldOnUnresolvedSyncPoint, PayloadID, reinterpret_cast<uintptr_t>(Payload))
		<< RENDER_TRACE_VALUE(D3D12SubmitYieldOnUnresolvedSyncPoint, SyncPointID, reinterpret_cast<uintptr_t>(SyncPoint));
}

void D3D12SubmitYieldOnUnresolvedManualFence(const FD3D12Queue& Queue, const FD3D12Payload* Payload, const ID3D12Fence* Fence, uint64 Value)
{
	if (!IsEnabled(ERenderTracingChannels::RHISubmission))
	{
		return;
	}

	RENDER_TRACE_LOG(D3D12SubmitYieldOnUnresolvedManualFence)
		<< RENDER_TRACE_VALUE(D3D12SubmitYieldOnUnresolvedManualFence, Queue, GetRenderTraceQueueIndex(Queue))
		<< RENDER_TRACE_VALUE(D3D12SubmitYieldOnUnresolvedManualFence, PayloadID, reinterpret_cast<uintptr_t>(Payload))
		<< RENDER_TRACE_VALUE(D3D12SubmitYieldOnUnresolvedManualFence, FenceID, reinterpret_cast<uintptr_t>(Fence))
		<< RENDER_TRACE_VALUE(D3D12SubmitYieldOnUnresolvedManualFence, FenceValue, Value);
}

void D3D12SubmitWaitQueueFence(const FD3D12Payload* Payload, const FD3D12Queue& ExecutingQueue, const FD3D12Queue& WaitOnQueue, uint64 Value)
{
	if (!IsEnabled(ERenderTracingChannels::RHISubmission))
	{
		return;
	}

	RENDER_TRACE_LOG(D3D12SubmitWaitQueueFence)
		<< RENDER_TRACE_VALUE(D3D12SubmitWaitQueueFence, PayloadID, reinterpret_cast<uintptr_t>(Payload))
		<< RENDER_TRACE_VALUE(D3D12SubmitWaitQueueFence, ExecutingQueue, GetRenderTraceQueueIndex(ExecutingQueue))
		<< RENDER_TRACE_VALUE(D3D12SubmitWaitQueueFence, WaitOnQueue, GetRenderTraceQueueIndex(WaitOnQueue))
		<< RENDER_TRACE_VALUE(D3D12SubmitWaitQueueFence, Value, Value);
}

void D3D12SubmitWaitManualFence(const FD3D12Payload* Payload, const FD3D12Queue& ExecutingQueue, const ID3D12Fence* Fence, uint64 Value)
{
	if (!IsEnabled(ERenderTracingChannels::RHISubmission))
	{
		return;
	}

	RENDER_TRACE_LOG(D3D12SubmitWaitManualFence)
		<< RENDER_TRACE_VALUE(D3D12SubmitWaitManualFence, PayloadID, reinterpret_cast<uintptr_t>(Payload))
		<< RENDER_TRACE_VALUE(D3D12SubmitWaitManualFence, ExecutingQueue, GetRenderTraceQueueIndex(ExecutingQueue))
		<< RENDER_TRACE_VALUE(D3D12SubmitWaitManualFence, FenceID, reinterpret_cast<uintptr_t>(Fence))
		<< RENDER_TRACE_VALUE(D3D12SubmitWaitManualFence, Value, Value);
}

void D3D12SubmitPlatformCommandLists(const FD3D12Queue& Queue, TConstArrayView<FD3D12Payload*> Payloads, TConstArrayView<ID3D12CommandList*> CmdLists)
{
	if (!IsEnabled(ERenderTracingChannels::RHISubmission))
	{
		return;
	}

	RENDER_TRACE_LOG(D3D12SubmitPlatformCommandLists)
		<< RENDER_TRACE_VALUE(D3D12SubmitPlatformCommandLists, Queue, GetRenderTraceQueueIndex(Queue))
		<< RENDER_TRACE_ARRAY_VALUE(D3D12SubmitPlatformCommandLists, PayloadIDs, Payloads, uint64)
		<< RENDER_TRACE_ARRAY_VALUE(D3D12SubmitPlatformCommandLists, CmdListIDs, CmdLists, uint64);
}

void D3D12SubmitSignalManualFence(const FD3D12Payload* Payload, const FD3D12Queue& Queue, const ID3D12Fence* Fence, uint64 Value)
{
	if (!IsEnabled(ERenderTracingChannels::RHISubmission))
	{
		return;
	}

	RENDER_TRACE_LOG(D3D12SubmitSignalManualFence)
		<< RENDER_TRACE_VALUE(D3D12SubmitSignalManualFence, PayloadID, reinterpret_cast<uintptr_t>(Payload))
		<< RENDER_TRACE_VALUE(D3D12SubmitSignalManualFence, Queue, GetRenderTraceQueueIndex(Queue))
		<< RENDER_TRACE_VALUE(D3D12SubmitSignalManualFence, FenceID, reinterpret_cast<uintptr_t>(Fence))
		<< RENDER_TRACE_VALUE(D3D12SubmitSignalManualFence, Value, Value);
}

void D3D12SubmitSignalQueueFence(const FD3D12Payload* Payload, const FD3D12Queue& Queue, uint64 Value)
{
	if (!IsEnabled(ERenderTracingChannels::RHISubmission))
	{
		return;
	}

	RENDER_TRACE_LOG(D3D12SubmitSignalQueueFence)
		<< RENDER_TRACE_VALUE(D3D12SubmitSignalQueueFence, PayloadID, reinterpret_cast<uintptr_t>(Payload))
		<< RENDER_TRACE_VALUE(D3D12SubmitSignalQueueFence, Queue, GetRenderTraceQueueIndex(Queue))
		<< RENDER_TRACE_VALUE(D3D12SubmitSignalQueueFence, Value, Value);
}

void D3D12SubmitResolveSyncPoint(const FD3D12Queue& Queue, const FD3D12Payload* Payload, const FD3D12SyncPoint* SyncPoint, uint64 Value)
{
	if (!IsEnabled(ERenderTracingChannels::RHISubmission))
	{
		return;
	}

	RENDER_TRACE_LOG(D3D12SubmitResolveSyncPoint)
		<< RENDER_TRACE_VALUE(D3D12SubmitResolveSyncPoint, Queue, GetRenderTraceQueueIndex(Queue))
		<< RENDER_TRACE_VALUE(D3D12SubmitResolveSyncPoint, PayloadID, reinterpret_cast<uintptr_t>(Payload))
		<< RENDER_TRACE_VALUE(D3D12SubmitResolveSyncPoint, SyncPointID, reinterpret_cast<uintptr_t>(SyncPoint))
		<< RENDER_TRACE_VALUE(D3D12SubmitResolveSyncPoint, Value, Value);
}

void D3D12ProcessSubmissionQueueExit(uint8 Status)
{
	if (!IsEnabled(ERenderTracingChannels::RHISubmission))
	{
		return;
	}

	RENDER_TRACE_LOG(D3D12ProcessSubmissionQueueExit)
		<< RENDER_TRACE_VALUE(D3D12ProcessSubmissionQueueExit, Status, Status);
}

void D3D12ProcessInterruptQueueEnter()
{
	if (!IsEnabled(ERenderTracingChannels::RHISubmission))
	{
		return;
	}

	RENDER_TRACE_LOG(D3D12ProcessInterruptQueueEnter);
}

void D3D12InterruptQueueFenceSignaled(const FD3D12Queue& Queue, FD3D12Payload* PendingPayload, uint64 CurrentFenceValue, uint64 LastCPUSignaledFenceValue)
{
	if (!IsEnabled(ERenderTracingChannels::RHISubmission))
	{
		return;
	}

	RENDER_TRACE_LOG(D3D12InterruptQueueFenceSignaled)
		<< RENDER_TRACE_VALUE(D3D12InterruptQueueFenceSignaled, Queue, GetRenderTraceQueueIndex(Queue))
		<< RENDER_TRACE_VALUE(D3D12InterruptQueueFenceSignaled, PendingPayloadID, reinterpret_cast<uintptr_t>(PendingPayload))
		<< RENDER_TRACE_VALUE(D3D12InterruptQueueFenceSignaled, CurrentFenceValue, CurrentFenceValue)
		<< RENDER_TRACE_VALUE(D3D12InterruptQueueFenceSignaled, LastCPUSignaledFenceValue, LastCPUSignaledFenceValue);
}

void D3D12ProcessInterruptQueueExit(uint8 Status)
{
	if (!IsEnabled(ERenderTracingChannels::RHISubmission))
	{
		return;
	}

	RENDER_TRACE_LOG(D3D12ProcessInterruptQueueExit)
		<< RENDER_TRACE_VALUE(D3D12ProcessInterruptQueueExit, Status, Status);
}

}
#endif
