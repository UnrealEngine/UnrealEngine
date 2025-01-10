// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateTreeExecutionTypes.h"
#include "StateTree.h"
#include "StateTreeDelegate.h"

const FStateTreeExternalDataHandle FStateTreeExternalDataHandle::Invalid = FStateTreeExternalDataHandle();

#if WITH_STATETREE_TRACE
const FStateTreeInstanceDebugId FStateTreeInstanceDebugId::Invalid = FStateTreeInstanceDebugId();
#endif // WITH_STATETREE_TRACE

//----------------------------------------------------------------------//
// FStateTreeTransitionSource
//----------------------------------------------------------------------//
FStateTreeTransitionSource::FStateTreeTransitionSource(
	const UStateTree* StateTree,
	const EStateTreeTransitionSourceType SourceType,
	const FStateTreeIndex16 TransitionIndex,
	const FStateTreeStateHandle TargetState,
	const EStateTreeTransitionPriority Priority
	)
	: Asset(StateTree)
	, SourceType(SourceType)
	, TransitionIndex(TransitionIndex)
	, TargetState(TargetState)
	, Priority(Priority)
{
}

//----------------------------------------------------------------------//
// FStateTreeTransitionResult
//----------------------------------------------------------------------//
FStateTreeTransitionResult::FStateTreeTransitionResult(const FRecordedStateTreeTransitionResult& RecordedTransition)
{
	for (int32 RecordedFrameIndex = 0; RecordedFrameIndex < RecordedTransition.NextActiveFrames.Num(); RecordedFrameIndex++)
	{
		const FRecordedStateTreeExecutionFrame& RecordedExecutionFrame = RecordedTransition.NextActiveFrames[RecordedFrameIndex];
		NextActiveFrames.Add(RecordedExecutionFrame);

		FStateTreeFrameStateSelectionEvents StateTreeFrameStateSelectionEvents;

		for (int32 EventIdx = 0; EventIdx < RecordedExecutionFrame.EventIndices.Num(); EventIdx++)
		{
			if (RecordedTransition.NextActiveFrameEvents.IsValidIndex(EventIdx))
			{
				const FStateTreeEvent& RecordedStateTreeEvent = RecordedTransition.NextActiveFrameEvents[EventIdx];
				StateTreeFrameStateSelectionEvents.Events[EventIdx] = FStateTreeSharedEvent(RecordedStateTreeEvent);
			}
		}

		NextActiveFrameEvents.Add(MoveTemp(StateTreeFrameStateSelectionEvents));
	}

	SourceState = RecordedTransition.SourceState;
	TargetState = RecordedTransition.SourceState;
	Priority = RecordedTransition.Priority;
	SourceStateTree = RecordedTransition.SourceStateTree;
	SourceRootState = RecordedTransition.SourceRootState;
}

//----------------------------------------------------------------------//
// FRecordedStateTreeTransitionResult
//----------------------------------------------------------------------//
FRecordedStateTreeTransitionResult::FRecordedStateTreeTransitionResult(const FStateTreeTransitionResult& Transition)
{
	check(Transition.NextActiveFrames.Num() == Transition.NextActiveFrameEvents.Num());

	for (int32 FrameIndex = 0; FrameIndex < Transition.NextActiveFrames.Num(); FrameIndex++)
	{
		const FStateTreeExecutionFrame& ExecutionFrame = Transition.NextActiveFrames[FrameIndex];
		const FStateTreeFrameStateSelectionEvents& StateSelectionEvents = Transition.NextActiveFrameEvents[FrameIndex];

		FRecordedStateTreeExecutionFrame& RecordedFrame = NextActiveFrames.Emplace_GetRef(ExecutionFrame);

		for (int32 StateIndex = 0; StateIndex < ExecutionFrame.ActiveStates.Num(); StateIndex++)
		{
			const FStateTreeEvent* Event = StateSelectionEvents.Events[StateIndex].Get();
			if (Event)
			{
				const int32 EventIndex = NextActiveFrameEvents.Add(*Event);
				RecordedFrame.EventIndices[StateIndex] = static_cast<uint8>(EventIndex);
			}
		}
	}

	SourceState = Transition.SourceState;
	TargetState = Transition.SourceState;
	Priority = Transition.Priority;
	SourceStateTree = Transition.SourceStateTree;
	SourceRootState = Transition.SourceRootState;
}


