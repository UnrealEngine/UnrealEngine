// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalCommandQueue.cpp: Metal command queue wrapper.
=============================================================================*/

#include "MetalCommandQueue.h"
#include "Apple/ScopeAutoreleasePool.h"
#include "MetalCommandBuffer.h"
#include "MetalDevice.h"
#include "MetalProfiler.h"
#include "MetalRHIPrivate.h"
#include "Misc/ConfigCacheIni.h"
#include "MetalDynamicRHI.h"
#include "MetalPoolAllocator.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTLS.h"
#include "HAL/ThreadManager.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "RenderUtils.h"
#include "RHIStrings.h"

#if !UE_BUILD_SHIPPING
#import "MetalThirdParty.h"
#endif

DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("CmdAllocator Live"), STAT_MetalCommandAllocatorLive, STATGROUP_MetalRHI);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("CmdAllocator Free"), STAT_MetalCommandAllocatorFree, STATGROUP_MetalRHI);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("CmdAllocator Same Frame"), STAT_MetalCommandAllocatorSameFrame, STATGROUP_MetalRHI);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("CmdAllocator In Flight"), STAT_MetalCommandAllocatorInFlight, STATGROUP_MetalRHI);
DECLARE_DWORD_ACCUMULATOR_STAT(TEXT("CmdAllocator Peak In Use"), STAT_MetalCommandAllocatorPeakInUse, STATGROUP_MetalRHI);
DECLARE_MEMORY_STAT(TEXT("CmdAllocator Free Memory"), STAT_MetalCommandAllocatorFreeMemory, STATGROUP_MetalRHI);
DECLARE_MEMORY_STAT(TEXT("CmdAllocator Largest Free"), STAT_MetalCommandAllocatorLargestFree, STATGROUP_MetalRHI);

static TAutoConsoleVariable<int32> CVarMetalCommandAllocatorTrace(
	TEXT("r.Metal.CommandAllocatorPool.Trace"),
	0,
	TEXT("Log every MTL4CommandAllocator acquire and thread-local reuse, with the calling thread id\n")
	TEXT("and name and the frame signal. One line per command buffer created. Use to see exactly which\n")
	TEXT("threads are recording and how many allocators each takes per frame."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarMetalCommandAllocatorTrimIntervalFrames(
	TEXT("r.Metal.CommandAllocatorPool.TrimIntervalFrames"),
	300,
	TEXT("Every N frames, destroy the free MTL4CommandAllocators whose command buffers have all completed\n")
	TEXT("and been destroyed. reset() never shrinks an allocator, so without this, capacity grown by a\n")
	TEXT("spike such as loading is kept for the rest of the session. 0 disables this periodic trim;\n")
	TEXT("allocators retired by a runtime feature level switch are still destroyed."),
	ECVF_RenderThreadSafe);

static int32 GMetalReservedResourcesUnmapFlushWorkaround = 1;
static FAutoConsoleVariableRef CVarMetalReservedResourcesUnmapFlushWorkaround(
	TEXT("rhi.Metal.ReservedResources.UnmapFlushWorkaround"),
	GMetalReservedResourcesUnmapFlushWorkaround,
	TEXT("Works around a driver issue with placement sparse buffers: a queue's unmaps are held back until 32 have queued up, so after\n")
	TEXT("an unmap the last (up to 32) unmapped tiles keep their old translation. The GPU then reads stale data, and writes land in heap\n")
	TEXT("memory that may already be freed. Any map operation applies them; further unmaps, queue events and CPU waits don't.\n")
	TEXT("0: Disable\n")
	TEXT("1: After every commit that unmaps tiles, map one tile of a dedicated dummy sparse buffer on the same queue (default)\n"),
	ECVF_ReadOnly);

// Read from recording, submission and interrupt threads, so mirrored into an atomic.
static std::atomic<bool> GMetalCommandAllocatorSameFrameReuse { false };
static TAutoConsoleVariable<bool> CVarMetalCommandAllocatorSameFrameReuse(
	TEXT("r.Metal.CommandAllocatorPool.SameFrameReuse"),
	false,
	TEXT("Hand an MTL4CommandAllocator to another command buffer as soon as endCommandBuffer() returns,\n")
	TEXT("rather than once the command buffer has completed. Starting a command buffer on an allocator\n")
	TEXT("whose earlier work is still in flight strands a kernel-command chunk, so releasing it in the trim\n")
	TEXT("asserts in -[IOGPUMetalDeviceShmemPool dealloc]."),
	FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Var)
	{
		GMetalCommandAllocatorSameFrameReuse.store(Var->GetBool(), std::memory_order_relaxed);
	}),
	ECVF_Default);

bool MetalCommandAllocatorSameFrameReuse()
{
	return GMetalCommandAllocatorSameFrameReuse.load(std::memory_order_relaxed);
}

CSV_DEFINE_CATEGORY(MetalCommandAllocator, true);

FMetalCommandAllocatorPool::FMetalCommandAllocatorPool(FMetalDevice& InDevice)
	: Device(InDevice)
{
	// An ini value applied while the cvar registered never reached the change callback.
	GMetalCommandAllocatorSameFrameReuse.store(CVarMetalCommandAllocatorSameFrameReuse.GetValueOnAnyThread(), std::memory_order_relaxed);
}

FMetalCommandAllocatorPool::~FMetalCommandAllocatorPool()
{
	FScopeLock Lock(&PoolLock);

	for (const FFreeAllocatorEntry& Entry : FreeAllocators)
	{
		if (Entry.Allocator)
		{
			Entry.Allocator->release();
		}
	}
	FreeAllocators.Empty();

	for (MTL4::CommandAllocator* Allocator : SameFrameReuse)
	{
		if (Allocator)
		{
			Allocator->release();
		}
	}
	SameFrameReuse.Empty();
}

MTL4::CommandAllocator* FMetalCommandAllocatorPool::AcquireAllocator()
{
	FScopeLock Lock(&PoolLock);

	MTL4::CommandAllocator* Result = nullptr;

	// Ended this frame: reusable straight away, and deliberately NOT reset - reset is what needs
	// GPU completion, plain reuse does not. Gated too, so allocators parked before the cvar was
	// turned off wait for the frame-end drain instead.
	const bool bSameFrameReuse = MetalCommandAllocatorSameFrameReuse();
	for (int32 Index = SameFrameReuse.Num() - 1; bSameFrameReuse && !Result && Index >= 0; --Index)
	{
		if (!AllocatorInfos.FindChecked(SameFrameReuse[Index]).bRetired)
		{
			Result = SameFrameReuse[Index];
			SameFrameReuse.RemoveAt(Index, EAllowShrinking::No);
		}
	}

	// Otherwise only an allocator whose command buffers have all been destroyed will do, since this
	// path does reset(). Take the largest.
	if (!Result)
	{
		auto IsReusable = [this](const FFreeAllocatorEntry& Entry)
		{
			const FAllocatorInfo& Info = AllocatorInfos.FindChecked(Entry.Allocator);
			return Info.OutstandingCommandBuffers == 0 && !Info.bRetired;
		};

		// Without same-frame reuse every acquire lands here, so pick by the size cached in the entry and
		// look up only that candidate; the full scan is the fallback when it is not reusable.
		int32 ChosenIndex = INDEX_NONE;
		for (int32 Index = 0; Index < FreeAllocators.Num(); ++Index)
		{
			if (ChosenIndex == INDEX_NONE || FreeAllocators[Index].Size > FreeAllocators[ChosenIndex].Size)
			{
				ChosenIndex = Index;
			}
		}

		if (ChosenIndex != INDEX_NONE && !IsReusable(FreeAllocators[ChosenIndex]))
		{
			ChosenIndex = INDEX_NONE;
			for (int32 Index = 0; Index < FreeAllocators.Num(); ++Index)
			{
				if ((ChosenIndex == INDEX_NONE || FreeAllocators[Index].Size > FreeAllocators[ChosenIndex].Size)
					&& IsReusable(FreeAllocators[Index]))
				{
					ChosenIndex = Index;
				}
			}
		}

		if (ChosenIndex != INDEX_NONE)
		{
			Result = FreeAllocators[ChosenIndex].Allocator;
			FreeAllocators.RemoveAtSwap(ChosenIndex, EAllowShrinking::No);
			Result->reset();
		}
	}

	if (!Result)
	{
		Result = MintAllocator();
		if (!Result)
		{
			return nullptr;
		}
	}

	++AllocatorInfos.FindChecked(Result).OutstandingCommandBuffers;
	PeakCheckedOut = FMath::Max(PeakCheckedOut, ++CheckedOutCount);
	return Result;
}

