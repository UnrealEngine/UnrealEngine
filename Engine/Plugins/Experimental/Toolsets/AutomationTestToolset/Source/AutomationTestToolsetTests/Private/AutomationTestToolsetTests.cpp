// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CQTest.h"

#include "AutomationState.h"
#include "AutomationTestToolset.h"
#include "AutomationTestToolsetTestBridge.h"
#include "Editor.h"
#include "IAutomationControllerManager.h"
#include "IAutomationReport.h"
#include "Misc/ScopeExit.h"

TEST_CLASS(AutomationTestToolsetTest, "AIAssistant.Toolsets.AutomationTestToolset")
{
	UAutomationTestToolset* Toolset = nullptr;
	TStrongObjectPtr<UAutomationTestToolsetTestBridge> CompletionListener;

	// Cases below dereference Toolset unchecked: CQTest skips a test body when setup fails.
	BEFORE_EACH()
	{
		Toolset = GEditor->GetEditorSubsystem<UAutomationTestToolset>();
		ASSERT_THAT(IsNotNull(Toolset));
		ASSERT_THAT(IsTrue(Toolset->GetAutomationController().IsValid()));
	}

	// --- DiscoverTests ---

	TEST_METHOD(DiscoverTests_ReturnsAsyncResult)
	{
		UAsyncFunctionResultBool* Result = Toolset->DiscoverTests();
		ASSERT_THAT(IsNotNull(Result));
	}

	TEST_METHOD(DiscoverTests_SecondCallReturnsReadyImmediately)
	{
		// First call triggers discovery (or returns ready if already done).
		UAsyncFunctionResultBool* First = Toolset->DiscoverTests();
		ASSERT_THAT(IsNotNull(First));

		// If the first call already completed synchronously, second should be instant.
		if (First->bIsComplete && First->Error.IsEmpty())
		{
			UAsyncFunctionResultBool* Second = Toolset->DiscoverTests();
			ASSERT_THAT(IsNotNull(Second));
			ASSERT_THAT(IsTrue(Second->bIsComplete));
			ASSERT_THAT(IsTrue(Second->Error.IsEmpty()));
		}
	}

	TEST_METHOD(DiscoverTests_ReentrantCallCompletes)
	{
		CompletionListener.Reset(NewObject<UAutomationTestToolsetTestBridge>());
		CompletionListener->Toolset = Toolset;

		TStrongObjectPtr<UAsyncFunctionResultBool> FirstDiscoveryResult(Toolset->DiscoverTests(true));
		FirstDiscoveryResult->OnCompleted.AddDynamic(CompletionListener.Get(), &UAutomationTestToolsetTestBridge::ChainDiscovery);

		CompletionListener->CompleteDiscovery();
		ASSERT_THAT(IsNotNull(CompletionListener->ChainedDiscoveryResult));

		CompletionListener->CompleteDiscovery();
		ASSERT_THAT(IsTrue(CompletionListener->ChainedDiscoveryResult->bIsComplete));
	}

	TEST_METHOD(DiscoverTests_ReentrantSupersedingCallCompletes)
	{
		CompletionListener.Reset(NewObject<UAutomationTestToolsetTestBridge>());
		CompletionListener->Toolset = Toolset;

		TStrongObjectPtr<UAsyncFunctionResultBool> FirstDiscoveryResult(Toolset->DiscoverTests(true));
		FirstDiscoveryResult->OnCompleted.AddDynamic(CompletionListener.Get(), &UAutomationTestToolsetTestBridge::ChainDiscovery);
		TStrongObjectPtr<UAsyncFunctionResultBool> SupersedingDiscoveryResult(Toolset->DiscoverTests(true));
		ASSERT_THAT(IsNotNull(CompletionListener->ChainedDiscoveryResult));
		ASSERT_THAT(IsTrue(SupersedingDiscoveryResult->bIsComplete));

		CompletionListener->CompleteDiscovery();
		ASSERT_THAT(IsTrue(CompletionListener->ChainedDiscoveryResult->bIsComplete));
	}

	// --- ListTests ---

	TEST_METHOD(ListTests_ReturnsMatchingTests)
	{
		// Total counts every match; Returned is that count capped at Limit, which
		// defaults to 200.
		const FAutomationTestListResult Result = Toolset->ListTests();
		ASSERT_THAT(AreEqual(FMath::Min(Result.Total, 200), Result.Returned));
	}

	TEST_METHOD(ListTests_NameFilterReducesResults)
	{
		const FAutomationTestListResult AllTests = Toolset->ListTests(TEXT(""), TEXT(""), 0);
		const FAutomationTestListResult Filtered = Toolset->ListTests(TEXT("AutomationTestToolset"), TEXT(""), 0);

		// Filtered should have fewer or equal matches.
		ASSERT_THAT(IsTrue(Filtered.Total <= AllTests.Total));
	}

	TEST_METHOD(ListTests_LimitCapsResults)
	{
		// Establish that there are more matches than the limit first, otherwise an
		// exact Returned of 2 would be indistinguishable from "only 2 tests exist".
		const FAutomationTestListResult Result = Toolset->ListTests(TEXT(""), TEXT(""), 2);
		ASSERT_THAT(IsTrue(Result.Total > 2));
		ASSERT_THAT(AreEqual(2, Result.Returned));
	}

	// --- GetTestStatus ---

	TEST_METHOD(GetTestStatus_ReturnsState)
	{
		const FAutomationControllerStatus Result = Toolset->GetTestStatus();
		ASSERT_THAT(IsTrue(!Result.State.IsEmpty()));
		ASSERT_THAT(IsTrue(Result.NumComplete <= Result.NumEnabled));
	}

	// --- GetTestResults ---

	TEST_METHOD(GetTestResults_SummaryCountsMatchEntryStates)
	{
		const FAutomationTestRunResults Result = Toolset->GetTestResults();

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
		UToolCallAsyncResultAutomationTestRun* Result = Toolset->RunTests({});
		ASSERT_THAT(IsNotNull(Result));
		ASSERT_THAT(IsTrue(Result->bIsComplete));
		ASSERT_THAT(IsTrue(!Result->Error.IsEmpty()));
	}

	TEST_METHOD(RunTests_ReentrantCompletionPreservesChainedRun)
	{
		CompletionListener.Reset(NewObject<UAutomationTestToolsetTestBridge>());
		CompletionListener->Toolset = Toolset;

		TStrongObjectPtr<UToolCallAsyncResultAutomationTestRun> FirstRunResult(CompletionListener->SetPendingTestRun());
		FirstRunResult->OnCompleted.AddDynamic(CompletionListener.Get(), &UAutomationTestToolsetTestBridge::ChainTestRun);

		CompletionListener->CompleteTestRun();
		ASSERT_THAT(IsNotNull(CompletionListener->ChainedRunResult));
		ASSERT_THAT(IsTrue(CompletionListener->IsChainedRunStatePending()));

		CompletionListener->CompleteTestRun();
		ASSERT_THAT(IsTrue(CompletionListener->ChainedRunResult->bIsComplete));
	}

	TEST_METHOD(RunTests_ReentrantSupersedingCallCompletes)
	{
		CompletionListener.Reset(NewObject<UAutomationTestToolsetTestBridge>());
		CompletionListener->Toolset = Toolset;

		TStrongObjectPtr<UToolCallAsyncResultAutomationTestRun> FirstRunResult(CompletionListener->SetPendingTestRun());
		FirstRunResult->OnCompleted.AddDynamic(CompletionListener.Get(), &UAutomationTestToolsetTestBridge::ChainTestRun);
		TStrongObjectPtr<UToolCallAsyncResultAutomationTestRun> SupersedingRunResult(CompletionListener->SetPendingTestRun());
		ASSERT_THAT(IsNotNull(CompletionListener->ChainedRunResult));
		ASSERT_THAT(IsTrue(SupersedingRunResult->bIsComplete));

		CompletionListener->CompleteTestRun();
		ASSERT_THAT(IsTrue(CompletionListener->ChainedRunResult->bIsComplete));
	}

	// --- Reinstancing ---

	TEST_METHOD(Reinstancing_ReplacementTakesOverRunInFlight)
	{
		// Stand-ins for the subsystem before and after a reload, so the live one is left alone.
		UAutomationTestToolset* Superseded = NewObject<UAutomationTestToolset>();
		UAutomationTestToolset* Replacement = NewObject<UAutomationTestToolset>();
		ON_SCOPE_EXIT
		{
			UAutomationTestToolsetTestBridge::Unbind(Replacement);
		};

		CompletionListener.Reset(NewObject<UAutomationTestToolsetTestBridge>());
		CompletionListener->Toolset = Superseded;
		TStrongObjectPtr<UToolCallAsyncResultAutomationTestRun> InFlightRun(CompletionListener->SetPendingTestRun());

		UAutomationTestToolsetTestBridge::Reinstance(Superseded, Replacement);

		ASSERT_THAT(IsTrue(Replacement->GetAutomationController().IsValid()));
		ASSERT_THAT(AreEqual(Toolset->ListTests(TEXT(""), TEXT(""), 0).Total, Replacement->ListTests(TEXT(""), TEXT(""), 0).Total));

		CompletionListener->Toolset = Replacement;
		ASSERT_THAT(IsFalse(InFlightRun->bIsComplete));
		CompletionListener->CompleteTestRun();
		ASSERT_THAT(IsTrue(InFlightRun->bIsComplete));
	}

};

