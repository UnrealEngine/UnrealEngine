// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateStreamProducer.h"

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
		// The producer drives its own streams, the same way a consumer drives the streams of the lanes it
		// reads. The manager owns only the lane state and, on close, the hand-off to the consumer.
		if (!Manager->OpenLaneTick(LaneId))
		{
			check(bIsInTick);
			return;
		}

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
#if UE_STATESTREAM_ALLOW_TICK_FUSING
		if (CloseMode == ETickCloseMode::AllowFuse && Manager->FuseLaneTick(LaneId))
		{
			CSV_CUSTOM_STAT(StateStream, FusedTicks, 1, ECsvCustomStatOp::Accumulate);
			return;
		}
#endif

		// Built in full before CloseLaneTick so a consumer never observes part of the lane's snapshot.
		const TArray<IStateStream*>& LaneStreams = Manager->GetStateStreams(LaneId);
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
		CSV_CUSTOM_STAT(StateStream, ClosedTicks, 1, ECsvCustomStatOp::Accumulate);
	}
}
