// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "D3D12CommandList.h"
#include "D3D12RHIPrivate.h"
#include "RHIValidation.h"

#if RHI_USE_RESOURCE_DEBUG_NAME
static std::atomic_int32_t GNextCommandListID{1};
#endif

void FD3D12CommandList::UpdateResidency(const FD3D12Resource* Resource)
{
#if ENABLE_RESIDENCY_MANAGEMENT
	if (D3D12UseResidencyTracker())
	{
		// Cross-GPU copies record the other GPU's resources here. Memory another GPU can reach is never tracked, so it can't be evicted.
		if (Resource->GetParentDevice() == Device)
		{
			if (Resource->NeedsDeferredResidencyUpdate())
			{
				State.DeferredResidencyUpdateSet.Add(Resource);
			}
			else
			{
				PageableSet->Add(Resource->GetRecordedPageableId());
			}
		}
		return;
	}

	if (Resource->NeedsDeferredResidencyUpdate())
	{
		State.DeferredResidencyUpdateSet.Add(Resource);
	}
	else
	{
		AddToResidencySet(Resource->GetResidencyHandles());
	}
#endif // ENABLE_RESIDENCY_MANAGEMENT
}

#if ENABLE_RESIDENCY_MANAGEMENT
FD3D12ResidencySet* FD3D12CommandList::FinalizeResidencySet()
{
	if (D3D12UseResidencyTracker())
	{
		for (const FD3D12Resource* Resource : State.DeferredResidencyUpdateSet)
		{
			AddToResidencySet(Resource->GetResidencyHandles());
		}
		return ResidencySet;
	}

	// Add the DeferredResidencyUpdateSet handles to the residency set now that they are known.
	// The residency set should be closed at this point, so we have to insert them through a custom function.
	// Note: DeferredResidencyUpdateSet resources each have their own heap, so we don't need to deduplicate their residency handles.

	for (const FD3D12Resource* Resource : State.DeferredResidencyUpdateSet)
	{
		for (FD3D12ResidencyHandle* Handle : Resource->GetResidencyHandles())
		{
			if (!D3DX12Residency::IsInitialized(Handle))
			{
				continue;
			}

#if DO_CHECK
			check(Device->GetGPUMask() == Handle->GPUObject->GetGPUMask());
#endif
			D3DX12Residency::InsertAfterClose(*ResidencySet, *Handle);
		}
	}

	return ResidencySet;
}

void FD3D12CommandList::AddToResidencySet(TConstArrayView<FD3D12ResidencyHandle*> ResidencyHandles)
{
	if (D3D12UseResidencyTracker())
	{
		for (const FD3D12ResidencyHandle* Handle : ResidencyHandles)
		{
			if (Handle->PageableId != UE::RHICore::Residency::InvalidPageableId)
			{
#if DO_CHECK
				checkf(Device->GetGPUMask() == Handle->GPUObject->GetGPUMask(), TEXT("Pageable %u belongs to GPU mask 0x%x, but this command list records for GPU mask 0x%x; IDs are per-device."),
					Handle->PageableId, Handle->GPUObject->GetGPUMask().GetNative(), Device->GetGPUMask().GetNative());
#endif // DO_CHECK
				PageableSet->Add(Handle->PageableId);
			}
		}
		return;
	}

	for (FD3D12ResidencyHandle* Handle : ResidencyHandles)
	{
		if (D3DX12Residency::IsInitialized(Handle))
		{
#if DO_CHECK
			check(Device->GetGPUMask() == Handle->GPUObject->GetGPUMask());
#endif
			D3DX12Residency::Insert(*ResidencySet, *Handle);
		}
	}
}
#endif // ENABLE_RESIDENCY_MANAGEMENT

void FD3D12ContextCommon::AddGlobalBarrier(
	ED3D12Access InD3D12AccessBefore,
	ED3D12Access InD3D12AccessAfter)
{
	Barriers->AddGlobalBarrier(*this, InD3D12AccessBefore, InD3D12AccessAfter);
}

void FD3D12ContextCommon::AddBarrier(
	const FD3D12Resource* pResource,
	ED3D12Access InD3D12AccessBefore,
	ED3D12Access InD3D12AccessAfter,
	uint32 Subresource)
{
	check(pResource);
	Barriers->AddBarrier(*this, pResource, InD3D12AccessBefore, InD3D12AccessAfter, Subresource);
	UpdateResidency(pResource);
}

void FD3D12ContextCommon::FlushResourceBarriers()
{
	Barriers->FlushIntoCommandList(GetCommandList(), QueryAllocator);
}