void FMetalCommandAllocatorPool::NotifyCommandBufferRetired(MTL4::CommandAllocator* Allocator)
{
	if (!Allocator)
	{
		return;
	}

	FScopeLock Lock(&PoolLock);
	FAllocatorInfo& Info = AllocatorInfos.FindChecked(Allocator);
	check(Info.OutstandingCommandBuffers > 0);
	--Info.OutstandingCommandBuffers;
}

int32 FMetalCommandAllocatorPool::TrimAllocators(uint64 LastRetiredFrameSignal, bool bOnlyRetired)
{
	// Long enough past its frame retiring that a non-zero count means a command buffer was never
	// destroyed, e.g. after a GPU hang, rather than one that is merely late.
	constexpr uint64 MaxNumFramesToWaitOnSignal = 60;

	TArray<MTL4::CommandAllocator*, TInlineAllocator<16>> Trimmed;
	{
		FScopeLock Lock(&PoolLock);

		for (int32 Index = FreeAllocators.Num() - 1; Index >= 0; --Index)
		{
			MTL4::CommandAllocator* Allocator = FreeAllocators[Index].Allocator;
			FAllocatorInfo& Info = AllocatorInfos.FindChecked(Allocator);

			if (Info.OutstandingCommandBuffers != 0
				&& !Info.bReportedStuck
				&& FreeAllocators[Index].FrameSignal + MaxNumFramesToWaitOnSignal <= LastRetiredFrameSignal)
			{
				UE_LOGF(LogMetal, Warning,
					"MTL4CommandAllocator %p still has %d command buffer(s) outstanding %llu frames after its "
					"frame retired; it will never be reused or trimmed.",
					Allocator, Info.OutstandingCommandBuffers, LastRetiredFrameSignal - FreeAllocators[Index].FrameSignal);
				Info.bReportedStuck = true;
			}

			if (Info.OutstandingCommandBuffers != 0
				|| (bOnlyRetired && !Info.bRetired))
			{
				continue;
			}

			if (Info.bRetired)
			{
				NumRetiredAlive.fetch_sub(1, std::memory_order_relaxed);
			}
			FreeAllocators.RemoveAtSwap(Index, EAllowShrinking::No);
			TrackedAllocatedBytes -= Info.LastKnownSize;
			AllocatorInfos.Remove(Allocator);
			++NumDestroyed;
			Trimmed.Add(Allocator);
		}
	}

	for (MTL4::CommandAllocator* Allocator : Trimmed)
	{
		DestroyAllocator(Allocator);
	}
	return Trimmed.Num();
}

int32 FMetalCommandAllocatorPool::RetireAllAllocators()
{
	FScopeLock Lock(&PoolLock);
	int32 NumNewlyRetired = 0;
	for (TPair<MTL4::CommandAllocator*, FAllocatorInfo>& Entry : AllocatorInfos)
	{
		if (!Entry.Value.bRetired)
		{
			Entry.Value.bRetired = true;
			++NumNewlyRetired;
		}
	}
	NumRetiredAlive.fetch_add(NumNewlyRetired, std::memory_order_relaxed);
	return NumNewlyRetired;
}

int32 FMetalCommandAllocatorPool::GetCheckedOutCount() const
{
	FScopeLock Lock(&PoolLock);
	return CheckedOutCount;
}

uint32 FMetalCommandAllocatorPool::ConsumePeakInUse()
{
	FScopeLock Lock(&PoolLock);

	// Seed the new window at the current level, not 0 - allocators already out stay out.
	const int32 Peak = PeakCheckedOut;
	PeakCheckedOut = CheckedOutCount;
	return uint32(FMath::Max(0, Peak));
}

MTL4::CommandAllocator* FMetalCommandAllocatorPool::MintAllocator()
{
	MTL4::CommandAllocatorDescriptor* Descriptor = MTL4::CommandAllocatorDescriptor::alloc()->init();
	check(Descriptor);

	NS::Error* Error = nullptr;
	MTL4::CommandAllocator* NewAllocator = Device.GetDevice()->newCommandAllocator(Descriptor, &Error);

	Descriptor->release();

	if (!NewAllocator)
	{
		UE_LOGF(LogMetal, Error, "Failed to create MTL4CommandAllocator: %ls",
			Error ? *NSStringToFString(Error->localizedDescription()) : TEXT("Unknown error"));
		return nullptr;
	}

	++NumMinted;
	AllocatorInfos.Add(NewAllocator);
	return NewAllocator;
}

void FMetalCommandAllocatorPool::DestroyAllocator(MTL4::CommandAllocator* Allocator)
{
	// Do NOT reset() before release() - that trips -[IOGPUMetalDeviceShmemPool dealloc]'s
	// _allocatedSize == 0 assert.
	FMetalDynamicRHI::Get().DeferredDelete([Allocator]()
	{
		Allocator->release();
	});
}

void FMetalCommandAllocatorPool::GetTrackedAllocatedSize(uint64& OutBytes, uint32& OutLiveCount) const
{
	FScopeLock Lock(&PoolLock);

	OutBytes = TrackedAllocatedBytes;
	OutLiveCount = uint32(NumMinted - NumDestroyed);
}

void FMetalCommandAllocatorPool::SetLastKnownSize(FAllocatorInfo& Info, uint64 Size)
{
	TrackedAllocatedBytes = TrackedAllocatedBytes - Info.LastKnownSize + Size;
	Info.LastKnownSize = Size;
}

void FMetalCommandAllocatorPool::AccumulateStats(FMetalCommandAllocatorStats& IOStats) const
{
	FScopeLock Lock(&PoolLock);

	IOStats.LiveCount += uint32(NumMinted - NumDestroyed);
	IOStats.FreeCount += uint32(FreeAllocators.Num());
	IOStats.SameFrameCount += uint32(SameFrameReuse.Num());
	IOStats.PeakInUse += uint32(FMath::Max(0, PeakCheckedOut));

	for (const FFreeAllocatorEntry& Entry : FreeAllocators)
	{
		const uint64 Size = Entry.Allocator->allocatedSize();
		IOStats.FreeBytes += Size;
		IOStats.LargestFreeBytes = FMath::Max(IOStats.LargestFreeBytes, Size);
	}

	for (MTL4::CommandAllocator* Allocator : SameFrameReuse)
	{
		const uint64 Size = Allocator->allocatedSize();
		IOStats.FreeBytes += Size;
		IOStats.LargestFreeBytes = FMath::Max(IOStats.LargestFreeBytes, Size);
	}
}

