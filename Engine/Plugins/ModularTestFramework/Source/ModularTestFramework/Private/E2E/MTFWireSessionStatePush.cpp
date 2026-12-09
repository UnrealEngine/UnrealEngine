// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "E2E/MTFWireSession.h"

#include "E2E/MTFE2ELog.h"
#include "E2E/MTFMetricsInternal.h"
#include "E2E/MTFOpStats.h"
#include "E2E/MTFWireMessages.h"
#include "HAL/PlatformTime.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

void FMTFWireSession::HandleWorkerStatePush(const FMTFWorkerStatePush& Msg, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MTF_HandleWorkerStatePush);

	if (Msg.SessionGuid != SessionGuid)
	{
		return;
	}

	{
		FScopeLock Lock(&AdvertisedLock);
		if (RejectedSenders.Contains(Context->GetSender()))
		{
			return;
		}
	}

	// Sole Handling<FMTFWorkerStatePush> registration on this endpoint; no other consumer reads the message after this handler.
	AddStatePushMessage(Context->GetSender(), MoveTemp(const_cast<FMTFWorkerStatePush&>(Msg)));
}

void FMTFWireSession::AddStatePushMessage(const FMessageAddress& Worker, FMTFWorkerStatePush&& Message, bool bRepaired)
{
	// One lock scope (StateLock is recursive): a drain between noting the message and adding its states could move a buffer past them, and the states would be dropped as already drained.
	FScopeLock Lock(&StateLock);

	FMTFStatePushStreamTracker& Tracker = StatePushStreams.FindOrAdd(Worker);
	if (Message.States.IsEmpty())
	{
		Tracker.NoteKeepAlive(Message.MessageSequence);
	}
	else
	{
		const bool bAddStates = Tracker.NoteMessage(Message.MessageSequence);
		TArray<FMTFStatePushPayload> ReleasedReplyStates;
		Tracker.ReleaseReplyStates(ReleasedReplyStates);

		if (bAddStates)
		{
			AddStatePushes(Worker, MoveTemp(Message.States));
		}
		if (!ReleasedReplyStates.IsEmpty())
		{
			AddStatePushes(Worker, MoveTemp(ReleasedReplyStates));
		}
	}

	// A repaired message is old data and gets no age refresh. No test: live pushes keep the age fresh during a repair hold, so the skip is not observable.
	if (!bRepaired)
	{
		NoteStatePushStreamAlive(Worker);
	}
}

void FMTFWireSession::AddStatePushes(const FMessageAddress& Worker, TArray<FMTFStatePushPayload>&& States)
{
	const double NowSeconds = FPlatformTime::Seconds();
	int32 AddedCount = 0;
	int64 AddedBytes = 0;
	bool bAddedChannelState = false;
	{
		FScopeLock Lock(&StateLock);

		TMap<FName, FMTFStatePushBuffer>& WorkerBuffers = StatePushBuffers.FindOrAdd(Worker);
		for (FMTFStatePushPayload& State : States)
		{
			const int32 StateBytes = State.Payload.Num();

			// Metrics are cumulative on the worker, so the controller keeps only the latest snapshot instead of a drained stream.
			const bool bIsMetricsChannel = (State.Channel == UE::MTF::Private::GetMetricsChannelName());
			if (bIsMetricsChannel)
			{
				if (UE::MTF::Private::GetControllerMetricStore().ApplyPayload(Worker, MoveTemp(State), NowSeconds))
				{
					++AddedCount;
					AddedBytes += StateBytes;
				}
				continue;
			}

			FMTFStatePushBuffer& Buffer = WorkerBuffers.FindOrAdd(State.Channel);
			if (Buffer.Add(MoveTemp(State), NowSeconds))
			{
				++AddedCount;
				AddedBytes += StateBytes;
				bAddedChannelState = true;
			}
		}
	}

	if (bAddedChannelState)
	{
		UE::MTF::Private::GetControllerMetricStore().NoteWorkerStateChannelPush();
	}

	if (AddedCount > 0)
	{
		UE::MTF::Private::GetControllerOpStats().AddStatePushes(AddedCount, AddedBytes);
	}
}

int32 FMTFWireSession::DrainStatePushes(const FMessageAddress& Worker, FName Channel, TArray<FMTFStatePushPayload>& OutStates, bool bSkipStaleGap, bool& bOutStaleGap)
{
	bOutStaleGap = false;
	const double NowSeconds = FPlatformTime::Seconds();
	int32 DrainedCount = 0;
	int64 SkippedCount = 0;
	{
		FScopeLock Lock(&StateLock);

		// A lost message holds back every channel of the worker, so states of one worker frame are never drained apart.
		FMTFStatePushStreamTracker* Tracker = StatePushStreams.Find(Worker);
		const FMTFStatePushStreamTracker::EGap Gap = (Tracker != nullptr) ? Tracker->CheckGap(NowSeconds) : FMTFStatePushStreamTracker::EGap::None;
		if (Gap == FMTFStatePushStreamTracker::EGap::Waiting)
		{
			return 0;
		}

		if (Gap == FMTFStatePushStreamTracker::EGap::Stale)
		{
			if (!bSkipStaleGap)
			{
				bOutStaleGap = true;
				return 0;
			}
			SkippedCount = Tracker->SkipGap();

			TArray<FMTFStatePushPayload> ReleasedReplyStates;
			Tracker->ReleaseReplyStates(ReleasedReplyStates);
			if (!ReleasedReplyStates.IsEmpty())
			{
				// StateLock is recursive. Adding can create buffers, so the buffer is looked up after it.
				AddStatePushes(Worker, MoveTemp(ReleasedReplyStates));
			}
		}

		TMap<FName, FMTFStatePushBuffer>* WorkerBuffers = StatePushBuffers.Find(Worker);
		FMTFStatePushBuffer* Buffer = (WorkerBuffers != nullptr) ? WorkerBuffers->Find(Channel) : nullptr;
		if (Buffer != nullptr)
		{
			DrainedCount = Buffer->Drain(OutStates);
		}
	}

	if (SkippedCount > 0)
	{
		UE::MTF::Private::GetControllerOpStats().AddStatePushGaps(static_cast<int32>(SkippedCount));
		UE_LOGF(LogMTFE2EProc, Warning, "WireSession: state channel %ls: skipped %lld lost push messages", *Channel.ToString(), SkippedCount);
	}

	return DrainedCount;
}