FD3D12CommandAllocator::FD3D12CommandAllocator(FD3D12Device* Device, ED3D12QueueType QueueType)
	: Device(Device)
	, QueueType(QueueType)
{
	VERIFYD3D12RESULT(Device->GetDevice()->CreateCommandAllocator(GetD3DCommandListType(QueueType), IID_PPV_ARGS(CommandAllocator.GetInitReference())));
	INC_DWORD_STAT(STAT_D3D12NumCommandAllocators);
}

FD3D12CommandAllocator::~FD3D12CommandAllocator()
{
	CommandAllocator.SafeRelease();
	DEC_DWORD_STAT(STAT_D3D12NumCommandAllocators);
}

void FD3D12CommandAllocator::Reset()
{
	VERIFYD3D12RESULT(CommandAllocator->Reset());
}

FD3D12CommandList::FD3D12CommandList(FD3D12CommandAllocator* CommandAllocator, FD3D12QueryAllocator* QueryAllocator)
	: Device      (CommandAllocator->Device)
	, QueueType   (CommandAllocator->QueueType)
	, ResidencySet(D3DX12Residency::CreateResidencySet(Device->GetResidencyManager()))
#if ENABLE_RESIDENCY_MANAGEMENT
	, PageableSet(D3D12UseResidencyTracker() ? MakeUnique<UE::RHICore::Residency::FResidencySet>() : nullptr)
#endif // ENABLE_RESIDENCY_MANAGEMENT
	, State       (CommandAllocator)
{
	switch (QueueType)
	{
	case ED3D12QueueType::Direct:
	case ED3D12QueueType::Async:
		VERIFYD3D12RESULT(Device->CreateCommandList(
			Device->GetGPUMask().GetNative(),
			GetD3DCommandListType(QueueType),
			*CommandAllocator,
			nullptr,
			IID_PPV_ARGS(Interfaces.GraphicsCommandList.GetInitReference())
		));
		Interfaces.CommandList = Interfaces.GraphicsCommandList;

		Interfaces.CommandList->QueryInterface(IID_PPV_ARGS(Interfaces.CopyCommandList.GetInitReference()));

		// Optionally obtain the versioned ID3D12GraphicsCommandList[0-9]+ interfaces, we don't check the HRESULT.
#if D3D12_MAX_COMMANDLIST_INTERFACE >= 1
		Interfaces.CommandList->QueryInterface(IID_PPV_ARGS(Interfaces.GraphicsCommandList1.GetInitReference()));
#endif
#if D3D12_MAX_COMMANDLIST_INTERFACE >= 2
		Interfaces.CommandList->QueryInterface(IID_PPV_ARGS(Interfaces.GraphicsCommandList2.GetInitReference()));
#endif
#if D3D12_MAX_COMMANDLIST_INTERFACE >= 3
		Interfaces.CommandList->QueryInterface(IID_PPV_ARGS(Interfaces.GraphicsCommandList3.GetInitReference()));
#endif
#if D3D12_MAX_COMMANDLIST_INTERFACE >= 4
		Interfaces.CommandList->QueryInterface(IID_PPV_ARGS(Interfaces.GraphicsCommandList4.GetInitReference()));
#endif
#if D3D12_MAX_COMMANDLIST_INTERFACE >= 5
		Interfaces.CommandList->QueryInterface(IID_PPV_ARGS(Interfaces.GraphicsCommandList5.GetInitReference()));
#endif
#if D3D12_MAX_COMMANDLIST_INTERFACE >= 6
		Interfaces.CommandList->QueryInterface(IID_PPV_ARGS(Interfaces.GraphicsCommandList6.GetInitReference()));
#endif
#if D3D12_MAX_COMMANDLIST_INTERFACE >= 7
		Interfaces.CommandList->QueryInterface(IID_PPV_ARGS(Interfaces.GraphicsCommandList7.GetInitReference()));
#endif
#if D3D12_MAX_COMMANDLIST_INTERFACE >= 8
		Interfaces.CommandList->QueryInterface(IID_PPV_ARGS(Interfaces.GraphicsCommandList8.GetInitReference()));
#endif
#if D3D12_MAX_COMMANDLIST_INTERFACE >= 9
		Interfaces.CommandList->QueryInterface(IID_PPV_ARGS(Interfaces.GraphicsCommandList9.GetInitReference()));
#endif
#if D3D12_MAX_COMMANDLIST_INTERFACE >= 10
		Interfaces.CommandList->QueryInterface(IID_PPV_ARGS(Interfaces.GraphicsCommandList10.GetInitReference()));
#endif

#if D3D12_SUPPORTS_DEBUG_COMMAND_LIST
		Interfaces.CommandList->QueryInterface(IID_PPV_ARGS(Interfaces.DebugCommandList.GetInitReference()));
#endif
		break;

	case ED3D12QueueType::Copy:
		VERIFYD3D12RESULT(Device->GetDevice()->CreateCommandList(
			Device->GetGPUMask().GetNative(),
			GetD3DCommandListType(QueueType),
			*CommandAllocator,
			nullptr,
			IID_PPV_ARGS(Interfaces.CopyCommandList.GetInitReference())
		));
		Interfaces.CommandList = Interfaces.CopyCommandList;

		break;

	default:
		checkNoEntry();
		return;
	}

	INC_DWORD_STAT(STAT_D3D12NumCommandLists);

#if NV_AFTERMATH
	Interfaces.AftermathHandle = UE::RHICore::Nvidia::Aftermath::D3D12::RegisterCommandList(Interfaces.CommandList);
#endif

#if INTEL_GPU_CRASH_DUMPS
	Interfaces.IntelCommandListHandle = UE::RHICore::Intel::GPUCrashDumps::D3D12::RegisterCommandList( Interfaces.GraphicsCommandList );
#endif

#if RHI_USE_RESOURCE_DEBUG_NAME
	const int32 ID = GNextCommandListID++;
	const FString Name = FString::Printf(TEXT("FD3D12CommandList %d (GPU %d)"), ID, Device->GetGPUIndex());
	SetD3D12ObjectName(Interfaces.CommandList, GetData(Name));
#endif

	D3DX12Residency::Open(ResidencySet);
	BeginLocalQueries(QueryAllocator);
}

FD3D12CommandList::~FD3D12CommandList()
{
	D3DX12Residency::DestroyResidencySet(Device->GetResidencyManager(), ResidencySet);

#if NV_AFTERMATH
	UE::RHICore::Nvidia::Aftermath::D3D12::UnregisterCommandList(Interfaces.AftermathHandle);
#endif

	DEC_DWORD_STAT(STAT_D3D12NumCommandLists);
}

void FD3D12CommandList::Reset(FD3D12CommandAllocator* NewCommandAllocator, FD3D12QueryAllocator* QueryAllocator)
{
	check(IsClosed());
	check(NewCommandAllocator->Device == Device && NewCommandAllocator->QueueType == QueueType);
	if (Interfaces.CopyCommandList)
	{
		VERIFYD3D12RESULT(Interfaces.CopyCommandList->Reset(*NewCommandAllocator, nullptr));
	}
	else
	{
		VERIFYD3D12RESULT(Interfaces.GraphicsCommandList->Reset(*NewCommandAllocator, nullptr));
	}
	D3DX12Residency::Open(ResidencySet);
#if ENABLE_RESIDENCY_MANAGEMENT
	if (PageableSet)
	{
		PageableSet->Reset();
	}
#endif // ENABLE_RESIDENCY_MANAGEMENT

	(&State)->~FState();
	new (&State) FState(NewCommandAllocator);

	BeginLocalQueries(QueryAllocator);
}

void FD3D12CommandList::Close(FD3D12QueryAllocator* QueryAllocator)
{
	check(IsOpen());
	EndLocalQueries(QueryAllocator);

	HRESULT hr;
	if (Interfaces.CopyCommandList)
	{
		hr = Interfaces.CopyCommandList->Close();
	}
	else
	{
		hr = Interfaces.GraphicsCommandList->Close();
	}

#if DEBUG_RESOURCE_STATES
	if (hr != S_OK)
		LogResourceBarriers(State.ResourceBarriers, Interfaces.CommandList.GetReference(), ED3D12QueueType::Direct , FString(DX12_RESOURCE_NAME_TO_LOG));
#endif

	VERIFYD3D12RESULT(hr);

	D3DX12Residency::Close(ResidencySet);

	State.IsClosed = true;
}

void FD3D12CommandList::BeginLocalQueries(FD3D12QueryAllocator* QueryAllocator)
{
	if (QueryAllocator)
	{
		if (QueryAllocator->Supports(ED3D12QueryType::ProfilerTimestampTOP))
		{
			check(!State.BeginTimestamp);

			// CPUTimestamp is filled in at submission time in FlushProfilerEvents
			auto& Event = EmplaceProfilerEvent<UE::RHI::GPUProfiler::FEvent::FBeginWork>(0);
			State.BeginTimestamp = QueryAllocator->AllocateQuery(ED3D12QueryType::ProfilerTimestampTOP, &Event.GPUTimestampTOP);

			EndQuery(State.BeginTimestamp);
		}

	#if D3D12RHI_ENABLE_PIPELINE_STATISTICS
		if (QueryAllocator->Supports(ED3D12QueryType::PipelineStats))
		{
			check(!State.PipelineStats);

			State.PipelineStats = QueryAllocator->AllocateQuery(ED3D12QueryType::PipelineStats, nullptr);
			BeginQuery(State.PipelineStats);
		}
	#endif
	}	
}

void FD3D12CommandList::EndLocalQueries(FD3D12QueryAllocator* QueryAllocator)
{
#if D3D12RHI_ENABLE_PIPELINE_STATISTICS
	EndPipelineStatsQuery();
#endif

	EndLocalTimestampQuery(QueryAllocator);
}

