// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "D3D12Residency.h"
#include "D3D12RHIPrivate.h"

#include "Async/UniqueLock.h"
#include "ProfilingDebugging/CsvProfiler.h"

#if ENABLE_RESIDENCY_MANAGEMENT

CSV_DEFINE_CATEGORY(D3D12Residency, true);

using namespace UE::RHICore::Residency;

FD3D12ResidencyTracker::FD3D12ResidencyTracker(FD3D12Device& InParent)
{
	if (!D3D12UseResidencyTracker())
	{
		return;
	}
	Parent = &InParent;
	Device = InParent.GetDevice();
	Device->QueryInterface(IID_PPV_ARGS(Device3.GetInitReference()));
	VERIFYD3D12RESULT(Device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(PagingFence.GetInitReference())));
	for (TRefCountPtr<ID3D12Fence>& Fence : TileMappingFences)
	{
		VERIFYD3D12RESULT(Device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(Fence.GetInitReference())));
	}
	// Queue fences first, then the tile-mapping fences.
	Tracker = MakeUnique<FResidencyTracker>(*this, NumQueueTypes + NumTileMappingSlots);
}

FPageableId FD3D12ResidencyTracker::BeginTracking(ID3D12Pageable* Pageable, uint64 Size, bool bCreatedResident)
{
	return Tracker ? Tracker->Register(FPageableDesc{ Pageable, Size, bCreatedResident }) : InvalidPageableId;
}

void FD3D12ResidencyTracker::EndTracking(FD3D12ResidencyHandle* Handle)
{
	if (Handle && Handle->PageableId != InvalidPageableId && Tracker)
	{
		Tracker->Unregister(Handle->PageableId);
		Handle->PageableId = InvalidPageableId;
	}
}

bool FD3D12ResidencyTracker::IsResident(FPageableId Id) const
{
	return !Tracker || Id == InvalidPageableId || Tracker->IsResident(Id);
}

bool FD3D12ResidencyTracker::UpdateCompletedFences()
{
	if (!Tracker || bDeviceRemoved)
	{
		return false;
	}

	for (uint32 Slot = 0; Slot < NumQueueTypes + NumTileMappingSlots; ++Slot)
	{
		ID3D12Fence* Fence = Slot < NumQueueTypes ? Parent->GetQueue((ED3D12QueueType)Slot).Fence.D3DFence.GetReference() : TileMappingFences[Slot - NumQueueTypes].GetReference();
		const uint64 Completed = Fence->GetCompletedValue();

		// A removed device reads every fence as complete and fails paging calls; stop touching residency.
		if (Completed == MAX_uint64)
		{
			bDeviceRemoved = true;
			return false;
		}
		Tracker->SetCompletedFenceValue(Slot, Completed);
	}
	return true;
}

void FD3D12ResidencyTracker::Tick()
{
	const double Now = FPlatformTime::Seconds();
	if (Now < NextTickTime.load(std::memory_order_relaxed))
	{
		return;
	}
	// Skip rather than stall: the holder is submitting or mapping tiles, and the next caller retries.
	UE::TDynamicUniqueLock Lock(TileMappingMutex, UE::DeferLock);
	if (!Lock.TryLock() || Now < NextTickTime.load(std::memory_order_relaxed))
	{
		return;
	}
	NextTickTime.store(Now + TickIntervalMs / 1000.0, std::memory_order_relaxed);
	checkf(!bInTileMapping, TEXT("Submit or residency tick inside a tile-mapping bracket; EndTileMapping was not called after BeginTileMapping."));
	if (UpdateCompletedFences())
	{
		Tracker->Tick();
	}
}

static constexpr double BytesToMB = 1.0 / (1024.0 * 1024.0);

void FD3D12ResidencyTracker::ReportStats(FResidencyStats& InOutGauges)
{
	if (!Tracker)
	{
		return;
	}

	const FResidencyStats Stats = Tracker->GetStats();
	InOutGauges.ResidentBytes += Stats.ResidentBytes;
	InOutGauges.EvictedBytes += Stats.EvictedBytes;
	InOutGauges.NumPageables += Stats.NumPageables;
	// EndFrame runs on the RHI thread and can land twice in one CSV frame, so only deltas accumulate.
	CSV_CUSTOM_STAT(D3D12Residency, PagedInMB, double(Stats.PagedInBytes - LastReportedStats.PagedInBytes) * BytesToMB, ECsvCustomStatOp::Accumulate);
	CSV_CUSTOM_STAT(D3D12Residency, TrimmedMB, double(Stats.TrimmedBytes - LastReportedStats.TrimmedBytes) * BytesToMB, ECsvCustomStatOp::Accumulate);
	CSV_CUSTOM_STAT(D3D12Residency, OverBudget, double(Stats.NumOverBudget - LastReportedStats.NumOverBudget), ECsvCustomStatOp::Accumulate);
	LastReportedStats = Stats;
}