void FMetalCommandAllocatorPool::ReleaseAllocator(MTL4::CommandAllocator* Allocator, uint64 FrameSignal)
{
	if (!Allocator)
	{
		return;
	}

	const uint64 Size = Allocator->allocatedSize();

	FScopeLock Lock(&PoolLock);
	FreeAllocators.Add({ Allocator, FrameSignal, Size });
	SetLastKnownSize(AllocatorInfos.FindChecked(Allocator), Size);
	--CheckedOutCount;
}

void FMetalCommandAllocatorPool::ReleaseForSameFrameReuse(MTL4::CommandAllocator* Allocator)
{
	if (!Allocator)
	{
		return;
	}

	FScopeLock Lock(&PoolLock);
	SameFrameReuse.Add(Allocator);
	--CheckedOutCount;
}

void FMetalCommandAllocatorPool::DrainSameFrameReuse(uint64 FrameSignal)
{
	FScopeLock Lock(&PoolLock);

	FreeAllocators.Reserve(FreeAllocators.Num() + SameFrameReuse.Num());
	for (MTL4::CommandAllocator* Allocator : SameFrameReuse)
	{
		const uint64 Size = Allocator->allocatedSize();
		SetLastKnownSize(AllocatorInfos.FindChecked(Allocator), Size);
		FreeAllocators.Add({ Allocator, FrameSignal, Size });
	}

	SameFrameReuse.Reset();
}

FMetalTiming::FMetalTiming(FMetalCommandQueueBase& InQueue)
	: Queue(InQueue)
	, EventStream(Queue.GetProfilerQueue())
{
}

#pragma mark - Private C++ Statics -
NS::UInteger FMetalCommandQueueBase::PermittedOptions = 0;

bool GMetalCommandBufferDebuggingEnabled = 0;

// A command buffer the OS rejects i.e. when backgrounded, never executes its signals, raise them from the CPU instead
static void SignalSharedEventsForFailedCommandBuffer(FMetalCommandBuffer* CommandBuffer)
{
	for (const TPair<MTL::SharedEvent*, uint64>& EventToSignal : CommandBuffer->GetSharedEventsToSignal())
	{
		if (EventToSignal.Key->signaledValue() < EventToSignal.Value)
		{
			EventToSignal.Key->setSignaledValue(EventToSignal.Value);
		}
	}
}

namespace UE::Metal::Private
{
#if !UE_BUILD_SHIPPING
	static int32 GSimulateCommandBufferError = 0;
	static FAutoConsoleVariableRef CVarSimulateCommandBufferError(
		TEXT("rhi.Metal.Debug.SimulateCommandBufferError"),
		GSimulateCommandBufferError,
		TEXT("Fakes this error code of the active Metal API on the next successful command buffer."),
		ECVF_Default);
#endif

	static NS::Error* GetCommandBufferError(NS::Error* Error)
	{
#if !UE_BUILD_SHIPPING
		if (!Error && GSimulateCommandBufferError != 0)
		{
			if (const int32 Code = FPlatformAtomics::InterlockedExchange(&GSimulateCommandBufferError, 0))
			{
				return NS::Error::error(NS::String::string("MTLCommandBufferErrorDomain", NS::UTF8StringEncoding), Code, nullptr);
			}
		}
#endif
		return Error;
	}
}

#pragma mark - Public C++ Boilerplate -

FMetalCommandQueueBase::FMetalCommandQueueBase(FMetalDevice& MetalDevice, bool bInIsMetal4)
	: Device(MetalDevice)
	, bIsMetal4(bInIsMetal4)
	, RuntimeDebuggingLevel(EMetalDebugLevelOff)
{
	int32 MetalShaderVersion = 0;
#if PLATFORM_MAC
	const TCHAR* const Settings = TEXT("/Script/MacTargetPlatform.MacTargetSettings");
#else
	const TCHAR* const Settings = TEXT("/Script/IOSRuntimeSettings.IOSRuntimeSettings");
#endif
	GConfig->GetInt(Settings, TEXT("MetalLanguageVersion"), MetalShaderVersion, GEngineIni);

	MTL::LanguageVersion ShaderVersion = ValidateVersion(MetalShaderVersion);
	if(Device.IsShaderValidationEnabled() && ShaderVersion < MTL::LanguageVersion3_0)
	{
		UE_LOGF(LogMetal, Warning, "Shader validation is enabled, but ShaderVersion is less than 3.0, change MetalLanguageVersion to 3.0+ for Line/Trace info");
	}

#if PLATFORM_IOS
#if !PLATFORM_TVOS
	if (Device.GetDevice()->supportsFeatureSet(MTL::FeatureSet_iOS_GPUFamily4_v1))
	{
		// The below implies tile shaders which are necessary to order the draw calls and generate a buffer that shows what PSOs/draws ran on each tile.
#if UE_BUILD_SHIPPING || UE_BUILD_TEST
		GMetalCommandBufferDebuggingEnabled = UE::RHI::UseGPUCrashDebugging() || FParse::Param(FCommandLine::Get(), TEXT("metalgpudebug"));
#else
		GMetalCommandBufferDebuggingEnabled = true;
#endif
	}
#endif
#else // Assume that Mac & other platforms all support these from the start. They can diverge later.

#if UE_BUILD_SHIPPING || UE_BUILD_TEST
	GMetalCommandBufferDebuggingEnabled = UE::RHI::UseGPUCrashDebugging() || FParse::Param(FCommandLine::Get(),TEXT("metalgpudebug"));
#else
	GMetalCommandBufferDebuggingEnabled = true;
#endif
#endif

	PermittedOptions = 0;
	PermittedOptions |= MTL::ResourceCPUCacheModeDefaultCache;
	PermittedOptions |= MTL::ResourceCPUCacheModeWriteCombined;

	PermittedOptions |= MTL::ResourceStorageModeShared;
	PermittedOptions |= MTL::ResourceStorageModePrivate;
#if !PLATFORM_MAC
	PermittedOptions |= MTL::ResourceStorageModeMemoryless;
#endif
	if(Device.IsMetal4Device())
	{
		PermittedOptions |= MTL::ResourceHazardTrackingModeUntracked;	
	}
	PermittedOptions |= MTL::ResourceHazardTrackingModeTracked;

	SignalEvent.MetalEvent = Device.GetDevice()->newSharedEvent();
	CompletionListener = MTL::SharedEventListener::alloc()->init();
}

FMetalCommandQueueBase::~FMetalCommandQueueBase()
{
	SignalEvent.MetalEvent->release();
	CompletionListener->release();
}

MTL::ResourceOptions FMetalCommandQueueBase::GetCompatibleResourceOptions(MTL::ResourceOptions Options)
{
	return (MTL::ResourceOptions)(Options & PermittedOptions);
}

UE::RHI::GPUProfiler::FQueue FMetalCommandQueueBase::GetProfilerQueue() const
{
	UE::RHI::GPUProfiler::FQueue Queue;
	Queue.GPU = 0;
	Queue.Index = 0;

	// TODO - Carl: Multiple queues
	Queue.Type = UE::RHI::GPUProfiler::FQueue::EType::Graphics;

	return Queue;
}

FMetal3CommandQueue::FMetal3CommandQueue(FMetalDevice& MetalDevice, uint32 MaxNumCommandBuffers)
	: FMetalCommandQueueBase(MetalDevice, false)
{
	if(MaxNumCommandBuffers == 0)
	{
		CommandQueue = Device.GetDevice()->newCommandQueue();
	}
	else
	{
		CommandQueue = Device.GetDevice()->newCommandQueue(MaxNumCommandBuffers);
	}
	check(CommandQueue);
}