//----------------------------------------------------------------------//
// FStateTreeExecutionState
//----------------------------------------------------------------------//
UE::StateTree::FActiveStatePath FStateTreeExecutionState::GetActiveStatePath() const
{
	int32 NewNum = 0;
	for (const FStateTreeExecutionFrame& Frame : ActiveFrames)
	{
		NewNum += Frame.ActiveStates.Num();
	}

	if (NewNum == 0 || ActiveFrames[0].StateTree == nullptr)
	{
		return UE::StateTree::FActiveStatePath();
	}

	TArray<UE::StateTree::FActiveStatePath::FElement> Elements;
	Elements.Reserve(NewNum);

	for (const FStateTreeExecutionFrame& Frame : ActiveFrames)
	{
		for (int32 StateIndex = 0; StateIndex < Frame.ActiveStates.Num(); ++StateIndex)
		{
			Elements.Emplace(Frame.ActiveStates.States[StateIndex], Frame.ActiveStates.StateIds[StateIndex]);
		}
	}

	return UE::StateTree::FActiveStatePath(ActiveFrames[0].StateTree, MoveTemp(Elements));
}

UE::StateTree::FScheduledTickHandle FStateTreeExecutionState::AddScheduledTickRequest(FStateTreeScheduledTick ScheduledTick)
{
	UE::StateTree::FScheduledTickHandle Result = UE::StateTree::FScheduledTickHandle::GenerateNewHandle();
	ScheduledTickRequests.Emplace(Result, ScheduledTick);
	CacheScheduledTickRequest();
	return Result;
}

bool FStateTreeExecutionState::UpdateScheduledTickRequest(UE::StateTree::FScheduledTickHandle Handle, FStateTreeScheduledTick ScheduledTick)
{
	FScheduledTickRequest* Found = ScheduledTickRequests.FindByPredicate([Handle](const FScheduledTickRequest& Other) { return Other.Handle == Handle; });
	if (Found && Found->ScheduledTick != ScheduledTick)
	{
		Found->ScheduledTick = ScheduledTick;
		CacheScheduledTickRequest();
		return true;
	}
	return false;
}

bool FStateTreeExecutionState::RemoveScheduledTickRequest(UE::StateTree::FScheduledTickHandle Handle)
{
	const int32 IndexOf = ScheduledTickRequests.IndexOfByPredicate([Handle](const FScheduledTickRequest& Other) { return Other.Handle == Handle; });
	if (IndexOf != INDEX_NONE)
	{
		ScheduledTickRequests.RemoveAtSwap(IndexOf);
		CacheScheduledTickRequest();
	}
	return IndexOf != INDEX_NONE;
}

void FStateTreeExecutionState::CacheScheduledTickRequest()
{
	auto GetBestRequest = [](TConstArrayView<FScheduledTickRequest> ScheduledTickRequests)
		{
			const int32 ScheduledTickRequestsNum = ScheduledTickRequests.Num();
			if (ScheduledTickRequestsNum == 0)
			{
				return FStateTreeScheduledTick();
			}
			if (ScheduledTickRequestsNum == 1)
			{
				return ScheduledTickRequests[0].ScheduledTick;
			}

			for (const FScheduledTickRequest& Request : ScheduledTickRequests)
			{
				if (Request.ScheduledTick.ShouldTickEveryFrames())
				{
					return Request.ScheduledTick;
				}
			}

			for (const FScheduledTickRequest& Request : ScheduledTickRequests)
			{
				if (Request.ScheduledTick.ShouldTickOnceNextFrame())
				{
					return Request.ScheduledTick;
				}
			}

			TOptional<float> CustomTickRate;
			for (const FScheduledTickRequest& Request : ScheduledTickRequests)
			{
				const float CachedTickRate = Request.ScheduledTick.GetTickRate();
				CustomTickRate = CustomTickRate.IsSet() ? FMath::Min(CustomTickRate.GetValue(), CachedTickRate) : CachedTickRate;
			}
			return FStateTreeScheduledTick::MakeCustomTickRate(CustomTickRate.GetValue());
		};

	CachedScheduledTickRequest = GetBestRequest(ScheduledTickRequests);
}

