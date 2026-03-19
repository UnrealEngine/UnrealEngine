// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RenderTracing.h"

#if UE_RENDER_TRACING_ENABLED

class IRHIComputeContext;
class FD3D12ContextCommon;
class FD3D12Queue;
struct FD3D12Payload;
class FD3D12SyncPoint;
struct ID3D12CommandList;
struct ID3D12Fence;

namespace RenderTracing
{

void D3D12AssociateContext(const FD3D12ContextCommon* D3D12Context, const IRHIComputeContext* RHIContext);
void D3D12PayloadCreated(const FD3D12Payload* Payload, const FD3D12Queue& Queue);
void D3D12AddPayload(const FD3D12ContextCommon* D3D12Context, const FD3D12Payload* Payload);
void D3D12OpenCommandList(const FD3D12Payload* Payload, const ID3D12CommandList* D3D12CmdList);
void D3D12CloseCommandList(const FD3D12Payload* Payload, const ID3D12CommandList* D3D12CmdList);
void D3D12WaitSyncPoint(const FD3D12Payload* Payload, const FD3D12SyncPoint* SyncPoint);
void D3D12SignalSyncPoint(const FD3D12Payload* Payload, const FD3D12SyncPoint* SyncPoint);
void D3D12WaitManualFence(const FD3D12Payload* Payload, const ID3D12Fence* Fence, uint64 Value);
void D3D12SignalManualFence(const FD3D12Payload* Payload, const ID3D12Fence* Fence, uint64 Value);

void D3D12ProcessSubmissionQueueEnter();
void D3D12SubmitYieldOnUnresolvedSyncPoint(const FD3D12Queue& Queue, const FD3D12Payload* Payload, const FD3D12SyncPoint* SyncPoint);
void D3D12SubmitYieldOnUnresolvedManualFence(const FD3D12Queue& Queue, const FD3D12Payload* Payload, const ID3D12Fence* Fence, uint64 Value);
void D3D12SubmitWaitQueueFence(const FD3D12Payload* Payload, const FD3D12Queue& ExecutingQueue, const FD3D12Queue& WaitOnQueue, uint64 Value);
void D3D12SubmitWaitManualFence(const FD3D12Payload* Payload, const FD3D12Queue& ExecutingQueue, const ID3D12Fence* Fence, uint64 Value);
void D3D12SubmitPlatformCommandLists(const FD3D12Queue& Queue, TConstArrayView<FD3D12Payload*> Payloads, TConstArrayView<ID3D12CommandList*> CmdLists);
void D3D12SubmitSignalManualFence(const FD3D12Payload* Payload, const FD3D12Queue& Queue, const ID3D12Fence* Fence, uint64 Value);
void D3D12SubmitSignalQueueFence(const FD3D12Payload* Payload, const FD3D12Queue& Queue, uint64 Value);
void D3D12SubmitResolveSyncPoint(const FD3D12Queue& Queue, const FD3D12Payload* Payload, const FD3D12SyncPoint* SyncPoint, uint64 Value);
void D3D12ProcessSubmissionQueueExit(uint8 Status);

void D3D12ProcessInterruptQueueEnter();
void D3D12InterruptQueueFenceSignaled(const FD3D12Queue& Queue, FD3D12Payload* PendingPayload, uint64 CurrentFenceValue, uint64 LastCPUSignaledFenceValue);
void D3D12ProcessInterruptQueueExit(uint8 Status);

}

#endif