int64 FMTFWireSession::GetLatestStatePushSequence(const FMessageAddress& Worker, FName Channel) const
{
	FScopeLock Lock(&StateLock);

	const TMap<FName, FMTFStatePushBuffer>* WorkerBuffers = StatePushBuffers.Find(Worker);
	const FMTFStatePushBuffer* Buffer = (WorkerBuffers != nullptr) ? WorkerBuffers->Find(Channel) : nullptr;
	return (Buffer != nullptr) ? Buffer->GetLatestSequence() : 0;
}

double FMTFWireSession::SecondsSinceStatePush(const FMessageAddress& Worker, FName Channel) const
{
	FScopeLock Lock(&StateLock);

	const TMap<FName, FMTFStatePushBuffer>* WorkerBuffers = StatePushBuffers.Find(Worker);
	const FMTFStatePushBuffer* Buffer = (WorkerBuffers != nullptr) ? WorkerBuffers->Find(Channel) : nullptr;
	return (Buffer != nullptr) ? Buffer->GetSecondsSinceReceive(FPlatformTime::Seconds()) : TNumericLimits<double>::Max();
}

void FMTFWireSession::NoteStatePushStreamAlive(const FMessageAddress& Worker)
{
	const double NowSeconds = FPlatformTime::Seconds();

	FScopeLock Lock(&StateLock);

	TMap<FName, FMTFStatePushBuffer>* WorkerBuffers = StatePushBuffers.Find(Worker);
	if (WorkerBuffers == nullptr)
	{
		return;
	}

	for (TPair<FName, FMTFStatePushBuffer>& Pair : *WorkerBuffers)
	{
		Pair.Value.NoteRolePush(NowSeconds);
	}
}

int64 FMTFWireSession::GetLastContiguousStatePushMessageSequence(const FMessageAddress& Worker) const
{
	FScopeLock Lock(&StateLock);

	const FMTFStatePushStreamTracker* Tracker = StatePushStreams.Find(Worker);
	return (Tracker != nullptr) ? Tracker->GetLastContiguousSequence() : 0;
}

void FMTFWireSession::ClearStatePushBuffers()
{
	FScopeLock Lock(&StateLock);

	// The buffers stay with a sequence floor, so a push of the old test that arrives after the clear is dropped.
	for (TPair<FMessageAddress, TMap<FName, FMTFStatePushBuffer>>& WorkerPair : StatePushBuffers)
	{
		for (TPair<FName, FMTFStatePushBuffer>& ChannelPair : WorkerPair.Value)
		{
			ChannelPair.Value.ClearKeepSequenceFloor();
		}
	}
	for (TPair<FMessageAddress, FMTFStatePushStreamTracker>& Pair : StatePushStreams)
	{
		Pair.Value.ForgetKnownMessages();
	}
}

void FMTFWireSession::AddReplyStatePushes(const FMessageAddress& Worker, int64 AfterMessageSequence, TArray<FMTFStatePushPayload>&& States)
{
	// One lock scope, like AddStatePushMessage: the hold decision and the add cannot be split by a drain.
	FScopeLock Lock(&StateLock);

	// Sequences start at 1, so 0 (no push message sent yet) never waits.
	const bool bHeld = (AfterMessageSequence != 0) && StatePushStreams.FindOrAdd(Worker).HoldReplyStates(AfterMessageSequence, States);
	if (!bHeld)
	{
		AddStatePushes(Worker, MoveTemp(States));
	}

	// The worker's reply snapshot delays its keep-alive, so the reply refreshes the push age like a push message does (as on InProcess).
	NoteStatePushStreamAlive(Worker);
}

int64 FMTFWireSession::GetLatestStatePushWorkerFrame(const FMessageAddress& Worker, FName Channel) const
{
	FScopeLock Lock(&StateLock);

	const TMap<FName, FMTFStatePushBuffer>* WorkerBuffers = StatePushBuffers.Find(Worker);
	const FMTFStatePushBuffer* Buffer = (WorkerBuffers != nullptr) ? WorkerBuffers->Find(Channel) : nullptr;
	return (Buffer != nullptr) ? Buffer->GetLatestWorkerFrame() : 0;
}

void FMTFWireSession::NoteStatePushKeepAlive(const FMessageAddress& Worker, int64 MessageSequence)
{
	FScopeLock Lock(&StateLock);

	StatePushStreams.FindOrAdd(Worker).NoteKeepAlive(MessageSequence);
}