#if D3D12RHI_ENABLE_PIPELINE_STATISTICS
void FD3D12CommandList::EndPipelineStatsQuery()
{
	if (State.PipelineStats)
	{
		EndQuery(State.PipelineStats);
		State.PipelineStats = {};
	}
}
#endif

void FD3D12CommandList::EndLocalTimestampQuery(FD3D12QueryAllocator* QueryAllocator)
{
	// If we have a begin timestamp, we need to allocate a matching end timestamp.
	if (State.BeginTimestamp)
	{
		check(QueryAllocator && QueryAllocator->Supports(ED3D12QueryType::ProfilerTimestampBOP));

		auto& Event = EmplaceProfilerEvent<UE::RHI::GPUProfiler::FEvent::FEndWork>();
		FD3D12QueryLocation EndTimestamp = QueryAllocator->AllocateQuery(ED3D12QueryType::ProfilerTimestampBOP, &Event.GPUTimestampBOP);
		EndQuery(EndTimestamp);

		State.BeginTimestamp = {};
	}
}

void FD3D12CommandList::BeginQuery(FD3D12QueryLocation const& Location)
{
	check(Location);
	check(Location.Heap->QueryType == D3D12_QUERY_TYPE_OCCLUSION || Location.Heap->QueryType == D3D12_QUERY_TYPE_PIPELINE_STATISTICS);

	GraphicsCommandList()->BeginQuery(
		Location.Heap->GetD3DQueryHeap(),
		Location.Heap->QueryType,
		Location.Index
	);
}

void FD3D12CommandList::EndQuery(FD3D12QueryLocation const& Location)
{
	check(Location);
	switch (Location.Heap->QueryType)
	{
	default:
		checkNoEntry();
		break;

	case D3D12_QUERY_TYPE_PIPELINE_STATISTICS:
	case D3D12_QUERY_TYPE_OCCLUSION:
		GraphicsCommandList()->EndQuery(
			Location.Heap->GetD3DQueryHeap(),
			Location.Heap->QueryType,
			Location.Index
		);
		break;

	case D3D12_QUERY_TYPE_TIMESTAMP:
		{
			ED3D12QueryPosition Position;
			switch (Location.Type)
			{
			default:
				checkf(false, TEXT("Query location type is not a top or bottom of pipe timestamp."));
				Position = ED3D12QueryPosition::BottomOfPipe;
				break;

			case ED3D12QueryType::ProfilerTimestampTOP_Idle:
		#if UE_TASK_TIMING_ENABLE
				State.NumIdleTimestamps++;
				[[fallthrough]];
		#endif
			case ED3D12QueryType::ProfilerTimestampTOP:
				Position = ED3D12QueryPosition::TopOfPipe;
				break;

			case ED3D12QueryType::ProfilerTimestampBOP_Idle:
		#if UE_TASK_TIMING_ENABLE
				State.NumIdleTimestamps++;
				[[fallthrough]];
		#endif
			case ED3D12QueryType::TimestampMicroseconds:
			case ED3D12QueryType::TimestampRaw:
			case ED3D12QueryType::ProfilerTimestampBOP:
				Position = ED3D12QueryPosition::BottomOfPipe;
				break;
			}

			WriteTimestamp(Location, Position);
		}
		break;
	}
}

#if D3D12RHI_PLATFORM_USES_TIMESTAMP_QUERIES
void FD3D12CommandList::WriteTimestamp(FD3D12QueryLocation const& Location, ED3D12QueryPosition Position)
{
	CopyCommandList()->EndQuery(
		Location.Heap->GetD3DQueryHeap(),
		Location.Heap->QueryType,
		Location.Index
	);
}
#endif // D3D12RHI_PLATFORM_USES_TIMESTAMP_QUERIES

FD3D12CommandList::FState::FState(FD3D12CommandAllocator* CommandAllocator)
	: CommandAllocator(CommandAllocator)
	, EventStream(CommandAllocator->Device->GetQueue(CommandAllocator->QueueType).GetProfilerQueue())
{}


namespace D3D12RHI
{
	void GetGfxCommandListAndQueue(FRHICommandList& RHICmdList, void*& OutGfxCmdList, void*& OutCommandQueue)
	{
		IRHICommandContext& RHICmdContext = RHICmdList.GetContext();
		FD3D12CommandContext& CmdContext = static_cast<FD3D12CommandContext&>(RHICmdContext);
		check(CmdContext.IsDefaultContext());

		OutGfxCmdList = CmdContext.GraphicsCommandList().Get();
		OutCommandQueue = CmdContext.Device->GetQueue(CmdContext.QueueType).D3DCommandQueue;
	}
}
