// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseStateMachineCppTest.h"

#include "StateMachine.state_receive_result.gen.h"

#if WITH_EDITOR
#define LOCTEXT_NAMESPACE "VerseStateMachineTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::VerseStateMachine::Test
{

// ═══════════════════════════════════════════════════════════════════════
//  TransitionTo Tests
// ═══════════════════════════════════════════════════════════════════════

/**
 * BasicTransition: SM with 2 flat leaves. Transition A→B→empty.
 *
 *   SM
 *   ├── A
 *   └── B
 */
struct FTest_TransitionTo_Basic : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* A = NewMockState(TEXT("A"), SM);
		verse::test_mock_state* B = NewMockState(TEXT("B"), SM);

		// Step 1 — enter A
		SM->TestTransitionTo({ A });
		AITEST_TRUE(TEXT("A:OnEnter"), Log->Contains(TEXT("A"), TestEvents::OnEnter));
		AITEST_FALSE(TEXT("B should not enter"), Log->Contains(TEXT("B"), TestEvents::OnEnter));
		ClearLog();

		// Step 2 — A→B
		SM->TestTransitionTo({ B });
		AITEST_TRUE(TEXT("A:OnExit"), Log->Contains(TEXT("A"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("B:OnEnter"), Log->Contains(TEXT("B"), TestEvents::OnEnter));
		AITEST_TRUE(TEXT("exit before enter"), Log->IsBefore(TEXT("A"), TestEvents::OnExit,
		                                                    TEXT("B"), TestEvents::OnEnter));
		ClearLog();

		// Step 3 — stop
		SM->TestTransitionTo({});
		AITEST_TRUE(TEXT("B:OnExit on stop"), Log->Contains(TEXT("B"), TestEvents::OnExit));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_Basic,
	"System.VerseStateMachine.TransitionTo.Basic");

// ─────────────────────────────────────────────────────────────────────

/**
 * ExitOrder: OnExit is called leaf-first (deepest child before parent).
 *
 *   SM ── Root ── Child ── Leaf
 */
struct FTest_TransitionTo_ExitOrder : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root  = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* Child = NewMockState(TEXT("Child"), Root);
		verse::test_mock_state* Leaf  = NewMockState(TEXT("Leaf"), Child);

		SM->TestTransitionTo({ Leaf });
		ClearLog();

		SM->TestTransitionTo({});

		AITEST_TRUE(TEXT("Leaf exits before Child"), Log->IsBefore(TEXT("Leaf"), TestEvents::OnExit,
		                                                          TEXT("Child"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("Child exits before Root"), Log->IsBefore(TEXT("Child"), TestEvents::OnExit,
		                                                          TEXT("Root"), TestEvents::OnExit));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_ExitOrder,
	"System.VerseStateMachine.TransitionTo.ExitOrder");

// ─────────────────────────────────────────────────────────────────────

/**
 * EnterOrder: OnEnter is called root-first (parent before child).
 *
 *   SM ── Root ── Child ── Leaf
 */
struct FTest_TransitionTo_EnterOrder : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root  = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* Child = NewMockState(TEXT("Child"), Root);
		verse::test_mock_state* Leaf  = NewMockState(TEXT("Leaf"), Child);

		SM->TestTransitionTo({ Leaf });

		AITEST_TRUE(TEXT("Root enters before Child"), Log->IsBefore(TEXT("Root"), TestEvents::OnEnter,
		                                                           TEXT("Child"), TestEvents::OnEnter));
		AITEST_TRUE(TEXT("Child enters before Leaf"), Log->IsBefore(TEXT("Child"), TestEvents::OnEnter,
		                                                           TEXT("Leaf"), TestEvents::OnEnter));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_EnterOrder,
	"System.VerseStateMachine.TransitionTo.EnterOrder");

// ─────────────────────────────────────────────────────────────────────

/**
 * SharedAncestor: When transitioning between siblings, the shared ancestor does NOT exit/enter.
 *
 *   SM ── Root ─┬─ A
 *               └─ B
 */
struct FTest_TransitionTo_SharedAncestor : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* A    = NewMockState(TEXT("A"), Root);
		verse::test_mock_state* B    = NewMockState(TEXT("B"), Root);

		SM->TestTransitionTo({ A });
		ClearLog();

		SM->TestTransitionTo({ B });

		AITEST_FALSE(TEXT("Root should NOT exit"), Log->Contains(TEXT("Root"), TestEvents::OnExit));
		AITEST_FALSE(TEXT("Root should NOT enter again"), Log->Contains(TEXT("Root"), TestEvents::OnEnter));
		AITEST_TRUE(TEXT("A exits"), Log->Contains(TEXT("A"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("B enters"), Log->Contains(TEXT("B"), TestEvents::OnEnter));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_SharedAncestor,
	"System.VerseStateMachine.TransitionTo.SharedAncestor");

// ─────────────────────────────────────────────────────────────────────

/**
 * ToEmpty: TransitionTo({}) exits all active states.
 *
 *   SM ── Root ── Leaf
 */
struct FTest_TransitionTo_ToEmpty : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* Leaf = NewMockState(TEXT("Leaf"), Root);

		SM->TestTransitionTo({ Leaf });
		ClearLog();

		SM->TestTransitionTo({});

		AITEST_TRUE(TEXT("Leaf exits"), Log->Contains(TEXT("Leaf"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("Root exits"), Log->Contains(TEXT("Root"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("Leaf before Root"), Log->IsBefore(TEXT("Leaf"), TestEvents::OnExit,
		                                                   TEXT("Root"), TestEvents::OnExit));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_ToEmpty,
	"System.VerseStateMachine.TransitionTo.ToEmpty");

// ─────────────────────────────────────────────────────────────────────

/**
 * SiblingTransition: Direct sibling swap under the same parent.
 *
 *   SM ─┬─ A
 *       └─ B
 */
struct FTest_TransitionTo_Sibling : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* A = NewMockState(TEXT("A"), SM);
		verse::test_mock_state* B = NewMockState(TEXT("B"), SM);

		SM->TestTransitionTo({ A });
		ClearLog();

		SM->TestTransitionTo({ B });

		AITEST_TRUE(TEXT("A:OnExit"), Log->Contains(TEXT("A"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("B:OnEnter"), Log->Contains(TEXT("B"), TestEvents::OnEnter));
		AITEST_EQUAL(TEXT("Only 2 events"), Log->Entries.Num(), 2);
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_Sibling,
	"System.VerseStateMachine.TransitionTo.Sibling");

// ─────────────────────────────────────────────────────────────────────

/**
 * DeepNested: Multi-level nested state transitions.
 *
 *   SM ── A ── B ── C ── D (leaf)
 *   Transition to SM ── A ── B ── E (leaf)
 *   C and D should exit, E should enter. A and B stay.
 */
struct FTest_TransitionTo_DeepNested : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* A = NewMockState(TEXT("A"), SM);
		verse::test_mock_state* B = NewMockState(TEXT("B"), A);
		verse::test_mock_state* C = NewMockState(TEXT("C"), B);
		verse::test_mock_state* D = NewMockState(TEXT("D"), C);
		verse::test_mock_state* E = NewMockState(TEXT("E"), B);

		SM->TestTransitionTo({ D });
		ClearLog();

		SM->TestTransitionTo({ E });

		AITEST_TRUE(TEXT("D exits"), Log->Contains(TEXT("D"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("C exits"), Log->Contains(TEXT("C"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("E enters"), Log->Contains(TEXT("E"), TestEvents::OnEnter));
		AITEST_FALSE(TEXT("A should not exit"), Log->Contains(TEXT("A"), TestEvents::OnExit));
		AITEST_FALSE(TEXT("B should not exit"), Log->Contains(TEXT("B"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("D before C"), Log->IsBefore(TEXT("D"), TestEvents::OnExit,
		                                              TEXT("C"), TestEvents::OnExit));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_DeepNested,
	"System.VerseStateMachine.TransitionTo.DeepNested");

// ─────────────────────────────────────────────────────────────────────

/**
 * ParallelStates: Transition to multiple leaves (parallel active states).
 *
 *   SM ── Root ─┬─ A (leaf)
 *               └─ B (leaf)
 *   Both A and B are active simultaneously.
 */
struct FTest_TransitionTo_Parallel : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* A    = NewMockState(TEXT("A"), Root);
		verse::test_mock_state* B    = NewMockState(TEXT("B"), Root);

		SM->TestTransitionTo({ A, B });

		AITEST_TRUE(TEXT("Root entered"), Log->Contains(TEXT("Root"), TestEvents::OnEnter));
		AITEST_TRUE(TEXT("A entered"), Log->Contains(TEXT("A"), TestEvents::OnEnter));
		AITEST_TRUE(TEXT("B entered"), Log->Contains(TEXT("B"), TestEvents::OnEnter));

		// Verify both are reported as active leaves
		TArray<TNonNullPtr<verse::state>> Leaves = SM->GetLeaves();
		AITEST_EQUAL(TEXT("2 active leaves"), Leaves.Num(), 2);
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_Parallel,
	"System.VerseStateMachine.TransitionTo.Parallel");

// ─────────────────────────────────────────────────────────────────────

/**
 * DuringTransition: A transition triggered inside OnExit (nested/re-entrant).
 *
 *   SM ─┬─ A   ← OnExit triggers transition to C
 *       ├─ B
 *       └─ C
 */
struct FTest_TransitionTo_DuringTransition : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* A = NewMockState(TEXT("A"), SM);
		verse::test_mock_state* B = NewMockState(TEXT("B"), SM);
		verse::test_mock_state* C = NewMockState(TEXT("C"), SM);

		SM->TestTransitionTo({ A });
		ClearLog();

		// When A exits, trigger a transition to C instead of B
		A->OnExitCallback = [SM, C]()
		{
			SM->TestTransitionTo({ C });
		};

		SM->TestTransitionTo({ B });

		// The nested transition should win. C should be the sole final active state.
		AITEST_TRUE(TEXT("C:OnEnter"), Log->Contains(TEXT("C"), TestEvents::OnEnter));

		TArray<TNonNullPtr<verse::state>> Leaves = SM->GetLeaves();
		AITEST_EQUAL(TEXT("Exactly 1 active leaf"), Leaves.Num(), 1);
		AITEST_TRUE(TEXT("Active leaf is C"), Leaves.Num() == 1 && Leaves[0].Get() == C);
		AITEST_FALSE(TEXT("B should not be active"), SM->TestIsStateActive(B));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_DuringTransition,
	"System.VerseStateMachine.TransitionTo.DuringTransition");

// ─────────────────────────────────────────────────────────────────────

/**
 * NoopTransition: Transitioning to the already-active leaf is a no-op.
 */
struct FTest_TransitionTo_Noop : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* A = NewMockState(TEXT("A"), SM);

		SM->TestTransitionTo({ A });
		ClearLog();

		SM->TestTransitionTo({ A });

		AITEST_EQUAL(TEXT("No events on noop transition"), Log->Entries.Num(), 0);
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_Noop,
	"System.VerseStateMachine.TransitionTo.Noop");

// ─────────────────────────────────────────────────────────────────────

/**
 * SelfTransitionOnEnter: A state transitions to itself inside OnEnter.
 * Should be a no-op (already active), not an infinite loop.
 */
struct FTest_TransitionTo_SelfTransitionOnEnter : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* A = NewMockState(TEXT("A"), SM);

		int32 CallCount = 0;
		A->OnEnterCallback = [SM, A, &CallCount]()
		{
			++CallCount;
			// Only fire once to prevent infinite recursion if the guard fails
			if (CallCount == 1)
			{
				SM->TestTransitionTo({ A });
			}
		};

		SM->TestTransitionTo({ A });

		AITEST_TRUE(TEXT("A is active"), SM->TestIsStateActive(A));
		AITEST_EQUAL(TEXT("OnEnter callback fired once"), CallCount, 1);
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_SelfTransitionOnEnter,
	"System.VerseStateMachine.TransitionTo.ToSelfTransitionOnEnter");

// ─────────────────────────────────────────────────────────────────────

/**
 * RepeatedNoopTransitions: Calling TransitionTo with the same state 100 times.
 * Should be a no-op each time — no extra enter/exit events.
 */
struct FTest_TransitionTo_RepeatedNoopTransitions : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* A = NewMockState(TEXT("A"), SM);

		SM->TestTransitionTo({ A });

		const int32 EnterCountAfterFirst = Log->Count(TEXT("A"), TestEvents::OnEnter);
		AITEST_EQUAL(TEXT("Entered once"), EnterCountAfterFirst, 1);

		// Hammer the same transition 100 times
		for (int32 i = 0; i < 100; ++i)
		{
			SM->TestTransitionTo({ A });
		}

		AITEST_EQUAL(TEXT("Still only 1 enter after 100 noop transitions"),
			Log->Count(TEXT("A"), TestEvents::OnEnter), 1);
		AITEST_EQUAL(TEXT("Zero exits after noop transitions"),
			Log->Count(TEXT("A"), TestEvents::OnExit), 0);
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_RepeatedNoopTransitions,
	"System.VerseStateMachine.TransitionTo.RepeatedNoopTransitions");

// ─────────────────────────────────────────────────────────────────────

/**
 * TransitionUnderDuringOnExit: Subtree transition triggered from OnExit.
 *
 *   SM ── Root ─┬─ A ─┬─ A1 (active) ← OnExit redirects under A to A2
 *               │     └─ A2
 *               └─ B ── B1 (active, must survive)
 */
struct FTest_TransitionTo_TransitionUnderDuringOnExit : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* A    = NewMockState(TEXT("A"), Root);
		verse::test_mock_state* B    = NewMockState(TEXT("B"), Root);
		verse::test_mock_state* A1   = NewMockState(TEXT("A1"), A);
		verse::test_mock_state* A2   = NewMockState(TEXT("A2"), A);
		verse::test_mock_state* B1   = NewMockState(TEXT("B1"), B);

		SM->TestTransitionTo({ A1, B1 });
		ClearLog();

		// When A1 exits, redirect under A to A2
		A1->OnExitCallback = [SM, A, A2]()
		{
			SM->TestTransitionUnder(A, { A2 });
		};

		// Trigger by full transition
		SM->TestTransitionTo({ A2, B1 });

		AITEST_TRUE(TEXT("A1:OnExit was called"), Log->Contains(TEXT("A1"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("A2:OnEnter was called"), Log->Contains(TEXT("A2"), TestEvents::OnEnter));
		AITEST_TRUE(TEXT("A2 is active"), SM->TestIsStateActive(A2));
		AITEST_TRUE(TEXT("B1 survived"), SM->TestIsStateActive(B1));
		AITEST_FALSE(TEXT("A1 is not active"), SM->TestIsStateActive(A1));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_TransitionUnderDuringOnExit,
	"System.VerseStateMachine.TransitionTo.TransitionUnderDuringOnExit");

// ─────────────────────────────────────────────────────────────────────

/**
 * TransitionUnderDuringOnEnter: Subtree transition triggered from OnEnter.
 * A new child's OnEnter redirects its own subtree to a different leaf.
 *
 *   SM ── Root ─┬─ A ─┬─ A1  ← A1's OnEnter triggers TransitionUnder(A, {A2})
 *               │     └─ A2
 *               └─ B ── B1 (active, must survive)
 */
struct FTest_TransitionTo_TransitionUnderDuringOnEnter : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* A    = NewMockState(TEXT("A"), Root);
		verse::test_mock_state* B    = NewMockState(TEXT("B"), Root);
		verse::test_mock_state* A1   = NewMockState(TEXT("A1"), A);
		verse::test_mock_state* A2   = NewMockState(TEXT("A2"), A);
		verse::test_mock_state* B1   = NewMockState(TEXT("B1"), B);

		// When A1 enters, immediately redirect under A to A2
		A1->OnEnterCallback = [SM, A, A2]()
		{
			SM->TestTransitionUnder(A, { A2 });
		};

		SM->TestTransitionTo({ A1, B1 });

		// A1 entered (triggering the callback), then A2 replaced it
		AITEST_TRUE(TEXT("A1:OnEnter was called"), Log->Contains(TEXT("A1"), TestEvents::OnEnter));
		AITEST_TRUE(TEXT("A2:OnEnter was called"), Log->Contains(TEXT("A2"), TestEvents::OnEnter));
		AITEST_TRUE(TEXT("A2 is active"), SM->TestIsStateActive(A2));
		AITEST_FALSE(TEXT("A1 is not active"), SM->TestIsStateActive(A1));
		AITEST_TRUE(TEXT("B1 survived"), SM->TestIsStateActive(B1));
		AITEST_TRUE(TEXT("A still active"), SM->TestIsStateActive(A));
		AITEST_TRUE(TEXT("Root still active"), SM->TestIsStateActive(Root));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_TransitionUnderDuringOnEnter,
	"System.VerseStateMachine.TransitionTo.TransitionUnderDuringOnEnter");

// ─────────────────────────────────────────────────────────────────────

/**
 * RapidTransitions: Cycle through many states in a tight loop.
 * Verifies no corruption when the state machine is hammered with transitions.
 *
 *   SM ─┬─ S0
 *       ├─ S1
 *       ├─ ...
 *       └─ S(N-1)
 */
struct FTest_TransitionTo_RapidTransitions : FTestBase
{
	virtual bool InstantTest() override
	{
		constexpr int32 NumStates = 64;
		verse::test_mock_state_machine* SM = NewMockStateMachine();

		TArray<verse::test_mock_state*> States;
		for (int32 i = 0; i < NumStates; ++i)
		{
			States.Add(NewMockState(*FString::Printf(TEXT("S%d"), i), SM));
		}

		// Rapid-fire forward transitions
		for (int32 i = 0; i < NumStates; ++i)
		{
			SM->TestTransitionTo({ States[i] });
		}

		// Only the last state should be active
		TArray<TNonNullPtr<verse::state>> Leaves = SM->GetLeaves();
		AITEST_EQUAL(TEXT("Exactly 1 leaf after rapid transitions"), Leaves.Num(), 1);
		AITEST_TRUE(TEXT("Last state is active"), Leaves[0].Get() == States[NumStates - 1]);

		ClearLog();

		// Rapid-fire reverse transitions
		for (int32 i = NumStates - 1; i >= 0; --i)
		{
			SM->TestTransitionTo({ States[i] });
		}

		Leaves = SM->GetLeaves();
		AITEST_EQUAL(TEXT("Exactly 1 leaf after reverse transitions"), Leaves.Num(), 1);
		AITEST_TRUE(TEXT("First state is active"), Leaves[0].Get() == States[0]);

		// Clean shutdown
		SM->TestTransitionTo({});
		AITEST_EQUAL(TEXT("No leaves after stop"), SM->GetLeaves().Num(), 0);
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_RapidTransitions,
	"System.VerseStateMachine.TransitionTo.RapidTransitions");

// ─────────────────────────────────────────────────────────────────────

/**
 * RapidParallelTransitions: Rapidly add/remove parallel branches.
 *
 *   SM ── Root ─┬─ C0..CN
 */
struct FTest_TransitionTo_RapidParallelTransitions : FTestBase
{
	virtual bool InstantTest() override
	{
		constexpr int32 NumStates = 32;
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root = NewMockState(TEXT("Root"), SM);

		TArray<verse::test_mock_state*> Children;
		for (int32 i = 0; i < NumStates; ++i)
		{
			Children.Add(NewMockState(*FString::Printf(TEXT("C%d"), i), Root));
		}

		// Incrementally add parallel children
		for (int32 Count = 1; Count <= NumStates; ++Count)
		{
			TArray<TNonNullPtr<verse::state>> Leaves;
			for (int32 i = 0; i < Count; ++i)
			{
				Leaves.Add(Children[i]);
			}
			SM->TestTransitionTo(Leaves);
		}

		TArray<TNonNullPtr<verse::state>> ActiveLeaves = SM->GetLeaves();
		AITEST_EQUAL(TEXT("All children active"), ActiveLeaves.Num(), NumStates);

		// Incrementally remove parallel children (reverse)
		for (int32 Count = NumStates - 1; Count >= 1; --Count)
		{
			TArray<TNonNullPtr<verse::state>> Leaves;
			for (int32 i = 0; i < Count; ++i)
			{
				Leaves.Add(Children[i]);
			}
			SM->TestTransitionTo(Leaves);
		}

		ActiveLeaves = SM->GetLeaves();
		AITEST_EQUAL(TEXT("Only first child active"), ActiveLeaves.Num(), 1);
		AITEST_TRUE(TEXT("C0 is active"), ActiveLeaves[0].Get() == Children[0]);

		SM->TestTransitionTo({});
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_RapidParallelTransitions,
	"System.VerseStateMachine.TransitionTo.RapidParallelTransitions");

// ─────────────────────────────────────────────────────────────────────

/**
 * TransitionDuringOnEnter: A state triggers a transition inside its OnEnter.
 * The new transition plan merges with the in-flight plan.
 *
 *   SM ─┬─ A   (initial)
 *       ├─ B   ← B's OnEnter triggers transition to C
 *       └─ C
 */
struct FTest_TransitionTo_TransitionDuringOnEnter : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* A = NewMockState(TEXT("A"), SM);
		verse::test_mock_state* B = NewMockState(TEXT("B"), SM);
		verse::test_mock_state* C = NewMockState(TEXT("C"), SM);

		SM->TestTransitionTo({ A });
		ClearLog();

		// When B enters, immediately transition to C
		B->OnEnterCallback = [SM, C]()
		{
			SM->TestTransitionTo({ C });
		};

		SM->TestTransitionTo({ B });

		// B entered (triggering the callback), then C became the final state
		AITEST_TRUE(TEXT("B:OnEnter was called"), Log->Contains(TEXT("B"), TestEvents::OnEnter));
		AITEST_TRUE(TEXT("C:OnEnter was called"), Log->Contains(TEXT("C"), TestEvents::OnEnter));

		TArray<TNonNullPtr<verse::state>> Leaves = SM->GetLeaves();
		AITEST_EQUAL(TEXT("Exactly 1 leaf"), Leaves.Num(), 1);
		AITEST_TRUE(TEXT("C is final active state"), Leaves[0].Get() == C);
		AITEST_FALSE(TEXT("B is not active"), SM->TestIsStateActive(B));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_TransitionDuringOnEnter,
	"System.VerseStateMachine.TransitionTo.TransitionDuringOnEnter");

// ─────────────────────────────────────────────────────────────────────

/**
 * TransitionDuringOnExit: A state triggers a transition inside its OnExit.
 * The new transition's plan merges with the current one.
 *
 *   SM ─┬─ A   ← A's OnExit triggers transition to C
 *       ├─ B
 *       └─ C
 */
struct FTest_TransitionTo_TransitionDuringOnExit : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* A = NewMockState(TEXT("A"), SM);
		verse::test_mock_state* B = NewMockState(TEXT("B"), SM);
		verse::test_mock_state* C = NewMockState(TEXT("C"), SM);

		SM->TestTransitionTo({ A });
		ClearLog();

		// When A exits, divert to C instead of B
		A->OnExitCallback = [SM, C]()
		{
			SM->TestTransitionTo({ C });
		};

		SM->TestTransitionTo({ B });

		AITEST_TRUE(TEXT("A:OnExit was called"), Log->Contains(TEXT("A"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("C:OnEnter was called"), Log->Contains(TEXT("C"), TestEvents::OnEnter));

		TArray<TNonNullPtr<verse::state>> Leaves = SM->GetLeaves();
		AITEST_EQUAL(TEXT("Exactly 1 leaf"), Leaves.Num(), 1);
		AITEST_TRUE(TEXT("C is final active state"), Leaves[0].Get() == C);
		AITEST_FALSE(TEXT("B is not active"), SM->TestIsStateActive(B));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_TransitionDuringOnExit,
	"System.VerseStateMachine.TransitionTo.TransitionDuringOnExit");


// ─────────────────────────────────────────────────────────────────────

/**
 * ChainedTransitionsDuringOnEnter: Each state's OnEnter triggers a transition to the next.
 * A → B → C → D (all via OnEnter callbacks, plan merging at each step).
 *
 *   SM ─┬─ A  ← OnEnter → B
 *       ├─ B  ← OnEnter → C
 *       ├─ C  ← OnEnter → D
 *       └─ D
 */
struct FTest_TransitionTo_ChainedTransitionsOnEnter : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* A = NewMockState(TEXT("A"), SM);
		verse::test_mock_state* B = NewMockState(TEXT("B"), SM);
		verse::test_mock_state* C = NewMockState(TEXT("C"), SM);
		verse::test_mock_state* D = NewMockState(TEXT("D"), SM);

		A->OnEnterCallback = [SM, B]() { SM->TestTransitionTo({ B }); };
		B->OnEnterCallback = [SM, C]() { SM->TestTransitionTo({ C }); };
		C->OnEnterCallback = [SM, D]() { SM->TestTransitionTo({ D }); };

		SM->TestTransitionTo({ A });

		// Every state along the chain should have entered
		AITEST_TRUE(TEXT("A entered"), Log->Contains(TEXT("A"), TestEvents::OnEnter));
		AITEST_TRUE(TEXT("B entered"), Log->Contains(TEXT("B"), TestEvents::OnEnter));
		AITEST_TRUE(TEXT("C entered"), Log->Contains(TEXT("C"), TestEvents::OnEnter));
		AITEST_TRUE(TEXT("D entered"), Log->Contains(TEXT("D"), TestEvents::OnEnter));

		// Only D should remain active
		TArray<TNonNullPtr<verse::state>> Leaves = SM->GetLeaves();
		AITEST_EQUAL(TEXT("Exactly 1 leaf"), Leaves.Num(), 1);
		AITEST_TRUE(TEXT("D is final active state"), Leaves[0].Get() == D);
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_ChainedTransitionsOnEnter,
	"System.VerseStateMachine.TransitionTo.ChainedTransitionsOnEnter");

// ─────────────────────────────────────────────────────────────────────

/**
 * ChainedTransitionsDuringOnExit: Each state's OnExit redirects to a different target.
 *
 *   SM ─┬─ A  ← OnExit → C
 *       ├─ B
 *       ├─ C  ← OnExit → E (fires on second transition)
 *       ├─ D
 *       └─ E
 */
struct FTest_TransitionTo_ChainedTransitionsOnExit : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* A = NewMockState(TEXT("A"), SM);
		verse::test_mock_state* B = NewMockState(TEXT("B"), SM);
		verse::test_mock_state* C = NewMockState(TEXT("C"), SM);
		verse::test_mock_state* D = NewMockState(TEXT("D"), SM);
		verse::test_mock_state* E = NewMockState(TEXT("E"), SM);

		SM->TestTransitionTo({ A });
		ClearLog();

		// A.OnExit → redirect to C
		A->OnExitCallback = [SM, C]() { SM->TestTransitionTo({ C }); };

		SM->TestTransitionTo({ B });

		AITEST_TRUE(TEXT("A:OnExit was called"), Log->Contains(TEXT("A"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("C:OnEnter was called"), Log->Contains(TEXT("C"), TestEvents::OnEnter));

		TArray<TNonNullPtr<verse::state>> Leaves = SM->GetLeaves();
		AITEST_EQUAL(TEXT("Exactly 1 leaf"), Leaves.Num(), 1);
		AITEST_TRUE(TEXT("C is active"), Leaves[0].Get() == C);

		ClearLog();

		// Now chain again: C.OnExit → redirect to E
		C->OnExitCallback = [SM, E]() { SM->TestTransitionTo({ E }); };

		SM->TestTransitionTo({ D });

		AITEST_TRUE(TEXT("C:OnExit was called"), Log->Contains(TEXT("C"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("E:OnEnter was called"), Log->Contains(TEXT("E"), TestEvents::OnEnter));

		Leaves = SM->GetLeaves();
		AITEST_EQUAL(TEXT("Exactly 1 leaf after second chain"), Leaves.Num(), 1);
		AITEST_TRUE(TEXT("E is final active state"), Leaves[0].Get() == E);
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_ChainedTransitionsOnExit,
	"System.VerseStateMachine.TransitionTo.ChainedTransitionsOnExit");

// ─────────────────────────────────────────────────────────────────────

/**
 * DeepTreeRapidTransitions: Rapidly toggle between leaves of a deep tree.
 *
 *   SM ── L0 ── L1 ── ... ── L(N-1) ─┬─ LeafA
 *                                     └─ LeafB
 *   Repeatedly toggle between LeafA and LeafB. Only the leaves should exit/enter;
 *   the entire ancestor chain must remain active throughout.
 */
struct FTest_TransitionTo_DeepTreeRapidTransitions : FTestBase
{
	virtual bool InstantTest() override
	{
		constexpr int32 Depth = 16;
		constexpr int32 Toggles = 50;

		verse::test_mock_state_machine* SM = NewMockStateMachine();

		// Build chain: SM → L0 → L1 → ... → L(Depth-1)
		verse::test_mock_state* Parent = NewMockState(TEXT("L0"), SM);
		TArray<verse::test_mock_state*> Chain;
		Chain.Add(Parent);
		for (int32 i = 1; i < Depth; ++i)
		{
			verse::test_mock_state* Next = NewMockState(*FString::Printf(TEXT("L%d"), i), Parent);
			Chain.Add(Next);
			Parent = Next;
		}

		// Two leaves under the deepest node
		verse::test_mock_state* LeafA = NewMockState(TEXT("LeafA"), Chain.Last());
		verse::test_mock_state* LeafB = NewMockState(TEXT("LeafB"), Chain.Last());

		// Initial transition to LeafA
		SM->TestTransitionTo({ LeafA });
		ClearLog();

		// Toggle between A and B many times
		for (int32 i = 0; i < Toggles; ++i)
		{
			verse::test_mock_state* Target = (i % 2 == 0) ? LeafB : LeafA;
			SM->TestTransitionTo({ Target });
		}

		// Verify no ancestor ever exited (they should all remain active)
		for (int32 i = 0; i < Depth; ++i)
		{
			AITEST_FALSE(*FString::Printf(TEXT("L%d should never exit"), i),
				Log->Contains(*FString::Printf(TEXT("L%d"), i), TestEvents::OnExit));
		}

		// Verify final state
		verse::test_mock_state* Expected = (Toggles % 2 == 0) ? LeafA : LeafB;
		TArray<TNonNullPtr<verse::state>> Leaves = SM->GetLeaves();
		AITEST_EQUAL(TEXT("Exactly 1 leaf"), Leaves.Num(), 1);
		AITEST_TRUE(TEXT("Correct final leaf"), Leaves[0].Get() == Expected);
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionTo_DeepTreeRapidTransitions,
	"System.VerseStateMachine.TransitionTo.DeepTreeRapidTransitions");

// ═══════════════════════════════════════════════════════════════════════
//  TransitionUnder Tests
// ═══════════════════════════════════════════════════════════════════════

/**
 * BasicSubtree: Replace children under a specific parent while other branches stay active.
 *
 *   SM ── Root ─┬─ A ── A1 (leaf)
 *               └─ B ── B1 (leaf)
 *   TransitionUnder(A, {A2}) → A1 exits, A2 enters. B1 stays.
 */
struct FTest_TransitionUnder_Basic : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* A    = NewMockState(TEXT("A"), Root);
		verse::test_mock_state* B    = NewMockState(TEXT("B"), Root);
		verse::test_mock_state* A1   = NewMockState(TEXT("A1"), A);
		verse::test_mock_state* A2   = NewMockState(TEXT("A2"), A);
		verse::test_mock_state* B1   = NewMockState(TEXT("B1"), B);

		SM->TestTransitionTo({ A1, B1 });
		ClearLog();

		SM->TestTransitionUnder(A, { A2 });

		AITEST_TRUE(TEXT("A1 exits"), Log->Contains(TEXT("A1"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("A2 enters"), Log->Contains(TEXT("A2"), TestEvents::OnEnter));
		AITEST_FALSE(TEXT("B1 should not exit"), Log->Contains(TEXT("B1"), TestEvents::OnExit));
		AITEST_FALSE(TEXT("A should not exit"), Log->Contains(TEXT("A"), TestEvents::OnExit));
		AITEST_FALSE(TEXT("Root should not exit"), Log->Contains(TEXT("Root"), TestEvents::OnExit));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionUnder_Basic,
	"System.VerseStateMachine.TransitionUnder.Basic");

// ─────────────────────────────────────────────────────────────────────

/**
 * PreservesOtherBranches: Only the subtree under the specified parent is affected.
 *
 *   SM ─┬─ A ── A1
 *       └─ B ── B1
 *   TransitionUnder(B, {B2}) → B1→B2, A1 untouched.
 */
struct FTest_TransitionUnder_PreservesBranches : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* A  = NewMockState(TEXT("A"), SM);
		verse::test_mock_state* B  = NewMockState(TEXT("B"), SM);
		verse::test_mock_state* A1 = NewMockState(TEXT("A1"), A);
		verse::test_mock_state* B1 = NewMockState(TEXT("B1"), B);
		verse::test_mock_state* B2 = NewMockState(TEXT("B2"), B);

		SM->TestTransitionTo({ A1, B1 });
		ClearLog();

		SM->TestTransitionUnder(B, { B2 });

		AITEST_TRUE(TEXT("B1 exits"), Log->Contains(TEXT("B1"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("B2 enters"), Log->Contains(TEXT("B2"), TestEvents::OnEnter));
		AITEST_FALSE(TEXT("A1 untouched"), Log->Contains(TEXT("A1"), TestEvents::OnExit));
		AITEST_FALSE(TEXT("A untouched"), Log->Contains(TEXT("A"), TestEvents::OnExit));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionUnder_PreservesBranches,
	"System.VerseStateMachine.TransitionUnder.PreservesBranches");

// ─────────────────────────────────────────────────────────────────────

/**
 * ExitEnterOrder: Under a subtree, exit is leaf→parent, enter is parent→leaf.
 *
 *   SM ── P ── C ── L   →   SM ── P ── X
 */
struct FTest_TransitionUnder_ExitEnterOrder : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* P = NewMockState(TEXT("P"), SM);
		verse::test_mock_state* C = NewMockState(TEXT("C"), P);
		verse::test_mock_state* L = NewMockState(TEXT("L"), C);
		verse::test_mock_state* X = NewMockState(TEXT("X"), P);

		SM->TestTransitionTo({ L });
		ClearLog();

		SM->TestTransitionUnder(P, { X });

		AITEST_TRUE(TEXT("L exits before C"), Log->IsBefore(TEXT("L"), TestEvents::OnExit,
		                                                    TEXT("C"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("C exits before X enters"), Log->IsBefore(TEXT("C"), TestEvents::OnExit,
		                                                           TEXT("X"), TestEvents::OnEnter));
		AITEST_FALSE(TEXT("P should not exit"), Log->Contains(TEXT("P"), TestEvents::OnExit));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionUnder_ExitEnterOrder,
	"System.VerseStateMachine.TransitionUnder.ExitEnterOrder");

// ─────────────────────────────────────────────────────────────────────

/**
 * ParallelChildren: TransitionUnder with multiple new parallel leaves.
 *
 *   SM ── P ── A   →   SM ── P ─┬─ B
 *                                └─ C
 */
struct FTest_TransitionUnder_ParallelChildren : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* P = NewMockState(TEXT("P"), SM);
		verse::test_mock_state* A = NewMockState(TEXT("A"), P);
		verse::test_mock_state* B = NewMockState(TEXT("B"), P);
		verse::test_mock_state* C = NewMockState(TEXT("C"), P);

		SM->TestTransitionTo({ A });
		ClearLog();

		SM->TestTransitionUnder(P, { B, C });

		AITEST_TRUE(TEXT("A exits"), Log->Contains(TEXT("A"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("B enters"), Log->Contains(TEXT("B"), TestEvents::OnEnter));
		AITEST_TRUE(TEXT("C enters"), Log->Contains(TEXT("C"), TestEvents::OnEnter));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionUnder_ParallelChildren,
	"System.VerseStateMachine.TransitionUnder.ParallelChildren");

// ─────────────────────────────────────────────────────────────────────

/**
 * ClearSubtree: TransitionUnder(Parent, {}) removes all children under Parent.
 */
struct FTest_TransitionUnder_ClearSubtree : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* A    = NewMockState(TEXT("A"), Root);
		verse::test_mock_state* B    = NewMockState(TEXT("B"), Root);

		SM->TestTransitionTo({ A, B });
		ClearLog();

		SM->TestTransitionUnder(Root, {});

		AITEST_TRUE(TEXT("A exits"), Log->Contains(TEXT("A"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("B exits"), Log->Contains(TEXT("B"), TestEvents::OnExit));
		AITEST_FALSE(TEXT("Root stays"), Log->Contains(TEXT("Root"), TestEvents::OnExit));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_TransitionUnder_ClearSubtree,
	"System.VerseStateMachine.TransitionUnder.ClearSubtree");

// ═══════════════════════════════════════════════════════════════════════
//  SendDown Tests
// ═══════════════════════════════════════════════════════════════════════

/**
 * BasicPropagation: SendDown visits all active states root→leaf (DFS pre-order).
 *
 *   SM ── Root ── Child ── Leaf
 */
struct FTest_SendDown_Basic : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root  = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* Child = NewMockState(TEXT("Child"), Root);
		verse::test_mock_state* Leaf  = NewMockState(TEXT("Leaf"), Child);

		SM->TestTransitionTo({ Leaf });
		ClearLog();

		bool bConsumed = SM->SendDown(NewMockEvent());

		AITEST_TRUE(TEXT("Root received"), Log->Contains(TEXT("Root"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("Child received"), Log->Contains(TEXT("Child"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("Leaf received"), Log->Contains(TEXT("Leaf"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("Root before Child"), Log->IsBefore(TEXT("Root"), TestEvents::OnReceive,
		                                                    TEXT("Child"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("Child before Leaf"), Log->IsBefore(TEXT("Child"), TestEvents::OnReceive,
		                                                    TEXT("Leaf"), TestEvents::OnReceive));
		AITEST_FALSE(TEXT("Not consumed (all Continue)"), bConsumed);
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_SendDown_Basic,
	"System.VerseStateMachine.SendDown.Basic");

// ─────────────────────────────────────────────────────────────────────

/**
 * Consume: A mid-tree state returns Consume, stopping all propagation.
 *
 *   SM ── Root ── Mid(Consume) ── Leaf
 */
struct FTest_SendDown_Consume : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* Mid  = NewMockState(TEXT("Mid"), Root);
		verse::test_mock_state* Leaf = NewMockState(TEXT("Leaf"), Mid);
		Mid->ReceiveResult = Estate_receive_result::Consume;

		SM->TestTransitionTo({ Leaf });
		ClearLog();

		bool bConsumed = SM->SendDown(NewMockEvent());

		AITEST_TRUE(TEXT("Root received"), Log->Contains(TEXT("Root"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("Mid received"), Log->Contains(TEXT("Mid"), TestEvents::OnReceive));
		AITEST_FALSE(TEXT("Leaf NOT received"), Log->Contains(TEXT("Leaf"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("Consumed"), bConsumed);
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_SendDown_Consume,
	"System.VerseStateMachine.SendDown.Consume");

// ─────────────────────────────────────────────────────────────────────

/**
 * Preserve: A state returns Preserve — its children are skipped but event is marked consumed.
 *
 *   SM ── Root(Preserve) ── Leaf
 */
struct FTest_SendDown_Preserve : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* Leaf = NewMockState(TEXT("Leaf"), Root);
		Root->ReceiveResult = Estate_receive_result::Preserve;

		SM->TestTransitionTo({ Leaf });
		ClearLog();

		bool bConsumed = SM->SendDown(NewMockEvent());

		AITEST_TRUE(TEXT("Root received"), Log->Contains(TEXT("Root"), TestEvents::OnReceive));
		AITEST_FALSE(TEXT("Leaf NOT received (children skipped)"), Log->Contains(TEXT("Leaf"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("Event marked consumed by Preserve"), bConsumed);
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_SendDown_Preserve,
	"System.VerseStateMachine.SendDown.Preserve");

// ─────────────────────────────────────────────────────────────────────

/**
 * ParallelStates: SendDown traverses all parallel branches.
 *
 *   SM ── Root ─┬─ A (leaf)
 *               └─ B (leaf)
 */
struct FTest_SendDown_Parallel : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* A    = NewMockState(TEXT("A"), Root);
		verse::test_mock_state* B    = NewMockState(TEXT("B"), Root);

		SM->TestTransitionTo({ A, B });
		ClearLog();

		SM->SendDown(NewMockEvent());

		AITEST_TRUE(TEXT("Root received"), Log->Contains(TEXT("Root"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("A received"), Log->Contains(TEXT("A"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("B received"), Log->Contains(TEXT("B"), TestEvents::OnReceive));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_SendDown_Parallel,
	"System.VerseStateMachine.SendDown.Parallel");

// ─────────────────────────────────────────────────────────────────────

/**
 * NoActiveStates: SendDown with no active states only hits the state machine itself.
 */
struct FTest_SendDown_NoActive : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		NewMockState(TEXT("A"), SM); // exists but not transitioned to

		bool bConsumed = SM->SendDown(NewMockEvent());

		AITEST_FALSE(TEXT("A should not receive"), Log->Contains(TEXT("A"), TestEvents::OnReceive));
		AITEST_FALSE(TEXT("Not consumed"), bConsumed);
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_SendDown_NoActive,
	"System.VerseStateMachine.SendDown.NoActive");

// ─────────────────────────────────────────────────────────────────────

/**
 * FromSpecificState: SendDown from a specific active state, not from root.
 *
 *   SM ── Root ── Mid ── Leaf
 *   SendDown from Mid → only Mid and Leaf receive.
 */
struct FTest_SendDown_FromState : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* Mid  = NewMockState(TEXT("Mid"), Root);
		verse::test_mock_state* Leaf = NewMockState(TEXT("Leaf"), Mid);

		SM->TestTransitionTo({ Leaf });
		ClearLog();

		SM->SendDown(NewMockEvent(), Mid);

		AITEST_FALSE(TEXT("Root NOT received"), Log->Contains(TEXT("Root"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("Mid received"), Log->Contains(TEXT("Mid"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("Leaf received"), Log->Contains(TEXT("Leaf"), TestEvents::OnReceive));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_SendDown_FromState,
	"System.VerseStateMachine.SendDown.FromState");

// ─────────────────────────────────────────────────────────────────────

/**
 * ReturnValue: SendDown returns true only when the event was consumed.
 */
struct FTest_SendDown_ReturnValue : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* A = NewMockState(TEXT("A"), SM);

		SM->TestTransitionTo({ A });

		ClearLog();
		A->ReceiveResult = Estate_receive_result::Continue;
		AITEST_FALSE(TEXT("Continue -> false"), SM->SendDown(NewMockEvent()));

		ClearLog();
		A->ReceiveResult = Estate_receive_result::Consume;
		AITEST_TRUE(TEXT("Consume -> true"), SM->SendDown(NewMockEvent()));

		ClearLog();
		A->ReceiveResult = Estate_receive_result::Preserve;
		// Preserve on a leaf with no children — just verify no crash.
		SM->SendDown(NewMockEvent());

		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_SendDown_ReturnValue,
	"System.VerseStateMachine.SendDown.ReturnValue");

// ─────────────────────────────────────────────────────────────────────

/**
 * SendEventDuringOnEnter: An OnEnter callback fires SendDown.
 * Verifies no crash or corruption when events are sent during transitions.
 *
 *   SM ── Root ── Child
 *   Child.OnEnter sends an event down the tree.
 */
struct FTest_SendDown_SendEventDuringOnEnter : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root  = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* Child = NewMockState(TEXT("Child"), Root);

		// Child's OnEnter fires a SendDown
		Child->OnEnterCallback = [this, SM]()
		{
			SM->SendDown(NewMockEvent());
		};

		SM->TestTransitionTo({ Child });

		AITEST_TRUE(TEXT("Root entered"), Log->Contains(TEXT("Root"), TestEvents::OnEnter));
		AITEST_TRUE(TEXT("Child entered"), Log->Contains(TEXT("Child"), TestEvents::OnEnter));

		// The SendDown fired during OnEnter should have delivered OnReceive
		AITEST_TRUE(TEXT("Root received event"), Log->Contains(TEXT("Root"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("Child received event"), Log->Contains(TEXT("Child"), TestEvents::OnReceive));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_SendDown_SendEventDuringOnEnter,
	"System.VerseStateMachine.SendDown.SendEventDuringOnEnter");

// ─────────────────────────────────────────────────────────────────────

/**
 * SendEventDuringOnExit: An OnExit callback fires SendDown.
 * Verifies no crash when sending events during exit teardown.
 *
 *   SM ── Root ── Child
 *   Child.OnExit sends an event down the tree.
 */
struct FTest_SendDown_SendEventDuringOnExit : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root  = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* Child = NewMockState(TEXT("Child"), Root);

		SM->TestTransitionTo({ Child });
		ClearLog();

		// Child's OnExit fires a SendDown
		Child->OnExitCallback = [this, SM]()
		{
			SM->SendDown(NewMockEvent());
		};

		SM->TestTransitionTo({});

		AITEST_TRUE(TEXT("Child exited"), Log->Contains(TEXT("Child"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("Root exited"), Log->Contains(TEXT("Root"), TestEvents::OnExit));
		// No crash = success. The SendDown during exit is the real test.
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_SendDown_SendEventDuringOnExit,
	"System.VerseStateMachine.SendDown.SendEventDuringOnExit");


// ═══════════════════════════════════════════════════════════════════════
//  SendUp Tests
// ═══════════════════════════════════════════════════════════════════════

/**
 * BasicPropagation: SendUp visits leaf→root (DFS post-order).
 *
 *   SM ── Root ── Child ── Leaf
 */
struct FTest_SendUp_Basic : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root  = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* Child = NewMockState(TEXT("Child"), Root);
		verse::test_mock_state* Leaf  = NewMockState(TEXT("Leaf"), Child);

		SM->TestTransitionTo({ Leaf });
		ClearLog();

		bool bConsumed = SM->SendUp(NewMockEvent());

		AITEST_TRUE(TEXT("Leaf received"), Log->Contains(TEXT("Leaf"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("Child received"), Log->Contains(TEXT("Child"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("Root received"), Log->Contains(TEXT("Root"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("Leaf before Child"), Log->IsBefore(TEXT("Leaf"), TestEvents::OnReceive,
		                                                    TEXT("Child"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("Child before Root"), Log->IsBefore(TEXT("Child"), TestEvents::OnReceive,
		                                                    TEXT("Root"), TestEvents::OnReceive));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_SendUp_Basic,
	"System.VerseStateMachine.SendUp.Basic");

// ─────────────────────────────────────────────────────────────────────

/**
 * Consume: A mid-tree state returns Consume, halting upward propagation.
 *
 *   SM ── Root ── Mid(Consume) ── Leaf
 */
struct FTest_SendUp_Consume : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* Mid  = NewMockState(TEXT("Mid"), Root);
		verse::test_mock_state* Leaf = NewMockState(TEXT("Leaf"), Mid);
		Mid->ReceiveResult = Estate_receive_result::Consume;

		SM->TestTransitionTo({ Leaf });
		ClearLog();

		bool bConsumed = SM->SendUp(NewMockEvent());

		AITEST_TRUE(TEXT("Leaf received"), Log->Contains(TEXT("Leaf"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("Mid received"), Log->Contains(TEXT("Mid"), TestEvents::OnReceive));
		AITEST_FALSE(TEXT("Root NOT received"), Log->Contains(TEXT("Root"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("Consumed"), bConsumed);
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_SendUp_Consume,
	"System.VerseStateMachine.SendUp.Consume");

// ─────────────────────────────────────────────────────────────────────

/**
 * Preserve: A state returns Preserve — skip remaining branch but continue other branches.
 *
 *   SM ── Root ─┬─ A(Preserve)
 *               └─ B
 *   SendUp starts at A (post-order: A first). Preserve skips upward for A's branch,
 *   but B's branch should still process.
 */
struct FTest_SendUp_Preserve : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* A    = NewMockState(TEXT("A"), Root);
		verse::test_mock_state* B    = NewMockState(TEXT("B"), Root);
		A->ReceiveResult = Estate_receive_result::Preserve;

		SM->TestTransitionTo({ A, B });
		ClearLog();

		bool bConsumed = SM->SendUp(NewMockEvent());

		AITEST_TRUE(TEXT("A received"), Log->Contains(TEXT("A"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("B received"), Log->Contains(TEXT("B"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("Consumed by Preserve"), bConsumed);
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_SendUp_Preserve,
	"System.VerseStateMachine.SendUp.Preserve");

// ─────────────────────────────────────────────────────────────────────

/**
 * ParallelStates: SendUp with parallel siblings processes left-to-right before parent.
 *
 *   SM ── Root ─┬─ A
 *               └─ B
 *   Post-order: A, B, Root
 */
struct FTest_SendUp_Parallel : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* A    = NewMockState(TEXT("A"), Root);
		verse::test_mock_state* B    = NewMockState(TEXT("B"), Root);

		SM->TestTransitionTo({ A, B });
		ClearLog();

		SM->SendUp(NewMockEvent());

		AITEST_TRUE(TEXT("A before B"), Log->IsBefore(TEXT("A"), TestEvents::OnReceive,
		                                              TEXT("B"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("B before Root"), Log->IsBefore(TEXT("B"), TestEvents::OnReceive,
		                                                TEXT("Root"), TestEvents::OnReceive));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_SendUp_Parallel,
	"System.VerseStateMachine.SendUp.Parallel");

// ─────────────────────────────────────────────────────────────────────

/**
 * FromSpecificState: SendUp from a specific active state, not from deepest leaf.
 *
 *   SM ── Root ── Mid ── Leaf
 *   SendUp from Mid → only Mid and Root receive, not Leaf.
 */
struct FTest_SendUp_FromState : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* Mid  = NewMockState(TEXT("Mid"), Root);
		verse::test_mock_state* Leaf = NewMockState(TEXT("Leaf"), Mid);

		SM->TestTransitionTo({ Leaf });
		ClearLog();

		SM->SendUp(NewMockEvent(), Mid);

		AITEST_TRUE(TEXT("Mid received"), Log->Contains(TEXT("Mid"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("Root received"), Log->Contains(TEXT("Root"), TestEvents::OnReceive));
		AITEST_FALSE(TEXT("Leaf NOT received"), Log->Contains(TEXT("Leaf"), TestEvents::OnReceive));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_SendUp_FromState,
	"System.VerseStateMachine.SendUp.FromState");

// ─────────────────────────────────────────────────────────────────────

/**
 * ReturnValue: SendUp returns true only when the event was consumed.
 */
struct FTest_SendUp_ReturnValue : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* A = NewMockState(TEXT("A"), SM);

		SM->TestTransitionTo({ A });

		ClearLog();
		A->ReceiveResult = Estate_receive_result::Continue;
		AITEST_FALSE(TEXT("Continue -> false"), SM->SendUp(NewMockEvent()));

		ClearLog();
		A->ReceiveResult = Estate_receive_result::Consume;
		AITEST_TRUE(TEXT("Consume -> true"), SM->SendUp(NewMockEvent()));

		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_SendUp_ReturnValue,
	"System.VerseStateMachine.SendUp.ReturnValue");

// ─────────────────────────────────────────────────────────────────────

/**
 * NoActiveStates: SendUp with no active states only hits the state machine itself.
 */
struct FTest_SendUp_NoActive : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		NewMockState(TEXT("A"), SM); // exists but not transitioned to

		bool bConsumed = SM->SendUp(NewMockEvent());

		AITEST_FALSE(TEXT("A should not receive"), Log->Contains(TEXT("A"), TestEvents::OnReceive));
		AITEST_FALSE(TEXT("Not consumed"), bConsumed);
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_SendUp_NoActive,
	"System.VerseStateMachine.SendUp.NoActive");

// ─────────────────────────────────────────────────────────────────────

/**
 * SendEventDuringOnExit: An OnExit callback fires SendUp.
 * Verifies no crash when sending events during exit teardown.
 *
 *   SM ── Root ── Child
 *   Child.OnExit sends an event up.
 */
struct FTest_SendUp_SendEventDuringOnExit : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root  = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* Child = NewMockState(TEXT("Child"), Root);

		SM->TestTransitionTo({ Child });
		ClearLog();

		// Child's OnExit fires a SendUp
		Child->OnExitCallback = [this, SM]()
		{
			SM->SendUp(NewMockEvent());
		};

		SM->TestTransitionTo({});

		AITEST_TRUE(TEXT("Child exited"), Log->Contains(TEXT("Child"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("Root exited"), Log->Contains(TEXT("Root"), TestEvents::OnExit));
		// No crash = success. The SendUp during exit is the real test.
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_SendUp_SendEventDuringOnExit,
	"System.VerseStateMachine.SendUp.SendEventDuringOnExit");

// ─────────────────────────────────────────────────────────────────────

/**
 * SendEventDuringOnEnter: An OnEnter callback fires SendUp.
 * Verifies no crash when sending events upward during enter.
 *
 *   SM ── Root ── Child
 *   Child.OnEnter sends an event up the tree.
 */
struct FTest_SendUp_SendUpDuringOnEnter : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root  = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* Child = NewMockState(TEXT("Child"), Root);

		// Child's OnEnter fires a SendUp
		Child->OnEnterCallback = [this, SM]()
		{
			SM->SendUp(NewMockEvent());
		};

		SM->TestTransitionTo({ Child });

		AITEST_TRUE(TEXT("Root entered"), Log->Contains(TEXT("Root"), TestEvents::OnEnter));
		AITEST_TRUE(TEXT("Child entered"), Log->Contains(TEXT("Child"), TestEvents::OnEnter));

		// The SendUp fired during OnEnter should have delivered OnReceive
		AITEST_TRUE(TEXT("Child received event"), Log->Contains(TEXT("Child"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("Root received event"), Log->Contains(TEXT("Root"), TestEvents::OnReceive));
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_SendUp_SendUpDuringOnEnter,
	"System.VerseStateMachine.SendUp.SendEventDuringOnEnter");

// ═══════════════════════════════════════════════════════════════════════
//  Integration / Utility Tests
// ═══════════════════════════════════════════════════════════════════════

/**
 * GetLeaves: Verify GetLeaves() returns the correct active leaf states.
 */
struct FTest_GetLeaves : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* A    = NewMockState(TEXT("A"), Root);
		verse::test_mock_state* B    = NewMockState(TEXT("B"), Root);

		// No active states
		AITEST_EQUAL(TEXT("Empty before transition"), SM->GetLeaves().Num(), 0);

		// Single leaf
		SM->TestTransitionTo({ A });
		{
			TArray<TNonNullPtr<verse::state>> Leaves = SM->GetLeaves();
			AITEST_EQUAL(TEXT("1 leaf after single transition"), Leaves.Num(), 1);
			AITEST_TRUE(TEXT("Leaf is A"), Leaves[0].Get() == A);
		}

		// Parallel leaves
		SM->TestTransitionTo({ A, B });
		{
			TArray<TNonNullPtr<verse::state>> Leaves = SM->GetLeaves();
			AITEST_EQUAL(TEXT("2 leaves in parallel"), Leaves.Num(), 2);
		}

		// After stop
		SM->TestTransitionTo({});
		AITEST_EQUAL(TEXT("Empty after stop"), SM->GetLeaves().Num(), 0);

		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_GetLeaves,
	"System.VerseStateMachine.Integration.GetLeaves");

// ─────────────────────────────────────────────────────────────────────

/**
 * IsStateActive: Verify IsStateActive reports correct state activity.
 */
struct FTest_IsStateActive : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* A    = NewMockState(TEXT("A"), Root);
		verse::test_mock_state* B    = NewMockState(TEXT("B"), Root);

		AITEST_FALSE(TEXT("A not active before transition"), SM->TestIsStateActive(A));

		SM->TestTransitionTo({ A });
		AITEST_TRUE(TEXT("Root active"), SM->TestIsStateActive(Root));
		AITEST_TRUE(TEXT("A active"), SM->TestIsStateActive(A));
		AITEST_FALSE(TEXT("B not active"), SM->TestIsStateActive(B));

		SM->TestTransitionTo({ B });
		AITEST_TRUE(TEXT("B active after transition"), SM->TestIsStateActive(B));
		AITEST_FALSE(TEXT("A not active after transition"), SM->TestIsStateActive(A));

		SM->TestTransitionTo({});
		AITEST_FALSE(TEXT("Root not active after stop"), SM->TestIsStateActive(Root));
		AITEST_FALSE(TEXT("B not active after stop"), SM->TestIsStateActive(B));

		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_IsStateActive,
	"System.VerseStateMachine.Integration.IsStateActive");

// ─────────────────────────────────────────────────────────────────────

/**
 * FullLifecycle: Start → transition → send events → transition → stop.
 *
 *   SM ── Root ─┬─ A ── A1
 *               └─ B ── B1
 */
struct FTest_FullLifecycle : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		verse::test_mock_state* Root = NewMockState(TEXT("Root"), SM);
		verse::test_mock_state* A    = NewMockState(TEXT("A"), Root);
		verse::test_mock_state* B    = NewMockState(TEXT("B"), Root);
		verse::test_mock_state* A1   = NewMockState(TEXT("A1"), A);
		verse::test_mock_state* B1   = NewMockState(TEXT("B1"), B);

		// Start: transition to A1
		SM->TestTransitionTo({ A1 });
		AITEST_TRUE(TEXT("Root active"), SM->TestIsStateActive(Root));
		AITEST_TRUE(TEXT("A active"), SM->TestIsStateActive(A));
		AITEST_TRUE(TEXT("A1 active"), SM->TestIsStateActive(A1));
		ClearLog();

		// SendDown
		SM->SendDown(NewMockEvent());
		AITEST_TRUE(TEXT("Root received on SendDown"), Log->Contains(TEXT("Root"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("A received on SendDown"), Log->Contains(TEXT("A"), TestEvents::OnReceive));
		AITEST_TRUE(TEXT("A1 received on SendDown"), Log->Contains(TEXT("A1"), TestEvents::OnReceive));
		AITEST_FALSE(TEXT("B NOT received on SendDown"), Log->Contains(TEXT("B"), TestEvents::OnReceive));
		ClearLog();

		// SendUp
		SM->SendUp(NewMockEvent());
		AITEST_TRUE(TEXT("A1 before A on SendUp"), Log->IsBefore(TEXT("A1"), TestEvents::OnReceive,
		                                                         TEXT("A"), TestEvents::OnReceive));
		ClearLog();

		// Transition to B1
		SM->TestTransitionTo({ B1 });
		AITEST_TRUE(TEXT("A1 exited"), Log->Contains(TEXT("A1"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("A exited"), Log->Contains(TEXT("A"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("B entered"), Log->Contains(TEXT("B"), TestEvents::OnEnter));
		AITEST_TRUE(TEXT("B1 entered"), Log->Contains(TEXT("B1"), TestEvents::OnEnter));
		ClearLog();

		// Stop
		SM->TestTransitionTo({});
		AITEST_TRUE(TEXT("B1 exited on stop"), Log->Contains(TEXT("B1"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("B exited on stop"), Log->Contains(TEXT("B"), TestEvents::OnExit));
		AITEST_TRUE(TEXT("Root exited on stop"), Log->Contains(TEXT("Root"), TestEvents::OnExit));

		AITEST_EQUAL(TEXT("No leaves after stop"), SM->GetLeaves().Num(), 0);
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_FullLifecycle,
	"System.VerseStateMachine.Integration.FullLifecycle");

// ─────────────────────────────────────────────────────────────────────

/**
 * GetDiagnostic: Verify GetDiagnostic() returns a valid diagnostic object.
 */
struct FTest_GetDiagnostic : FTestBase
{
	virtual bool InstantTest() override
	{
		verse::test_mock_state_machine* SM = NewMockStateMachine();
		TNonNullPtr<verse::diagnostic> Diag = SM->GetDiagnostic();
		AITEST_NOT_NULL(TEXT("Diagnostic should be valid"), Diag.Get());
		return true;
	}
};
IMPLEMENT_VERSE_SM_INSTANT_TEST(FTest_GetDiagnostic,
	"System.VerseStateMachine.Integration.GetDiagnostic");

} // namespace UE::VerseStateMachine::Test

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITOR
