// Copyright Epic Games, Inc. All Rights Reserved.

#include "CQTest.h"

#include "AutomationState.h"
#include "AutomationTestToolset.h"
#include "AutomationTestToolsetSubsystem.h"
#include "Editor.h"

TEST_CLASS(AutomationTestToolsetTest, "AIAssistant.Toolsets.AutomationTestToolset")
{
	// --- DiscoverTests ---

	TEST_METHOD(DiscoverTests_ReturnsAsyncResult)
	{
		UToolCallAsyncResultBool* Result = UAutomationTestToolset::DiscoverTests();
		ASSERT_THAT(IsNotNull(Result));
	}

	TEST_METHOD(DiscoverTests_SecondCallReturnsReadyImmediately)
	{
		// First call triggers discovery (or returns ready if already done).
		UToolCallAsyncResultBool* First = UAutomationTestToolset::DiscoverTests();
		ASSERT_THAT(IsNotNull(First));

		// If the first call already completed synchronously, second should be instant.
		if (First->bIsComplete && First->Error.IsEmpty())
		{
			UToolCallAsyncResultBool* Second = UAutomationTestToolset::DiscoverTests();
			ASSERT_THAT(IsNotNull(Second));
			ASSERT_THAT(IsTrue(Second->bIsComplete));
			ASSERT_THAT(IsTrue(Second->Error.IsEmpty()));
		}
	}

	// --- ListTests ---

	TEST_METHOD(ListTests_ReturnsMatchingTests)
	{
		// Total counts every match; Returned is that count capped at Limit, which
		// defaults to 200.
		const FAutomationTestListResult Result = UAutomationTestToolset::ListTests();
		ASSERT_THAT(AreEqual(FMath::Min(Result.Total, 200), Result.Returned));
	}

	TEST_METHOD(ListTests_NameFilterReducesResults)
	{
		const FAutomationTestListResult AllTests = UAutomationTestToolset::ListTests(TEXT(""), TEXT(""), 0);
		const FAutomationTestListResult Filtered = UAutomationTestToolset::ListTests(TEXT("AutomationTestToolset"), TEXT(""), 0);

		// Filtered should have fewer or equal matches.
		ASSERT_THAT(IsTrue(Filtered.Total <= AllTests.Total));
	}

	TEST_METHOD(ListTests_LimitCapsResults)
	{
		// Establish that there are more matches than the limit first, otherwise an
		// exact Returned of 2 would be indistinguishable from "only 2 tests exist".
		const FAutomationTestListResult Result = UAutomationTestToolset::ListTests(TEXT(""), TEXT(""), 2);
		ASSERT_THAT(IsTrue(Result.Total > 2));
		ASSERT_THAT(AreEqual(2, Result.Returned));
	}

	// --- GetTestStatus ---

	TEST_METHOD(GetTestStatus_ReturnsState)
	{
		const FAutomationControllerStatus Result = UAutomationTestToolset::GetTestStatus();
		ASSERT_THAT(IsTrue(!Result.State.IsEmpty()));
		ASSERT_THAT(IsTrue(Result.NumComplete <= Result.NumEnabled));
	}

	// --- GetTestResults ---

	TEST_METHOD(GetTestResults_SummaryCountsMatchEntryStates)
	{
		const FAutomationTestRunResults Result = UAutomationTestToolset::GetTestResults();

		// The summary counters are accumulated separately from the per-test entries, so
		// re-derive them here to catch a mis-mapped state. NotRun and InProcess fall into
		// no bucket, hence the sum is <= Total rather than equal to it.
		int32 Passed = 0;
		int32 Failed = 0;
		int32 Skipped = 0;
		for (const FAutomationTestResultEntry& Entry : Result.Tests)
		{
			ASSERT_THAT(IsTrue(!Entry.Name.IsEmpty()));

			switch (Entry.State)
			{
			case EAutomationState::Success: Passed++;  break;
			case EAutomationState::Fail:    Failed++;  break;
			case EAutomationState::Skipped: Skipped++; break;
			default: break;
			}
		}

		ASSERT_THAT(AreEqual(Passed, Result.Passed));
		ASSERT_THAT(AreEqual(Failed, Result.Failed));
		ASSERT_THAT(AreEqual(Skipped, Result.Skipped));
		ASSERT_THAT(IsTrue(Passed + Failed + Skipped <= Result.Total));
	}

	// --- RunTests ---

	TEST_METHOD(RunTests_EmptyArrayReturnsError)
	{
		UToolCallAsyncResultAutomationTestRun* Result = UAutomationTestToolset::RunTests({});
		ASSERT_THAT(IsNotNull(Result));
		ASSERT_THAT(IsTrue(Result->bIsComplete));
		ASSERT_THAT(IsTrue(!Result->Error.IsEmpty()));
	}

	// --- Subsystem ---

	TEST_METHOD(Subsystem_IsAvailable)
	{
		UAutomationTestToolsetSubsystem* Subsystem = GEditor->GetEditorSubsystem<UAutomationTestToolsetSubsystem>();
		ASSERT_THAT(IsNotNull(Subsystem));
		ASSERT_THAT(IsTrue(Subsystem->GetAutomationController().IsValid()));
	}

};