//----------------------------------------------------------------------//
// FStateTreeExecutionFrame
//----------------------------------------------------------------------//
FStateTreeExecutionFrame::FStateTreeExecutionFrame(const FRecordedStateTreeExecutionFrame& RecordedExecutionFrame)
{
	StateTree = RecordedExecutionFrame.StateTree;
	RootState = RecordedExecutionFrame.RootState;
	ActiveStates = RecordedExecutionFrame.ActiveStates;
	bIsGlobalFrame = RecordedExecutionFrame.bIsGlobalFrame;
}

//----------------------------------------------------------------------//
// FRecordedStateTreeExecutionFrame
//----------------------------------------------------------------------//
FRecordedStateTreeExecutionFrame::FRecordedStateTreeExecutionFrame(const FStateTreeExecutionFrame& ExecutionFrame)
{
	StateTree = ExecutionFrame.StateTree;
	RootState = ExecutionFrame.RootState;
	ActiveStates = ExecutionFrame.ActiveStates;
	bIsGlobalFrame = ExecutionFrame.bIsGlobalFrame;
}

//----------------------------------------------------------------------//
// FStateTreeScheduledTick
//----------------------------------------------------------------------//
FStateTreeScheduledTick FStateTreeScheduledTick::MakeSleep()
{
	return FStateTreeScheduledTick(UE_FLOAT_NON_FRACTIONAL);
}

FStateTreeScheduledTick FStateTreeScheduledTick::MakeEveryFrames()
{
	return FStateTreeScheduledTick(0.0f);
}

FStateTreeScheduledTick FStateTreeScheduledTick::MakeNextFrame()
{
	return FStateTreeScheduledTick(UE_KINDA_SMALL_NUMBER);
}

FStateTreeScheduledTick FStateTreeScheduledTick::MakeCustomTickRate(float DeltaTime)
{
	ensureMsgf(DeltaTime >= 0.0f, TEXT("Use a value greater than zero."));
	if (DeltaTime > 0.0f)
	{
		return FStateTreeScheduledTick(DeltaTime);
	}
	return MakeEveryFrames();
}

bool FStateTreeScheduledTick::ShouldSleep() const
{
	return NextDeltaTime >= UE_FLOAT_NON_FRACTIONAL;
}

bool FStateTreeScheduledTick::ShouldTickEveryFrames() const
{
	return NextDeltaTime == 0.0f;
}

bool FStateTreeScheduledTick::ShouldTickOnceNextFrame() const
{
	return NextDeltaTime == UE_KINDA_SMALL_NUMBER;
}

bool FStateTreeScheduledTick::HasCustomTickRate() const
{
	return NextDeltaTime > 0.0f;
}

float FStateTreeScheduledTick::GetTickRate() const
{
	return NextDeltaTime;
}

//----------------------------------------------------------------------//
// FScheduledTickHandle
//----------------------------------------------------------------------//
UE::StateTree::FScheduledTickHandle UE::StateTree::FScheduledTickHandle::GenerateNewHandle()
{
	static std::atomic<uint32> Value = 0;

	uint32 Result = 0;
	UE_AUTORTFM_OPEN
	{
		Result = ++Value;

		// Check that we wrap round to 0, because we reserve 0 for invalid.
		if (Result == 0)
		{
			Result = ++Value;
		}
	};

	return FScheduledTickHandle(Result);
}


