// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateStreamProducer.h"

#include "StateStreamDebugRenderer.h"
#include "StateStreamManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"

namespace UE::StateStream
{
	FStateStreamProducer::FStateStreamProducer(TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> InManager, uint32 InLaneId)
	:	Manager(MoveTemp(InManager))
	,	LaneId(InLaneId)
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

		Manager->ReleaseProducerLane(LaneId, *this);
	}

	void FStateStreamProducer::BeginProducerTick()
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(StateStream::BeginProducerTick);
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
		check(bIsInTick);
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