FMetal3CommandQueue::~FMetal3CommandQueue()
{
	if (CommandQueue)
	{
		CommandQueue->release();
		CommandQueue = nullptr;
	}
}

FMetalCommandBuffer* FMetal3CommandQueue::CreateCommandBuffer()
{
	MTL_SCOPED_AUTORELEASE_POOL;

#if PLATFORM_MAC
	static bool bUnretainedRefs = FParse::Param(FCommandLine::Get(),TEXT("metalunretained"))
	|| !FParse::Param(FCommandLine::Get(),TEXT("metalretainrefs"));
#else
	static bool bUnretainedRefs = !FParse::Param(FCommandLine::Get(),TEXT("metalretainrefs"));
#endif

	MTL::CommandBufferDescriptor* CmdBufferDesc = MTL::CommandBufferDescriptor::alloc()->init();
	check(CmdBufferDesc);

	CmdBufferDesc->setRetainedReferences(!bUnretainedRefs);
	CmdBufferDesc->setErrorOptions(GMetalCommandBufferDebuggingEnabled ? MTL::CommandBufferErrorOptionEncoderExecutionStatus : MTL::CommandBufferErrorOptionNone);

	MTL::CommandBuffer* CmdBuffer = CommandQueue->commandBuffer(CmdBufferDesc);
	FMetalCommandBuffer* CommandBuffer = new FMetalCommandBuffer(CmdBuffer, *this);

	CmdBufferDesc->release();

	METAL_TRACE_CMD_SIMPLE(CommandBuffer, CommandBufferCreate);

	INC_DWORD_STAT(STAT_MetalCommandBufferCreatedPerFrame);
	return CommandBuffer;
}

void FMetal3CommandQueue::CommitCommandBuffer(FMetalCommandBuffer* CommandBuffer)
{
	check(CommandBuffer);

	METAL_TRACE_CMD_SIMPLE(CommandBuffer, CommandBufferCommit);

	INC_DWORD_STAT(STAT_MetalCommandBufferCommittedPerFrame);

	// Encode wait events before any work (GPU waits before executing)
	for (const auto& [Event, Value] : CommandBuffer->GetEventsToWait())
	{
		CommandBuffer->GetMTLCmdBuffer()->encodeWait(Event, Value);
	}
	for (const auto& [Event, Value] : CommandBuffer->GetSharedEventsToWait())
	{
		CommandBuffer->GetMTLCmdBuffer()->encodeWait(Event, Value);
	}

	// Encode signal events after all work (signaled after GPU work completes)
	for (const auto& [Event, Value] : CommandBuffer->GetEventsToSignal())
	{
		CommandBuffer->GetMTLCmdBuffer()->encodeSignalEvent(Event, Value);
	}
	for (const auto& [Event, Value] : CommandBuffer->GetSharedEventsToSignal())
	{
		CommandBuffer->GetMTLCmdBuffer()->encodeSignalEvent(Event, Value);
	}

	// MarkFeedbackFinished reports the CPU completion notification, which ProcessInterruptQueue waits
	// on before resolving: Metal 3 GPUStartTime/EndTime and shared-storage counter samples are only
	// valid once it fires. Completion callbacks run in ProcessPendingCommandBuffers after that gate.
	MTL::HandlerFunction FeedbackHandler = [CommandBuffer](MTL::CommandBuffer* MTLCommandBuffer)
	{
		if(NS::Error* Error = UE::Metal::Private::GetCommandBufferError(MTLCommandBuffer->error()))
		{
			CommandBuffer->CompletionError = NS::RetainPtr(Error);
			// Report every carried error, matching the Metal 4 handlers; a status-Error buffer was previously stored without being reported.
			FMetalCommandQueueBase::HandleMetalCommandBufferFailure(Error, CommandBuffer);
			SignalSharedEventsForFailedCommandBuffer(CommandBuffer);
		}

		CommandBuffer->MarkFeedbackFinished();
	};

	CommandBuffer->GetMTLCmdBuffer()->addCompletedHandler(FeedbackHandler);

	CommandBuffer->GetMTLCmdBuffer()->commit();

	// Wait for completion when debugging command-buffers.
	if (RuntimeDebuggingLevel >= EMetalDebugLevelWaitForComplete)
	{
		CommandBuffer->GetMTLCmdBuffer()->waitUntilCompleted();
	}
}

void FMetal3CommandQueue::InsertDebugCaptureBoundary()
{
	CommandQueue->insertDebugCaptureBoundary();
}

FMetal4CommandQueue::FMetal4CommandQueue(FMetalDevice& MetalDevice)
	: FMetalCommandQueueBase(MetalDevice, true)
	, AllocatorPool(MetalDevice)
{
	MTL::ResidencySetDescriptor* ResidencySetDesc = MTL::ResidencySetDescriptor::alloc()->init();

	ResidencySetDesc->setLabel(NS::String::string("Global Residency Set", NS::UTF8StringEncoding));

	NS::Error* Error = nullptr;
	ResidencySet = NS::TransferPtr(Device.GetDevice()->newResidencySet(ResidencySetDesc, &Error));
	
	UE_CLOGF((ResidencySet.get() == nullptr), LogMetal, Fatal, "Failed to create residency set:\n\n %ls\n\n", Error ? *NSStringToFString(Error->localizedDescription()) : TEXT("Unknown error"));
	
	CommandQueue = Device.GetDevice()->newMTL4CommandQueue();
	CommandQueue->addResidencySet(ResidencySet.get());
}

FMetal4CommandQueue::~FMetal4CommandQueue()
{
	if (CommandQueue)
	{
		CommandQueue->release();
		CommandQueue = nullptr;
	}
	
	{
		FScopeLock PendingLock(&ResidencyPendingLock);
		PendingResidencyChanges.Reset();
		PendingResidencySetChanges.Reset();
	}

	ExternalResidencySets.Reset();
	NumAttachedExternalResidencySets = 0;

	if (ResidencySet)
	{
		FScopeLock Lock(&ResidencySetLock);
		ResidencySet->removeAllAllocations();
	}
}

namespace
{
	// One line per allocator handed to a command buffer. Gated by r.Metal.CommandAllocatorPool.Trace.
	void TraceAcquire(const TCHAR* Event, const void* Allocator, uint64 FrameSignal, int32 CheckedOut)
	{
		if (CVarMetalCommandAllocatorTrace.GetValueOnAnyThread() == 0)
		{
			return;
		}

		const uint32 ThreadId = FPlatformTLS::GetCurrentThreadId();

		UE_LOGF(LogMetal, Display, "MTL4Alloc %-7ls T=%-6u %-28ls frame=%llu alloc=%p out=%d",
			Event, ThreadId, *FThreadManager::GetThreadName(ThreadId), FrameSignal, Allocator,
			CheckedOut);
	}
}

void FMetal4CommandQueue::ReleaseForSameFrameReuse(MTL4::CommandAllocator* Allocator)
{
	AllocatorPool.ReleaseForSameFrameReuse(Allocator);
}

void FMetal4CommandQueue::AccumulateAllocatorStatsImpl(FMetalCommandAllocatorStats& IOStats)
{
	AllocatorPool.AccumulateStats(IOStats);
}