void FD3D12ResidencyTracker::ReportGauges(const FResidencyStats& Gauges)
{
	CSV_CUSTOM_STAT(D3D12Residency, ResidentMB, double(Gauges.ResidentBytes) * BytesToMB, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(D3D12Residency, EvictedMB, double(Gauges.EvictedBytes) * BytesToMB, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(D3D12Residency, Pageables, double(Gauges.NumPageables), ECsvCustomStatOp::Set);
}

void FD3D12ResidencyTracker::PrepareExecute(FD3D12Queue& Queue, TConstArrayView<FD3D12CommandList*> CommandLists, uint64 CompletionFenceValue)
{
	TArray<const FResidencySet*, TInlineAllocator<64>> Sets;
	for (const FD3D12CommandList* CommandList : CommandLists)
	{
		Sets.Add(CommandList->GetPageableSet());
	}

	UE::TUniqueLock Lock(TileMappingMutex);
	checkf(!bInTileMapping, TEXT("Submit or residency tick inside a tile-mapping bracket; EndTileMapping was not called after BeginTileMapping."));
	Prepare(Queue.D3DCommandQueue, (uint32)Queue.QueueType, CompletionFenceValue, Sets);
}

void FD3D12ResidencyTracker::Prepare(ID3D12CommandQueue* D3DCommandQueue, uint32 TrackerQueue, uint64 FenceValue, TConstArrayView<const FResidencySet*> Sets)
{
	if (!UpdateCompletedFences())
	{
		return;
	}
	if (const uint64 WaitValue = Tracker->Prepare(TrackerQueue, Sets, FenceValue); WaitValue != NoPagingWait)
	{
		VERIFYD3D12RESULT(D3DCommandQueue->Wait(PagingFence, WaitValue));
	}
}

uint32 FD3D12ResidencyTracker::GetTileMappingSlot(ID3D12CommandQueue* D3DCommandQueue) const
{
	// FD3D12Device::TileMappingQueue is the Direct queue, so it maps to that slot.
	for (uint32 QueueType = 0; QueueType < NumQueueTypes; ++QueueType)
	{
		if (Parent->GetQueue((ED3D12QueueType)QueueType).D3DCommandQueue == D3DCommandQueue)
		{
			return QueueType;
		}
	}
	// Sharing another queue's slot would signal its tile-mapping fence out of order.
	UE_LOGF(LogD3D12RHI, Fatal, "Queue %p is not one of this device's command queues.", D3DCommandQueue);
	return 0;
}

void FD3D12ResidencyTracker::BeginTileMapping(ID3D12CommandQueue* D3DCommandQueue, TConstArrayView<FD3D12ResidencyHandle*> Handles)
{
	// Decommits have nothing to page in and signal no fence, so they don't block submits.
	if (!Tracker || Handles.IsEmpty())
	{
		return;
	}
	// Stays locked until the matching EndTileMapping, so no other submit or tick runs during the commit.
	TileMappingMutex.Lock();
	checkf(!bInTileMapping, TEXT("BeginTileMapping called again before EndTileMapping; tile-mapping brackets can't nest."));
	bInTileMapping = true;

	TileMappingSet.Reset();
	for (const FD3D12ResidencyHandle* Handle : Handles)
	{
		TileMappingSet.Add(Handle->PageableId);
	}
	const FResidencySet* SetPtr = &TileMappingSet;

	// Used until the tile-mapping fence value EndTileMapping signals; the mutex held until then keeps that value fixed.
	const uint32 Slot = GetTileMappingSlot(D3DCommandQueue);
	Prepare(D3DCommandQueue, NumQueueTypes + Slot, TileMappingFenceValues[Slot] + 1, MakeArrayView(&SetPtr, 1));
}

void FD3D12ResidencyTracker::EndTileMapping(ID3D12CommandQueue* D3DCommandQueue, TConstArrayView<FD3D12ResidencyHandle*> Handles)
{
	if (!Tracker || Handles.IsEmpty())
	{
		return;
	}
	checkf(bInTileMapping, TEXT("EndTileMapping called without a matching BeginTileMapping."));

	// Signalled under TileMappingMutex, so each queue's tile-mapping fence values complete in order.
	const uint32 Slot = GetTileMappingSlot(D3DCommandQueue);
	VERIFYD3D12RESULT(D3DCommandQueue->Signal(TileMappingFences[Slot], ++TileMappingFenceValues[Slot]));
	bInTileMapping = false;
	TileMappingMutex.Unlock(); // Locked in BeginTileMapping.
}

TOptional<uint64> FD3D12ResidencyTracker::MakeResident(TConstArrayView<void*> Objects, uint64 TotalBytes, bool bAllowOverBudget)
{
	// The debug budget also simulates the OS refusing over-budget paging.
	if (GD3D12ResidencyDebugBudgetMB >= 0 && !bAllowOverBudget)
	{
		if (Tracker->GetStats().ResidentBytes + TotalBytes > (uint64(GD3D12ResidencyDebugBudgetMB) << 20))
		{
			return {};
		}
	}

	ID3D12Pageable* const* Pageables = reinterpret_cast<ID3D12Pageable* const*>(Objects.GetData());
	HRESULT Result;
	uint64 PagingValue = NoPagingWait;
	if (Device3)
	{
		const uint64 Value = LastPagingValue + 1;
		Result = Device3->EnqueueMakeResident(bAllowOverBudget ? D3D12_RESIDENCY_FLAG_NONE : D3D12_RESIDENCY_FLAG_DENY_OVERBUDGET, Objects.Num(), Pageables, PagingFence, Value);
		if (SUCCEEDED(Result))
		{
			LastPagingValue = Value;
			PagingValue = Value;
		}
	}
	else
	{
		Result = Device->MakeResident(Objects.Num(), Pageables);
	}

	if (Result == E_OUTOFMEMORY && !bAllowOverBudget)
	{
		return {};
	}
	VERIFYD3D12RESULT(Result);
	return PagingValue;
}

void FD3D12ResidencyTracker::Evict(TConstArrayView<void*> Objects)
{
	VERIFYD3D12RESULT(Device->Evict(Objects.Num(), reinterpret_cast<ID3D12Pageable* const*>(Objects.GetData())));
}

uint64 FD3D12ResidencyTracker::GetCompletedPagingValue() const
{
	return PagingFence->GetCompletedValue();
}

#endif // ENABLE_RESIDENCY_MANAGEMENT
