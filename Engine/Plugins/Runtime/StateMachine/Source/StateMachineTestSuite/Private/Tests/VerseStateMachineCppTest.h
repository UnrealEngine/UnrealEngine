// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "AITestsCommon.h"
#include "VerseStateMachineCppTestTypes.h"
#include "VerseContentScope.h"

namespace UE::VerseStateMachine::Test
{

/**
 * Base class for VerseStateMachine C++ automation tests.
 *
 * Provides:
 * - Verse execution context (required by AutoRTFM::Transact inside state callbacks)
 * - Factory helpers for mock states / state machines
 * - Shared event log for assertion
 */
struct FTestBase : public FAITestBase
{
protected:
	TSharedPtr<FTestLog> Log;
	TUniquePtr<verse::FTransientContentScopeGuard> ContentScopeGuard;

public:
	virtual bool SetUp() override
	{
		if (!FAITestBase::SetUp())
		{
			return false;
		}
		UPackage* Outer = NewAutoDestroyObject<UPackage>();
		ContentScopeGuard = MakeUnique<verse::FTransientContentScopeGuard>(Outer);
		Log = MakeShared<FTestLog>();
		return true;
	}

	virtual void TearDown() override
	{
		ContentScopeGuard.Reset();
		FAITestBase::TearDown();
	}

	verse::test_mock_state_machine* NewMockStateMachine()
	{
		return NewAutoDestroyObject<verse::test_mock_state_machine>();
	}

	verse::test_mock_state* NewMockState(FName InName, verse::state_container* InParent)
	{
		verse::test_mock_state* S = NewAutoDestroyObject<verse::test_mock_state>();
		S->TestName = InName;
		S->TestLog = Log;
		S->Parent.Init(TNonNullPtr<verse::state_container>(InParent), S);
		return S;
	}

	/**
	 * Create a TInterfaceInstance<state_event> for SendUp/SendDown tests.
	 */
	TInterfaceInstance<verse::state_event> NewMockEvent()
	{
		verse::test_mock_state_event* Evt = NewAutoDestroyObject<verse::test_mock_state_event>();
		return TInterfaceInstance<verse::state_event>(Evt);
	}

	void ClearLog()
	{
		Log->Reset();
	}
};

} // namespace UE::VerseStateMachine::Test

/** Editor-only, instant test registration macro. */
#define IMPLEMENT_VERSE_SM_INSTANT_TEST(TestClass, PrettyName) \
	IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(TestClass, PrettyName, \
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

#endif // WITH_EDITOR
