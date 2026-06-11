// Copyright Epic Games, Inc. All Rights Reserved.


#include "VerseStateMachineCppTestTypes.h"

#include "VerseStateMachine.StateMachine.gen.h"

#include "StateMachineTestSuite.test_mock_state.gen.ipp"
#include "StateMachineTestSuite.test_mock_state_machine.gen.ipp"
#include "StateMachineTestSuite.test_mock_state_event.gen.ipp"

#if WITH_EDITOR

namespace UE::VerseStateMachine::Test::TestEvents
{
	const FName OnEnter("OnEnter");
	const FName OnExit("OnExit");
	const FName OnReceive("OnReceive");
}

// ─────────────────────────────────────────────────────────────────────
// FTestLog
// ─────────────────────────────────────────────────────────────────────

namespace UE::VerseStateMachine::Test
{

void FTestLog::Add(FName StateName, FName EventType)
{
	Entries.Add({ StateName, EventType });
}

void FTestLog::Reset()
{
	Entries.Empty();
}

bool FTestLog::Contains(FName StateName, FName EventType) const
{
	return Entries.ContainsByPredicate([&](const FTestLogEntry& Entry)
	{
		return Entry.StateName == StateName && Entry.EventType == EventType;
	});
}

bool FTestLog::IsBefore(FName FirstState, FName FirstEvent, FName SecondState, FName SecondEvent) const
{
	TOptional<int32> FirstIdx;
	TOptional<int32> SecondIdx;
	for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
	{
		if (!FirstIdx.IsSet() && Entries[EntryIndex].StateName == FirstState && Entries[EntryIndex].EventType == FirstEvent)
		{
			FirstIdx = EntryIndex;
		}
		if (!SecondIdx.IsSet() && Entries[EntryIndex].StateName == SecondState && Entries[EntryIndex].EventType == SecondEvent)
		{
			SecondIdx = EntryIndex;
		}
	}
	return FirstIdx.IsSet() && SecondIdx.IsSet() && FirstIdx.GetValue() < SecondIdx.GetValue();
}

int32 FTestLog::IndexOf(FName StateName, FName EventType) const
{
	return Entries.IndexOfByPredicate([&](const FTestLogEntry& Entry)
	{
		return Entry.StateName == StateName && Entry.EventType == EventType;
	});
}

int32 FTestLog::Count(FName StateName, FName EventType) const
{
	int32 Result = 0;
	for (const FTestLogEntry& Entry : Entries)
	{
		if (Entry.StateName == StateName && Entry.EventType == EventType)
		{
			++Result;
		}
	}
	return Result;
}

FString FTestLog::ToString() const
{
	FString Result;
	for (const FTestLogEntry& Entry : Entries)
	{
		if (!Result.IsEmpty())
		{
			Result += TEXT(", ");
		}
		Result += FString::Printf(TEXT("%s:%s"), *Entry.StateName.ToString(), *Entry.EventType.ToString());
	}
	return Result;
}

} // namespace UE::VerseStateMachine::Test

// ─────────────────────────────────────────────────────────────────────
// Verse Native Types
// ─────────────────────────────────────────────────────────────────────

namespace verse
{
	TEST_MOCK_STATE_IMPL();
	TEST_MOCK_STATE_MACHINE_IMPL();
	TEST_MOCK_STATE_EVENT_IMPL();

	void test_mock_state::OnEnter()
	{
		Super::OnEnter();
		if (TestLog)
		{
			TestLog->Add(TestName, UE::VerseStateMachine::Test::TestEvents::OnEnter);
		}
		if (OnEnterCallback)
		{
			OnEnterCallback();
		}
	}

	void test_mock_state::OnExit()
	{
		if (TestLog)
		{
			TestLog->Add(TestName, UE::VerseStateMachine::Test::TestEvents::OnExit);
		}
		if (OnExitCallback)
		{
			OnExitCallback();
		}
		Super::OnExit();
	}

	Estate_receive_result test_mock_state::OnReceive(TInterfaceInstance<state_event> StateEvent)
	{
		Super::OnReceive(StateEvent);
		if (TestLog)
		{
			TestLog->Add(TestName, UE::VerseStateMachine::Test::TestEvents::OnReceive);
		}
		return ReceiveResult;
	}

	void test_mock_state_machine::TestTransitionTo(const TArray<TNonNullPtr<verse::state>>& Leaves)
	{
		if (StateMachine::AreChildStatesOf(Leaves, this).IsSet())
		{
			Transition_NoCheck(Leaves, this);
		}
	}

	void test_mock_state_machine::TestTransitionUnder(TNonNullPtr<verse::state> Parent, const TArray<TNonNullPtr<verse::state>>& Leaves)
	{
		if (IsStateActive(Parent).IsSet()
			&& StateMachine::AreChildStatesOf(Leaves, Parent).IsSet())
		{
			Transition_NoCheck(Leaves, Parent);
		}
	}

	bool test_mock_state_machine::TestIsStateActive(TNonNullPtr<verse::state> State) const
	{
		return IsStateActive(State).IsSet();
	}
	

} // namespace verse

#endif // WITH_EDITOR
