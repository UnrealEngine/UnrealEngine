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
// FStateTreeDelegateActiveListeners
//----------------------------------------------------------------------//
FStateTreeDelegateActiveListeners::FActiveListener::FActiveListener(FStateTreeDelegateListener InListener, FSimpleDelegate InDelegate, TNotNull<const UStateTree*> InFrameStateTree, FStateTreeStateHandle InFrameRootState, FStateTreeStateHandle InOwningState, FStateTreeIndex16 InOwningNodeIndex)
	: FrameStateTree(InFrameStateTree)
	, Delegate(MoveTemp(InDelegate))
	, DispatcherID(InListener.GetBoundDispatcherID())
	, ListenerID(InListener.GetListenerID())
	, OwningState(InOwningState)
	, OwningNodeIndex(InOwningNodeIndex)
	, FrameRootState(InFrameRootState)
{}

FStateTreeDelegateActiveListeners::~FStateTreeDelegateActiveListeners()
{
	check(BroadcastingLockCount == 0);
}

bool FStateTreeDelegateActiveListeners::AddListener(FStateTreeDelegateListener Listener, FSimpleDelegate Delegate, TNotNull<const UStateTree*> FrameStateTree, FStateTreeStateHandle FrameRootState, FStateTreeStateHandle OwningState, FStateTreeIndex16 OwningNodeIndex)
{
	check(Listener.IsValid());

	for (FActiveListener& ActiveListener : Listeners)
	{
		if (ActiveListener.ListenerID == Listener.GetListenerID())
		{
			return false;
		}
	}

	Listeners.Emplace(Listener, MoveTemp(Delegate), FrameStateTree, FrameRootState, OwningState, OwningNodeIndex);
	return true;
}

void FStateTreeDelegateActiveListeners::RemoveListener(FStateTreeDelegateListener Listener, TNotNull<const UStateTree*> FrameStateTree)
{
	check(Listener.IsValid());

	FObjectKey FrameStateTreeKey = FrameStateTree;
	const int32 Index = Listeners.IndexOfByPredicate([FrameStateTreeKey, &Listener](const FActiveListener& ActiveListener)
		{
			return FrameStateTreeKey == ActiveListener.FrameStateTree && ActiveListener.ListenerID == Listener.GetListenerID();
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

void FStateTreeDelegateActiveListeners::RemoveListenersByPredicate(TFunctionRef<bool(FStateTreeStateHandle OwningState, FStateTreeIndex16 OwningNodeIndex, const UStateTree* FrameStateTree, FStateTreeStateHandle FrameRootState)> Predicate)
{
	check(BroadcastingLockCount == 0);
	Listeners.RemoveAllSwap([&](const FActiveListener& Listener)
		{
			return Predicate(Listener.OwningState, Listener.OwningNodeIndex, CastChecked<const UStateTree>(Listener.FrameStateTree.ResolveObjectPtr()), Listener.FrameRootState);
		});
}

void FStateTreeDelegateActiveListeners::BroadcastDelegate(FStateTreeDelegateDispatcher Dispatcher, TNotNull<const UStateTree*> FrameStateTree, const FStateTreeExecutionState& Exec)
{
	check(Dispatcher.IsValid());

	++BroadcastingLockCount;


	FObjectKey FrameStateTreeKey = FrameStateTree;
	for (int32 i = Listeners.Num() - 1; i >= 0; --i)
	{
		const FActiveListener& Listener = Listeners[i];
		if (Listener.OwningNodeIndex.Get() <= Exec.EnterStateFailedTaskIndex.Get()
		&& Listener.OwningNodeIndex.Get() < Exec.LastExitedNodeIndex.Get()
		&& Listener.DispatcherID == Dispatcher.GetDelegateID()
		&& Listener.FrameStateTree == FrameStateTreeKey)
		{
			Listener.Delegate.ExecuteIfBound();
		}
	}

	--BroadcastingLockCount;

	if (BroadcastingLockCount == 0)
	{
		RemoveUnboundListeners();
	}
}

void FStateTreeDelegateActiveListeners::RemoveUnboundListeners()
{
	check(BroadcastingLockCount == 0);
	if (!bContainsUnboundListeners)
	{
		return;
	}

	Listeners.RemoveAllSwap([](const FActiveListener& Listener) { return !Listener.IsValid(); });
	bContainsUnboundListeners = false;
}