TEST_CLASS(AutomationTestToolsetStatusTest, "AIAssistant.Toolsets.AutomationTestToolset")
{
	TStrongObjectPtr<UAutomationTestToolsetTestBridge> Bridge;
	IAutomationControllerManagerPtr Controller;

	BEFORE_EACH()
	{
		UAutomationTestToolset* EditorToolset = GEditor->GetEditorSubsystem<UAutomationTestToolset>();
		ASSERT_THAT(IsNotNull(EditorToolset));
		Controller = EditorToolset->GetAutomationController();
		ASSERT_THAT(IsTrue(Controller.IsValid()));

		Bridge.Reset(NewObject<UAutomationTestToolsetTestBridge>());
		Bridge->Toolset = NewObject<UAutomationTestToolset>();
		Bridge->SetAutomationController(Controller);
	}

	void AssertRequestedTestHasNoResults()
	{
		const FAutomationControllerStatus Status = Bridge->Toolset->GetTestStatus();
		ASSERT_THAT(AreEqual(1, Status.NumEnabled));
		ASSERT_THAT(AreEqual(0, Status.NumComplete));
		ASSERT_THAT(AreEqual(0, Status.NumPassed));
		ASSERT_THAT(AreEqual(0, Status.NumFailed));
	}

	TEST_METHOD(GetTestStatus_PendingRunExcludesUnrelatedReports)
	{
		Bridge->SetPendingTestRun();
		AssertRequestedTestHasNoResults();
	}

	TEST_METHOD(GetTestStatus_StoppedRunKeepsRequestedTests)
	{
		UToolCallAsyncResultAutomationTestRun* Result = Bridge->SetPendingTestRun();
		Result->SetError(TEXT("Tests stopped by user"));
		Bridge->CompleteTestRun();
		AssertRequestedTestHasNoResults();
	}

	TEST_METHOD(GetTestStatus_CompletedRunKeepsRequestedTests)
	{
		Bridge->SetPendingTestRun();
		Bridge->CompleteTestRun();
		AssertRequestedTestHasNoResults();
	}

	TEST_METHOD(GetTestStatus_ReplacementRunReplacesRequestedTests)
	{
		Bridge->SetPendingTestRun();
		Bridge->CompleteTestRun();
		Bridge->SetPendingTestRun({ TEXT("Replacement.First"), TEXT("Replacement.Second") });
		const FAutomationControllerStatus Status = Bridge->Toolset->GetTestStatus();
		ASSERT_THAT(AreEqual(2, Status.NumEnabled));
		ASSERT_THAT(AreEqual(0, Status.NumComplete));
		ASSERT_THAT(AreEqual(0, Status.NumPassed));
		ASSERT_THAT(AreEqual(0, Status.NumFailed));
	}

	TEST_METHOD(GetTestStatus_SelectedReportMatchesDetailedResults)
	{
		const FAutomationTestListResult Available = Bridge->Toolset->ListTests(TEXT(""), TEXT(""), 1);
		ASSERT_THAT(AreEqual(1, Available.Returned));
		Bridge->SetPendingTestRun(Available.Tests);
		const FAutomationTestRunResults Results = Bridge->Toolset->GetTestResults();
		ASSERT_THAT(AreEqual(1, Results.Total));
		const FAutomationControllerStatus Status = Bridge->Toolset->GetTestStatus();
		ASSERT_THAT(AreEqual(1, Status.NumEnabled));
		ASSERT_THAT(AreEqual(Results.Passed + Results.Failed + Results.Skipped, Status.NumComplete));
		ASSERT_THAT(AreEqual(Results.Passed, Status.NumPassed));
		ASSERT_THAT(AreEqual(Results.Failed, Status.NumFailed));
	}

	TEST_METHOD(GetTestStatus_BeforeFirstRunUsesControllerSelection)
	{
		TArray<TSharedPtr<IAutomationReport>> Reports = Controller->GetEnabledReports();
		int32 Complete = 0;
		int32 Passed = 0;
		int32 Failed = 0;
		for (int32 Index = 0; Index < Reports.Num(); ++Index)
		{
			const TSharedPtr<IAutomationReport> Report = Reports[Index];
			if (!Report.IsValid())
			{
				continue;
			}
			if (Report->IsParent())
			{
				Reports.Append(Report->GetFilteredChildren());
				continue;
			}
			const EAutomationState State = Report->GetState(0, 0);
			Passed += State == EAutomationState::Success;
			Failed += State == EAutomationState::Fail;
			Complete += State == EAutomationState::Success || State == EAutomationState::Fail || State == EAutomationState::Skipped;
		}
		const FAutomationControllerStatus Status = Bridge->Toolset->GetTestStatus();
		ASSERT_THAT(AreEqual(Controller->GetEnabledTestsNum(), Status.NumEnabled));
		ASSERT_THAT(AreEqual(Complete, Status.NumComplete));
		ASSERT_THAT(AreEqual(Passed, Status.NumPassed));
		ASSERT_THAT(AreEqual(Failed, Status.NumFailed));
	}
};