void FMetal4CommandQueue::AccumulateFeedbackGPUTime(uint64 CommitSeq, double GPUStartTimeSeconds, double GPUEndTimeSeconds)
{
	// Either endpoint can be 0 for an untimed commit.
	const double DurationSeconds = GPUEndTimeSeconds - GPUStartTimeSeconds;
	constexpr double MaxPlausibleCommitSeconds = 1.0;
	const bool bUsable = GPUStartTimeSeconds > 0.0 && GPUEndTimeSeconds > 0.0
		&& DurationSeconds > 0.0 && DurationSeconds <= MaxPlausibleCommitSeconds;

	if (bUsable)
	{
		const double SecondsPerCycle = FPlatformTime::GetSecondsPerCycle64();
		const uint64 Index = GPUIntervalWriteIndex.fetch_add(1, std::memory_order_relaxed);
		FGPUInterval& Interval = GPUIntervals[Index % MaxGPUIntervals];

		// Fence keeps the data stores from becoming visible before Seq reads 0.
		Interval.Seq.store(0, std::memory_order_relaxed);
		std::atomic_thread_fence(std::memory_order_release);
		Interval.Start.store(uint64(GPUStartTimeSeconds / SecondsPerCycle), std::memory_order_relaxed);
		Interval.End.store(uint64(GPUEndTimeSeconds / SecondsPerCycle), std::memory_order_relaxed);
		Interval.Seq.store(Index + 1, std::memory_order_release);
	}

	// Counted even when unusable so the frame still completes. Pairs with the acquire in
	// CalculateFrameGPUBusyTime.
	CommitCompletions[CommitSeq % MaxTrackedCommits].store(CommitSeq + 1, std::memory_order_release);
}

void FMetal4CommandQueue::CloseFrameWindow(uint32 FrameNumber)
{
	// CFTimeInterval and Cycles64 are both mach time.
	const uint32 Slot = FrameNumber % NumFrameBoundaries;
	FrameBoundaries[Slot] = FPlatformTime::Cycles64();
	FrameIssuedWatermark[Slot] = CommitsIssued.load(std::memory_order_relaxed);
	FrameBoundaryTags[Slot] = uint64(FrameNumber) + 1;
}

TOptional<uint64> FMetal4CommandQueue::CalculateFrameGPUBusyTime(uint32 CurrentFrameNumber)
{
	// Newest closed frame whose commits have all reported, so the value is never partial.
	while (CommitCompletions[ContiguousCommitsCompleted % MaxTrackedCommits].load(std::memory_order_acquire)
		== ContiguousCommitsCompleted + 1)
	{
		++ContiguousCommitsCompleted;
	}
	const uint64 Completed = ContiguousCommitsCompleted;
	const uint64 Newest = CurrentFrameNumber > 0 ? uint64(CurrentFrameNumber) - 1 : 0;
	const uint64 Oldest = Newest >= NumFrameBoundaries ? Newest - (NumFrameBoundaries - 2) : 1;

	uint64 Frame = 0;
	uint64 WindowStart = 0;
	uint64 WindowEnd = 0;
	for (uint64 Candidate = Newest; Candidate >= Oldest && Candidate > LastPublishedGPUTimeFrame; --Candidate)
	{
		const uint32 StartSlot = (Candidate - 1) % NumFrameBoundaries;
		const uint32 EndSlot   = Candidate % NumFrameBoundaries;

		// Both boundaries must have been closed for exactly this frame, not unset or stale.
		if (FrameBoundaryTags[StartSlot] != Candidate || FrameBoundaryTags[EndSlot] != Candidate + 1)
		{
			continue;
		}

		if (Completed < FrameIssuedWatermark[EndSlot])
		{
			continue;
		}

		Frame = Candidate;
		WindowStart = FrameBoundaries[StartSlot];
		WindowEnd = FrameBoundaries[EndSlot];
		break;
	}

	// Nothing new yet: repeat the last value rather than let the profiler fall back to timestamps,
	// which are all 0 without breadcrumbs.
	if (Frame == 0)
	{
		return LastPublishedGPUBusyCycles;
	}

	LastPublishedGPUTimeFrame = Frame;

	TArray<TPair<uint64, uint64>, TInlineAllocator<128>> Clipped;
	for (uint32 i = 0; i < MaxGPUIntervals; ++i)
	{
		const FGPUInterval& Interval = GPUIntervals[i];

		const uint64 Seq = Interval.Seq.load(std::memory_order_acquire);
		if (Seq == 0)
		{
			continue;
		}

		const uint64 Start = Interval.Start.load(std::memory_order_relaxed);
		const uint64 End   = Interval.End.load(std::memory_order_relaxed);

		// Fence keeps the data loads from moving past the recheck. A changed Seq means torn values.
		std::atomic_thread_fence(std::memory_order_acquire);
		if (Interval.Seq.load(std::memory_order_relaxed) != Seq)
		{
			continue;
		}

		const uint64 ClippedStart = FMath::Max(Start, WindowStart);
		const uint64 ClippedEnd   = FMath::Min(End,   WindowEnd);
		if (ClippedEnd > ClippedStart)
		{
			Clipped.Emplace(ClippedStart, ClippedEnd);
		}
	}

	if (Clipped.Num() == 0)
	{
		return LastPublishedGPUBusyCycles;
	}

	Clipped.Sort([](const TPair<uint64, uint64>& A, const TPair<uint64, uint64>& B)
	{
		return A.Key < B.Key;
	});

	// Union, not sum: commits overlap on the GPU.
	uint64 BusyCycles = 0;
	uint64 SpanStart = Clipped[0].Key;
	uint64 SpanEnd   = Clipped[0].Value;
	for (int32 i = 1; i < Clipped.Num(); ++i)
	{
		if (Clipped[i].Key <= SpanEnd)
		{
			SpanEnd = FMath::Max(SpanEnd, Clipped[i].Value);
			continue;
		}

		BusyCycles += SpanEnd - SpanStart;
		SpanStart = Clipped[i].Key;
		SpanEnd   = Clipped[i].Value;
	}
	BusyCycles += SpanEnd - SpanStart;

	if (BusyCycles > 0)
	{
		LastPublishedGPUBusyCycles = BusyCycles;
	}
	return LastPublishedGPUBusyCycles;
}

FMetalCommandBuffer* FMetal4CommandQueue::CreateCommandBuffer()
{
	const uint64 FrameSignal = CurrentAllocatorFrameSignal.load(std::memory_order_relaxed);

	MTL4::CommandAllocator* Allocator = AllocatorPool.AcquireAllocator();
	if (!Allocator)
	{
		return nullptr;
	}

	TraceAcquire(TEXT("Acquire"), Allocator, FrameSignal, AllocatorPool.GetCheckedOutCount());

	MTL4::CommandBuffer* Metal4CmdBuffer = Device.GetDevice()->newCommandBuffer();
	if (!Metal4CmdBuffer)
	{
		ReleaseAllocator(Allocator, FrameSignal);
		AllocatorPool.NotifyCommandBufferRetired(Allocator);
		return nullptr;
	}

	Metal4CmdBuffer->beginCommandBuffer(Allocator);

	FMetalCommandBuffer* CommandBuffer = new FMetalCommandBuffer(Metal4CmdBuffer, *this, Allocator,
		FrameSignal);

	METAL_TRACE_CMD_SIMPLE(CommandBuffer, CommandBufferCreate);

	INC_DWORD_STAT(STAT_MetalCommandBufferCreatedPerFrame);
	return CommandBuffer;
}

void FMetal4CommandQueue::WaitForDrawable(CA::MetalDrawable* Drawable)
{
	CommandQueue->wait(Drawable);
}

