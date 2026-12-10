// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StateStreamProducer.h"

#include "StateStreamDebugRenderer.h"
#include "StateStreamManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"

#if DO_CHECK
namespace UE::StateStream::Private
{
	namespace
	{
		/** The producer of each write scope this thread holds, in opening order: a few at most, so only deep nesting allocates */
		thread_local TArray<const FStateStreamProducer*, TInlineAllocator<4>> ThreadScopeProducers;
	}

	bool IsInWriteScope(const FStateStreamProducer* Producer)
	{
		return Producer && ThreadScopeProducers.Contains(Producer);
	}

	bool IsInStreamWriteScope(const IStateStream& StateStream)
	{
		// Read off the producer thread: a scope on it keeps the producer alive
		const FStateStreamLane* Lane = StateStream.GetBoundLane();
		return Lane && IsInWriteScope(Lane->LaneProducer);
	}
}
#endif

namespace UE::StateStream
{
	FProducerWriteScope::FProducerWriteScope(FStateStreamProducer& InProducer)
	:	TickLock(InProducer.TickMutex)
#if DO_CHECK
	,	ScopeProducer(&InProducer)
#endif
	{
		// Read under the lock: the tick only opens and closes with the lock held exclusive
		checkf(InProducer.IsInTick(), TEXT("Write scope opened on lane %u while it is between ticks"), InProducer.GetLaneId());
#if DO_CHECK
		Private::ThreadScopeProducers.Add(ScopeProducer);
#endif
	}

	FProducerWriteScope::~FProducerWriteScope()
	{
#if DO_CHECK
		// The newest scope of the producer: a scope held in a TOptional may close out of order
		const int32 ScopeIndex = Private::ThreadScopeProducers.FindLast(ScopeProducer);
		check(ScopeIndex != INDEX_NONE);
		Private::ThreadScopeProducers.RemoveAt(ScopeIndex, EAllowShrinking::No);
#endif
	}

	FStreamWriteScope::FStreamWriteScope(IStateStream* StateStream)
	{
		// Closed code's writes run at commit, on the producer thread; a scope held there would outlive an abort
		if (!StateStream || AutoRTFM::IsClosed() || StateStream->IsHandleAccessDisabled() || StateStream->IsProducerThread())
		{
			return;
		}

		// Handle access is on, so the manager owning the lane is alive. The producer is read off its thread: the lane's owner keeps this
		// scope ahead of the producer's teardown.
		if (Private::FStateStreamLane* Lane = StateStream->GetBoundLane())
		{
			FStateStreamProducer* Producer = Lane->LaneProducer;
			if (Producer && !Producer->IsHoldingTickLock())
			{
				WriteScope.Emplace(*Producer);
			}
		}
	}

	FStreamWriteScope::FStreamWriteScope(FStateStreamProducer* Producer)
	{
		if (Producer && !AutoRTFM::IsClosed() && !Producer->IsProducerThread() && !Producer->IsHoldingTickLock())
		{
			WriteScope.Emplace(*Producer);
		}
	}

	FEntityCreationScope::FEntityCreationScope(FStateStreamProducer* InProducer)
	{
		if (InProducer && !AutoRTFM::IsClosed() && InProducer->IsProducerThread())
		{
			ScopeProducer = InProducer;
			ScopeProducer->OpenCreations.fetch_add(1, std::memory_order_relaxed);
		}
	}

	FEntityCreationScope::~FEntityCreationScope()
	{
		if (ScopeProducer)
		{
			ScopeProducer->OpenCreations.fetch_sub(1, std::memory_order_relaxed);
		}
	}

	FStateStreamProducer::FStateStreamProducer(TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> InManager, uint32 InLaneId)
	:	Manager(MoveTemp(InManager))
	,	LaneId(InLaneId)
	,	ThreadValidator(Private::GetProducerThreadValidator(InLaneId))
	{
		check(Manager.IsValid());
		Manager->ClaimProducerLane(LaneId, *this);
	}

