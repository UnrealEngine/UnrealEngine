// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateTreeExecutionTypes.h"
#include "StateTree.h"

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