void FMetal4CommandQueue::CommitCommandBuffer(FMetalCommandBuffer* CommandBuffer)
{
	check(CommandBuffer);
	check(CommandBuffer->IsMetal4());

	METAL_TRACE_CMD_SIMPLE(CommandBuffer, CommandBufferCommit);

	INC_DWORD_STAT(STAT_MetalCommandBufferCommittedPerFrame);

	// Wait on events via command queue before commit
	for (const auto& [Event, Value] : CommandBuffer->GetEventsToWait())
	{
		CommandQueue->wait(Event, Value);
	}
	for (const auto& [Event, Value] : CommandBuffer->GetSharedEventsToWait())
	{
		CommandQueue->wait(Event, Value);
	}

	MTL4::CommandBuffer* MTLCmdBuffer = CommandBuffer->GetMTL4CmdBuffer();

	// MarkFeedbackFinished reports the CPU completion notification, which ProcessInterruptQueue waits
	// on before resolving and freeing the CB. Completion callbacks run in ProcessPendingCommandBuffers.
	const uint64 CommitSeq = MarkCommitIssued();

	MTL4::CommitFeedbackHandlerFunction FeedbackHandler = [CommandBuffer, this, CommitSeq](MTL4::CommitFeedback* Feedback)
	{
		AccumulateFeedbackGPUTime(CommitSeq, Feedback->GPUStartTime(), Feedback->GPUEndTime());

		if(NS::Error* Error = UE::Metal::Private::GetCommandBufferError(Feedback->error()))
		{
			CommandBuffer->CompletionError = NS::RetainPtr(Error);
			if(Error->code() != MTL4::CommandQueueErrorNone)
			{
				FMetalCommandQueueBase::HandleMetal4CommandQueueError(Error, CommandBuffer);
				SignalSharedEventsForFailedCommandBuffer(CommandBuffer);
			}
		}

		CommandBuffer->MarkFeedbackFinished();
	};

	// commit() consumes the options during the call (feedback handler blocks are copied by the
	// framework), so scope-end release is safe — same pattern as CommitCommandBufferBatch.
	NS::SharedPtr<MTL4::CommitOptions> CommitOptions = NS::TransferPtr(MTL4::CommitOptions::alloc()->init());
	CommitOptions->addFeedbackHandler(FeedbackHandler);

	// No-op for encoder-owned CBs; covers the closer, the upload path and the submission thread's.
	CommandBuffer->EndMetal4CommandBuffer();

	FlushResidencyChanges();

	CommandQueue->commit(&MTLCmdBuffer, 1, CommitOptions.get());

	// Signal and present drawables AFTER commit so the drawable's "ready for present" signal is
	// recorded on the queue's submission timeline behind this command buffer's GPU work.
	for (const FMetalCommandBuffer::FPresentableDrawable& Presentable : CommandBuffer->GetDrawables())
	{
		CommandQueue->signalDrawable(Presentable.Drawable.get());
		if (Presentable.MinPresentDuration > 0.0)
		{
			Presentable.Drawable->presentAfterMinimumDuration(Presentable.MinPresentDuration);
		}
		else
		{
			Presentable.Drawable->present();
		}
	}

	for (const auto& [Event, Value] : CommandBuffer->GetEventsToSignal())
	{
		CommandQueue->signalEvent(Event, Value);
	}
	for (const auto& [Event, Value] : CommandBuffer->GetSharedEventsToSignal())
	{
		CommandQueue->signalEvent(Event, Value);
	}
}

void FMetal4CommandQueue::CommitCommandBufferBatch(TConstArrayView<FMetalCommandBuffer*> CommandBuffers)
{
	check(CommandBuffers.Num() > 0);

	for (FMetalCommandBuffer* CB : CommandBuffers)
	{
		check(CB);
		check(CB->IsMetal4());
		METAL_TRACE_CMD_SIMPLE(CB, CommandBufferCommit);
		INC_DWORD_STAT(STAT_MetalCommandBufferCommittedPerFrame);
	}

	for (FMetalCommandBuffer* CB : CommandBuffers)
	{
		for (const auto& [Event, Value] : CB->GetEventsToWait())
		{
			CommandQueue->wait(Event, Value);
		}
		for (const auto& [Event, Value] : CB->GetSharedEventsToWait())
		{
			CommandQueue->wait(Event, Value);
		}
	}

	// End each CB and build the raw MTL4::CommandBuffer* array Metal expects.
	TArray<const MTL4::CommandBuffer*, TInlineAllocator<8>> RawCBs;
	RawCBs.Reserve(CommandBuffers.Num());
	for (FMetalCommandBuffer* CB : CommandBuffers)
	{
		CB->EndMetal4CommandBuffer();
		RawCBs.Add(CB->GetMTL4CmdBuffer());
	}

	// One CommitOptions + feedback handler shared across the whole batch.
	NS::SharedPtr<MTL4::CommitOptions> CommitOptions =
		NS::TransferPtr(MTL4::CommitOptions::alloc()->init());

	TArray<FMetalCommandBuffer*> CBsForHandler(CommandBuffers.GetData(), CommandBuffers.Num());

	const uint64 CommitSeq = MarkCommitIssued();

	MTL4::CommitFeedbackHandlerFunction FeedbackHandler =
		[CBsForHandler = MoveTemp(CBsForHandler), this, CommitSeq](MTL4::CommitFeedback* Feedback)
		{
			// One feedback per batch, so the batch's envelope is recorded once.
			AccumulateFeedbackGPUTime(CommitSeq, Feedback->GPUStartTime(), Feedback->GPUEndTime());

			NS::Error* const ErrorPtr = UE::Metal::Private::GetCommandBufferError(Feedback->error());

			for (FMetalCommandBuffer* CB : CBsForHandler)
			{
				if (ErrorPtr)
				{
					CB->CompletionError = NS::RetainPtr(ErrorPtr);
					if (ErrorPtr->code() != MTL4::CommandQueueErrorNone)
					{
						if (CB == CBsForHandler[0])
						{
							FMetalCommandQueueBase::HandleMetal4CommandQueueError(ErrorPtr, CB);
						}
						SignalSharedEventsForFailedCommandBuffer(CB);
					}
				}

				CB->MarkFeedbackFinished();
			}
		};
	CommitOptions->addFeedbackHandler(FeedbackHandler);

	FlushResidencyChanges();

	CommandQueue->commit(RawCBs.GetData(), RawCBs.Num(), CommitOptions.get());

	// Present per CB after commit.
	for (FMetalCommandBuffer* CB : CommandBuffers)
	{
		for (const FMetalCommandBuffer::FPresentableDrawable& Presentable : CB->GetDrawables())
		{
			CommandQueue->signalDrawable(Presentable.Drawable.get());
			if (Presentable.MinPresentDuration > 0.0)
			{
				Presentable.Drawable->presentAfterMinimumDuration(Presentable.MinPresentDuration);
			}
			else
			{
				Presentable.Drawable->present();
			}
		}
	}

	// Queue signals from every CB, in CB order
	for (FMetalCommandBuffer* CB : CommandBuffers)
	{
		for (const auto& [Event, Value] : CB->GetEventsToSignal())
		{
			CommandQueue->signalEvent(Event, Value);
		}
		for (const auto& [Event, Value] : CB->GetSharedEventsToSignal())
		{
			CommandQueue->signalEvent(Event, Value);
		}
	}
}

FMetalCommandBuffer* FMetal4CommandQueue::CommitReservedResourceMappingFence()
{
	FMetalCommandBuffer* CommandBuffer = CreateCommandBuffer();
	check(CommandBuffer);

	{
		MTL_SCOPED_AUTORELEASE_POOL;

		MTL4::ComputeCommandEncoder* Encoder = CommandBuffer->GetMTL4CmdBuffer()->computeCommandEncoder();
		check(Encoder);

		// A producer barrier covers all work on the queue before it, not just this encoder's, so an empty
		// encoder can host it. StageAll so prior render work is covered too.
		Encoder->barrierAfterStages(MTL::StageAll, MTL::StageResourceState,
			MTL4::VisibilityOptions(MTL4::VisibilityOptionDevice | MTL4::VisibilityOptionResourceAlias));
		Encoder->endEncoding();
	}

	CommitCommandBuffer(CommandBuffer);
	return CommandBuffer;
}

void FMetal4CommandQueue::WaitForReservedResourceMappingUpdates()
{
	if (!ReservedResourceMappingEvent)
	{
		ReservedResourceMappingEvent = Device.CreateEvent();
		check(ReservedResourceMappingEvent);
	}

	// Measured: the signal waits for earlier mapping updates (the docs only promise "prior GPU work"), and the wait
	// holds back everything committed after it, so later command buffers need no StageResourceState barrier.
	++ReservedResourceMappingEventValue;
	CommandQueue->signalEvent(ReservedResourceMappingEvent.get(), ReservedResourceMappingEventValue);
	CommandQueue->wait(ReservedResourceMappingEvent.get(), ReservedResourceMappingEventValue);
}

void FMetal4CommandQueue::UpdateBufferMapping(MTL::Buffer* SparseBuffer, MTL::Heap* Heap, MTL::SparseTextureMappingMode Mode, uint32 FirstTile, uint32 NumTiles, uint32 HeapOffsetInTiles)
{
	const MTL4::UpdateSparseBufferMappingOperation Operation = { Mode, NS::Range(FirstTile, NumTiles), HeapOffsetInTiles };

	CommandQueue->updateBufferMappings(SparseBuffer, Heap, &Operation, 1);
}

void FMetal4CommandQueue::FlushPendingReservedUnmaps()
{
	if (GMetalReservedResourcesUnmapFlushWorkaround == 0)
	{
		return;
	}

	if (!UnmapFlushBuffer)
	{
		constexpr uint32 NumDummyTiles = 16;

		UnmapFlushHeap = Device.CreateReservedBackingHeap(NumDummyTiles);

		const MTL::ResourceOptions Options = MetalResourceOptionsForClass(EMetalMemoryClass::DeviceOnly, true /* bIsMetal4 */);
		UnmapFlushBuffer = NS::TransferPtr(Device.GetDevice()->newBuffer(uint64(NumDummyTiles) * GRHIGlobals.ReservedResources.TileSizeInBytes, Options, MTL::SparsePageSize64));
		METAL_FATAL_ASSERT(UnmapFlushBuffer, "Failed to create the %u tile reserved resource unmap flush buffer.", NumDummyTiles);
		Device.GetReservedResourceResidencyQueue().AddResidencyDeferred((MTL::Allocation*)UnmapFlushBuffer.get());
	}

	// Has to be a map: further unmaps, queue events and CPU waits don't apply the held back unmaps.
	UpdateBufferMapping(UnmapFlushBuffer.get(), UnmapFlushHeap.get(), MTL::SparseTextureMappingModeMap, 0, 1, 0);
}

void FMetal4CommandQueue::InsertDebugCaptureBoundary()
{
	// Metal 4 doesn't use traditional command queues for debug capture
	// The capture is managed at the device level
}

void FMetal4CommandQueue::ReleaseAllocator(MTL4::CommandAllocator* Allocator, uint64 FrameSignal)
{
	AllocatorPool.ReleaseAllocator(Allocator, FrameSignal);
}

