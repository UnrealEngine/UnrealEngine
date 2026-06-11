// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "State.h"
#include "StateMachine.h"

#include "StateMachineTestSuite.test_mock_state.gen.h"
#include "StateMachineTestSuite.test_mock_state_machine.gen.h"
#include "StateMachineTestSuite.test_mock_state_event.gen.h"

namespace UE::VerseStateMachine::Test
{

// ─────────────────────────────────────────────────────────────────────
// Event Log
// ─────────────────────────────────────────────────────────────────────

/** A single recorded event from a mock state. */
struct FTestLogEntry
{
	FName StateName;
	FName EventType;

	bool operator==(const FTestLogEntry& Other) const
	{
		return StateName == Other.StateName && EventType == Other.EventType;
	}
};

/** Shared event log that mock states write to. Provides order and containment checks. */
struct FTestLog
{
	TArray<FTestLogEntry> Entries;

	void Add(FName StateName, FName EventType);
	void Reset();
	bool Contains(FName StateName, FName EventType) const;

	/** Returns true if (FirstState:FirstEvent) appears before (SecondState:SecondEvent). */
	bool IsBefore(FName FirstState, FName FirstEvent, FName SecondState, FName SecondEvent) const;

	/** Returns the index of the first matching entry, or INDEX_NONE. */
	int32 IndexOf(FName StateName, FName EventType) const;

	/** Counts how many times this event was logged. */
	int32 Count(FName StateName, FName EventType) const;

	FString ToString() const;
};

namespace TestEvents
{
	extern const FName OnEnter;
	extern const FName OnExit;
	extern const FName OnReceive;
}

} // namespace UE::VerseStateMachine::Test

// ─────────────────────────────────────────────────────────────────────
// Verse Native Types
// ─────────────────────────────────────────────────────────────────────

namespace verse
{
	/**
	 * Mock state for C++ tests. Records callbacks to a shared FTestLog.
	 * ReceiveResult can be set per-state to test Consume/Preserve/Continue propagation.
	 */
	class test_mock_state : public state
	{
		TEST_MOCK_STATE_DEF();

	public:
		FName TestName;
		TSharedPtr<UE::VerseStateMachine::Test::FTestLog> TestLog;
		Estate_receive_result ReceiveResult = Estate_receive_result::Continue;

		/** Optional: callback fired during OnEnter, for testing transitions-during-transitions. */
		TFunction<void()> OnEnterCallback;
		/** Optional: callback fired during OnExit, for testing transitions-during-transitions. */
		TFunction<void()> OnExitCallback;

		virtual void OnEnter() override;
		virtual void OnExit() override;
		virtual Estate_receive_result OnReceive(TInterfaceInstance<state_event> StateEvent) override;
	};

	/**
	 * Mock state machine exposing TransitionToInternal for direct C++ test access.
	 */
	class test_mock_state_machine : public state_machine
	{
		TEST_MOCK_STATE_MACHINE_DEF();

	public:
		void TestTransitionTo(const TArray<TNonNullPtr<verse::state>>& Leaves);
		void TestTransitionUnder(TNonNullPtr<verse::state> Parent, const TArray<TNonNullPtr<verse::state>>& Leaves);
		bool TestIsStateActive(TNonNullPtr<verse::state> State) const;
	};

	/**
	 * Minimal type implementing the state_event interface for SendUp/SendDown tests.
	 */
	class test_mock_state_event : public UObject
	{
		TEST_MOCK_STATE_EVENT_DEF();
	};
}

#endif // WITH_EDITOR