//----------------------------------------------------------------------//
// FStateTreeDelegateActiveListeners
//----------------------------------------------------------------------//
FStateTreeDelegateActiveListeners::FActiveListener::FActiveListener(const FStateTreeDelegateListener& InListener, FSimpleDelegate InDelegate, TNotNull<const UStateTree*> InFrameStateTree, FStateTreeStateHandle InFrameRootState, FStateTreeStateHandle InOwningState, FStateTreeIndex16 InOwningNodeIndex)
	: Listener(InListener)
	, Delegate(MoveTemp(InDelegate))
	, OwningState(InOwningState)
	, OwningNodeIndex(InOwningNodeIndex)
	, FrameStateTree(InFrameStateTree)
	, FrameRootState(InFrameRootState)
{}

FStateTreeDelegateActiveListeners::~FStateTreeDelegateActiveListeners()
{
	check(BroadcastingLockCount == 0);
}

void FStateTreeDelegateActiveListeners::Add(const FStateTreeDelegateListener& Listener, FSimpleDelegate Delegate, TNotNull<const UStateTree*> FrameStateTree, FStateTreeStateHandle FrameRootState, FStateTreeStateHandle OwningState, FStateTreeIndex16 OwningNodeIndex)
{
	check(Listener.IsValid());
	Remove(Listener);
	Listeners.Emplace(Listener, MoveTemp(Delegate), FrameStateTree, FrameRootState, OwningState, OwningNodeIndex);
}

void FStateTreeDelegateActiveListeners::Remove(const FStateTreeDelegateListener& Listener)
{
	check(Listener.IsValid());

	const int32 Index = Listeners.IndexOfByPredicate([Listener](const FActiveListener& ActiveListener)
		{
			return ActiveListener.Listener == Listener;
		});

	if (Index == INDEX_NONE)
	{
		return;
	}

	if (BroadcastingLockCount > 0)
	{
		Listeners[Index] = FActiveListener();
		bContainsUnboundListeners = true;
	}
	else
	{
		Listeners.RemoveAtSwap(Index);
	}
}

void FStateTreeDelegateActiveListeners::RemoveByPredicate(TFunctionRef<bool(FStateTreeStateHandle OwningState, FStateTreeIndex16 OwningNodeIndex, const UStateTree* FrameStateTree, FStateTreeStateHandle FrameRootState)> Predicate)
{
	check(BroadcastingLockCount == 0);
	Listeners.RemoveAllSwap([&](const FActiveListener& Listener)
		{
			return Predicate(Listener.OwningState, Listener.OwningNodeIndex, CastChecked<const UStateTree>(Listener.FrameStateTree.ResolveObjectPtr()), Listener.FrameRootState);
		});
}

void FStateTreeDelegateActiveListeners::BroadcastDelegate(const FStateTreeDelegateDispatcher& Dispatcher, const FStateTreeExecutionState& Exec)
{
	check(Dispatcher.IsValid());

	++BroadcastingLockCount;

	const int32 NumListeners = Listeners.Num();
	for (int32 Index = 0; Index < NumListeners; ++Index)
	{
		FActiveListener& Listener = Listeners[Index];
		if (Listener.Listener.GetDispatcher() == Dispatcher
			&& Listener.OwningNodeIndex.Get() <= Exec.EnterStateFailedTaskIndex.Get()
			&& Listener.OwningNodeIndex.Get() < Exec.LastExitedNodeIndex.Get())
		{
			if (Exec.ActiveFrames.ContainsByPredicate(
				[&Listener](const FStateTreeExecutionFrame& Other)
				{
					return Other.RootState == Listener.FrameRootState && FObjectKey(Other.StateTree) == Listener.FrameStateTree;
				}))
			{
				Listener.Delegate.ExecuteIfBound();
			}
		}
	}

	--BroadcastingLockCount;

	if (BroadcastingLockCount == 0)
	{
		RemoveUnbounds();
	}
}

void FStateTreeDelegateActiveListeners::RemoveUnbounds()
{
	check(BroadcastingLockCount == 0);
	if (!bContainsUnboundListeners)
	{
		return;
	}

	Listeners.RemoveAllSwap([](const FActiveListener& Listener) { return !Listener.IsValid(); });
	bContainsUnboundListeners = false;
}