	FStateStreamProducer::~FStateStreamProducer()
	{
		// The owner closes the tick: EndProducerTick needs a time this destructor has no way to supply, and
		// silently dropping an open tick would strand whatever was written into it.
		checkf(!IsInTick(),
			TEXT("State stream producer for lane %u destroyed mid-tick - call EndProducerTick(Time, ETickCloseMode::Force) first"), LaneId);
		checkf(!HasWriteScopes(), TEXT("State stream producer for lane %u destroyed while a write scope holds it"), LaneId);

		Manager->ReleaseProducerLane(LaneId, *this);
	}

	FProducerTickLock FStateStreamProducer::LockProducerTick()
	{
#if DO_CHECK
		// A shared lock this thread holds would never let the exclusive one through
		checkf(!Private::IsInWriteScope(this), TEXT("Lane %u opens or closes its tick inside one of its own write scopes"), LaneId);
#endif
		if (!TickMutex.TryLock())
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(StateStream::WaitWriteScopes);
			TickMutex.Lock();
		}
		return FProducerTickLock(TickMutex);
	}

	FProducerTickLock FStateStreamProducer::SealProducerTick(StateStreamTime Time, ETickCloseMode CloseMode)
	{
		// Held across both, and handed to the caller: the nested locks of the close and the open are recursive
		FProducerTickLock TickLock = LockProducerTick();
		EndProducerTick(Time, CloseMode);
		BeginProducerTick();
		if (AutoRTFM::IsClosed())
		{
			// An abort would never let a lock held by closed code go
			TickLock.ReleaseTickLock();
		}
		return TickLock;
	}

	void FStateStreamProducer::BeginProducerTick()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(StateStream::BeginProducerTick);
		const FProducerTickLock TickLock = LockProducerTick();
		const FScopedProducerTiming Timing(LaneId, EProducerTimingStep::Open);
		// The producer drives its own streams, the same way a consumer drives the streams of the lanes it
		// reads. The manager owns only the lane state and, on close, the hand-off to the consumer.
		Manager->OpenLaneTick(LaneId);
		check(!bIsInTick);
		bIsInTick = true;

		for (IStateStream* Stream : Manager->GetStateStreams(LaneId))
		{
			Stream->GetProducerProxy().OpenCurrentTick();
		}
	}

	void FStateStreamProducer::EndProducerTick(StateStreamTime Time, ETickCloseMode CloseMode)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(StateStream::EndProducerTick);
		// Held through the debug refresh too, which reads what the write scopes write
		const FProducerTickLock TickLock = LockProducerTick();
		check(bIsInTick);
		ensureMsgf(!IsCreatingEntities(), TEXT("Lane %u closed its tick inside an entity creation: the entity is published without its proxy, its build's ")
			TEXT("writes or its render command (a proxy build issuing a scene update?)"), LaneId);
		const TArray<IStateStream*>& LaneStreams = Manager->GetStateStreams(LaneId);
		{
			const FScopedProducerTiming Timing(LaneId, EProducerTimingStep::Close);
			Manager->CheckRetainedTicks(LaneId);
			{
				// Built in full before CloseLaneTick so a consumer never observes part of the lane's snapshot.
				TArray<FPublishedProducerTick> Batch;
				Batch.Reserve(LaneStreams.Num());
				for (IStateStream* Stream : LaneStreams)
				{
					if (TRefCountPtr<FStateStreamTick> ClosedTick = Stream->GetProducerProxy().CloseCurrentTick(Time))
					{
						Batch.Add(FPublishedProducerTick{Stream, MoveTemp(ClosedTick)});
					}
				}

				Manager->CloseLaneTick(LaneId, MoveTemp(Batch));
				bIsInTick = false;
				IStateStreamDebugRenderer::GetDebugTimings().AddProducerTick(LaneId);
				CSV_CUSTOM_STAT(StateStream, ClosedTicks, 1, ECsvCustomStatOp::Accumulate);
			}
		}

		// Outside the timed close: the snapshots the stat asks for are not part of the cost it draws
		for (IStateStream* Stream : LaneStreams)
		{
			Stream->GetProducerProxy().RefreshDebugData();
		}
	}
}