void FMetal4CommandQueue::AdvanceAllocatorFrameSignalImpl(uint64 NewFrameSignal)
{
	const uint64 ClosingSignal = CurrentAllocatorFrameSignal.exchange(NewFrameSignal, std::memory_order_relaxed);

	// Stamping parked allocators with the closing frame is only accurate if every command buffer that
	// parked one has already been committed ahead of this frame's end-of-pipe payload. Reset and trim
	// are gated on outstanding command buffers, not this stamp, which only dates an allocator for the
	// stuck-allocator warning in TrimAllocators. RHI core
	// guarantees that by holding new translates behind the previous submission's close; a concurrent
	// translate could park an allocator here and commit it after the frame it gets stamped with.
	checkf(!GRHIGlobals.SupportsConcurrentTranslateAndSubmit,
		TEXT("Same-frame command allocator reuse requires translates to be serialised behind submission."));

	// Same-frame reuse ends with the frame: stamp everything with the frame it encoded so reset()
	// goes back to being gated on GPU retirement.
	AllocatorPool.DrainSameFrameReuse(ClosingSignal);

	PeakInUseLastFrame = AllocatorPool.ConsumePeakInUse();

	// A runtime feature level switch changes the workload wholesale, so every existing allocator is
	// sized for work that no longer runs. Retire them all, including those in use now, rather than
	// waiting for the periodic trim, which would also keep reusing the busy ones.
	const ERHIFeatureLevel::Type FeatureLevel = GetRuntimeSwitchedFeatureLevel();
	if (FeatureLevel != LastSeenFeatureLevel)
	{
		if (LastSeenFeatureLevel != ERHIFeatureLevel::Num)
		{
			const int32 NumRetired = AllocatorPool.RetireAllAllocators();
			UE_LOGF(LogMetal, Display, "Runtime feature level now %ls (was %ls): retiring %d MTL4CommandAllocator(s)",
				*LexToString(FeatureLevel), *LexToString(LastSeenFeatureLevel), NumRetired);
		}
		LastSeenFeatureLevel = FeatureLevel;
	}

	const uint64 LastRetired = LastRetiredAllocatorFrameSignal.load(std::memory_order_relaxed);
	[[maybe_unused]] int32 NumTrimmed = 0;
	const int32 TrimIntervalFrames = CVarMetalCommandAllocatorTrimIntervalFrames.GetValueOnAnyThread();
	if (TrimIntervalFrames > 0 && (ClosingSignal % uint64(TrimIntervalFrames)) == 0)
	{
		NumTrimmed = AllocatorPool.TrimAllocators(LastRetired, /*bOnlyRetired*/ false);
	}
	else if (AllocatorPool.HasRetiredAllocators())
	{
		NumTrimmed = AllocatorPool.TrimAllocators(LastRetired, /*bOnlyRetired*/ true);
	}

#if CSV_PROFILER_STATS
	uint64 AllocatedBytes = 0;
	uint32 LiveCount = 0;
	AllocatorPool.GetTrackedAllocatedSize(AllocatedBytes, LiveCount);
	CSV_CUSTOM_STAT(MetalCommandAllocator, AllocatedMB, double(AllocatedBytes) / (1024.0 * 1024.0), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(MetalCommandAllocator, LiveCount, int32(LiveCount), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(MetalCommandAllocator, PeakInUse, int32(PeakInUseLastFrame), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(MetalCommandAllocator, Trimmed, NumTrimmed, ECsvCustomStatOp::Set);
#endif
}

void FMetal4CommandQueue::MarkAllocatorFrameSignalRetiredImpl(uint64 FrameSignal)
{
	LastRetiredAllocatorFrameSignal.store(FrameSignal, std::memory_order_relaxed);
}

void FMetal4CommandQueue::AddResidencyDeferredImpl(MTL::Allocation* Resource)
{
	FScopeLock PendingLock(&ResidencyPendingLock);
	PendingResidencyChanges.Add({ NS::RetainPtr(Resource), true });
}

void FMetal4CommandQueue::RemoveResidencyDeferredImpl(MTL::Allocation* Resource)
{
	FScopeLock PendingLock(&ResidencyPendingLock);
	PendingResidencyChanges.Add({ NS::RetainPtr(Resource), false });
}

void FMetal4CommandQueue::AddResidencySetDeferredImpl(MTL::ResidencySet* InResidencySet)
{
	FScopeLock PendingLock(&ResidencyPendingLock);
	PendingResidencySetChanges.Add({ NS::RetainPtr(InResidencySet), true });
}

void FMetal4CommandQueue::RemoveResidencySetDeferredImpl(MTL::ResidencySet* InResidencySet)
{
	FScopeLock PendingLock(&ResidencyPendingLock);
	PendingResidencySetChanges.Add({ NS::RetainPtr(InResidencySet), false });
}

void FMetal4CommandQueue::FlushResidencyChanges()
{
	TArray<FPendingResidencyChange> Changes;
	TArray<FPendingResidencySetChange> SetChanges;
	{
		FScopeLock PendingLock(&ResidencyPendingLock);
		if (PendingResidencyChanges.IsEmpty() && PendingResidencySetChanges.IsEmpty())
		{
			return;
		}
		Changes = MoveTemp(PendingResidencyChanges);
		SetChanges = MoveTemp(PendingResidencySetChanges);
	}

	if (!Changes.IsEmpty())
	{
		FScopeLock Lock(&ResidencySetLock);
		for (const FPendingResidencyChange& Change : Changes)
		{
			if (Change.bAdd)
			{
				ResidencySet->addAllocation(Change.Resource.get());
			}
			else
			{
				ResidencySet->removeAllocation(Change.Resource.get());
			}
		}
		ResidencySet->commit();
	}

	if (SetChanges.IsEmpty())
	{
		return;
	}

	const int32 NumWaitingBefore = ExternalResidencySets.Num() - NumAttachedExternalResidencySets;

	for (FPendingResidencySetChange& Change : SetChanges)
	{
		MTL::ResidencySet* ChangedSet = Change.ResidencySet.get();
		const int32 Index = ExternalResidencySets.IndexOfByPredicate([ChangedSet](const FExternalResidencySet& External)
		{
			return External.ResidencySet.get() == ChangedSet;
		});

		if (Change.bAdd)
		{
			if (Index != INDEX_NONE)
			{
				++ExternalResidencySets[Index].RefCount;
			}
			else
			{
				ExternalResidencySets.Add({ MoveTemp(Change.ResidencySet), 1 });
			}
		}
		else if (ensureMsgf(Index != INDEX_NONE, TEXT("Residency set %p removed without a matching add"), ChangedSet)
			&& --ExternalResidencySets[Index].RefCount == 0)
		{
			if (ExternalResidencySets[Index].bAttached)
			{
				CommandQueue->removeResidencySet(ChangedSet);
				--NumAttachedExternalResidencySets;
			}
			// Keeps request order, so waiting sets are attached first come, first served.
			ExternalResidencySets.RemoveAt(Index);
		}
	}

	// Metal limits a queue to 32 residency sets, one of which is the global ResidencySet.
	constexpr int32 MaxExternalResidencySets = 31;
	const int32 NumToAttach = FMath::Min(ExternalResidencySets.Num(), MaxExternalResidencySets);
	for (int32 Index = 0; NumAttachedExternalResidencySets < NumToAttach; ++Index)
	{
		FExternalResidencySet& External = ExternalResidencySets[Index];
		if (!External.bAttached)
		{
			CommandQueue->addResidencySet(External.ResidencySet.get());
			External.bAttached = true;
			++NumAttachedExternalResidencySets;
		}
	}

	const int32 NumWaiting = ExternalResidencySets.Num() - NumAttachedExternalResidencySets;
	UE_CLOGF(NumWaiting > NumWaitingBefore, LogMetal, Warning,
		"Metal 4 queue residency set limit reached; %d sets (e.g. layer drawables) are not resident and will render incorrectly until a slot frees.",
		NumWaiting);
}

void FMetalCommandQueueBase::AddResidencyDeferred(MTL::Allocation* Resource)
{
	if (bIsMetal4)
	{
		static_cast<FMetal4CommandQueue*>(this)->AddResidencyDeferredImpl(Resource);
	}
}

void FMetalCommandQueueBase::RemoveResidencyDeferred(MTL::Allocation* Resource)
{
	if (bIsMetal4)
	{
		static_cast<FMetal4CommandQueue*>(this)->RemoveResidencyDeferredImpl(Resource);
	}
}

void FMetalCommandQueueBase::AddResidencySetDeferred(MTL::ResidencySet* InResidencySet)
{
	if (bIsMetal4)
	{
		static_cast<FMetal4CommandQueue*>(this)->AddResidencySetDeferredImpl(InResidencySet);
	}
}

void FMetalCommandQueueBase::RemoveResidencySetDeferred(MTL::ResidencySet* InResidencySet)
{
	if (bIsMetal4)
	{
		static_cast<FMetal4CommandQueue*>(this)->RemoveResidencySetDeferredImpl(InResidencySet);
	}
}

void FMetalCommandQueueBase::AdvanceAllocatorFrameSignal(uint64 NewFrameSignal)
{
	if (bIsMetal4)
	{
		static_cast<FMetal4CommandQueue*>(this)->AdvanceAllocatorFrameSignalImpl(NewFrameSignal);
	}
}

void FMetalCommandQueueBase::MarkAllocatorFrameSignalRetired(uint64 FrameSignal)
{
	if (bIsMetal4)
	{
		static_cast<FMetal4CommandQueue*>(this)->MarkAllocatorFrameSignalRetiredImpl(FrameSignal);
	}
}

void FMetalCommandQueueBase::AccumulateAllocatorStats(FMetalCommandAllocatorStats& IOStats)
{
	if (bIsMetal4)
	{
		static_cast<FMetal4CommandQueue*>(this)->AccumulateAllocatorStatsImpl(IOStats);
	}
}

#if STATS
void MetalUpdateCommandAllocatorStats(const FMetalCommandAllocatorStats& Stats)
{
	SET_DWORD_STAT(STAT_MetalCommandAllocatorLive, Stats.LiveCount);
	SET_DWORD_STAT(STAT_MetalCommandAllocatorFree, Stats.FreeCount);
	SET_DWORD_STAT(STAT_MetalCommandAllocatorSameFrame, Stats.SameFrameCount);
	SET_DWORD_STAT(STAT_MetalCommandAllocatorPeakInUse, Stats.PeakInUse);
	SET_MEMORY_STAT(STAT_MetalCommandAllocatorFreeMemory, Stats.FreeBytes);
	SET_MEMORY_STAT(STAT_MetalCommandAllocatorLargestFree, Stats.LargestFreeBytes);

	// Neither idle nor parked means attached to a command buffer that has not ended. Sampled
	// without a global lock, so the buckets can disagree by an allocator or two mid-frame.
	const uint32 Accounted = Stats.FreeCount + Stats.SameFrameCount;
	SET_DWORD_STAT(STAT_MetalCommandAllocatorInFlight,
		Stats.LiveCount > Accounted ? Stats.LiveCount - Accounted : 0);
}
#endif // STATS
