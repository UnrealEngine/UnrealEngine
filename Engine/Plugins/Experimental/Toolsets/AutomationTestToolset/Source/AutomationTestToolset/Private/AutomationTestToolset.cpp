// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutomationTestToolset.h"

#include "AutomationGroupFilter.h"
#include "AutomationControllerSettings.h"
#include "AutomationState.h"
#include "AutomationTestToolsetSubsystem.h"
#include "Editor.h"
#include "IAutomationControllerManager.h"
#include "IAutomationReport.h"
#include "Misc/FilterCollection.h"

DEFINE_LOG_CATEGORY_STATIC(LogAutomationTestToolsetTools, Log, All);

// Returns the subsystem only if both it and its automation controller are valid.
// Tools that need a working controller use this; DiscoverTests bypasses it since
// it must work before the controller is fully initialized.
static UAutomationTestToolsetSubsystem* GetSubsystem()
{
	if (GEditor == nullptr)
	{
		return nullptr;
	}
	UAutomationTestToolsetSubsystem* Subsystem = GEditor->GetEditorSubsystem<UAutomationTestToolsetSubsystem>();
	if (Subsystem == nullptr || !Subsystem->GetAutomationController().IsValid())
	{
		return nullptr;
	}
	return Subsystem;
}

// Developer iteration recipe (Python, run via run_python_file or similar):
//
//   import importlib, my_pkg.tests.test_foo
//   importlib.reload(my_pkg.tests.test_foo)
//   unreal.AutomationTestToolset.discover_tests(b_force_rediscover=True)
//
// The existing PythonTestRunner stays put - its FPythonAutomationTest::GetTests
// re-calls unittest_runner.discover_tests, which walks the reloaded module dict
// and yields any added or removed test methods.
UToolCallAsyncResultBool* UAutomationTestToolset::DiscoverTests(bool bForceRediscover)
{
	UAutomationTestToolsetSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UAutomationTestToolsetSubsystem>() : nullptr;
	if (Subsystem == nullptr)
	{
		UToolCallAsyncResultBool* ErrorResult = NewObject<UToolCallAsyncResultBool>();
		ErrorResult->SetError(TEXT("AutomationTestToolsetSubsystem is not available"));
		return ErrorResult;
	}

	IAutomationControllerManagerPtr Controller = Subsystem->GetAutomationController();
	if (!bForceRediscover && Controller.IsValid() && Controller->GetFilteredReports().Num() > 0)
	{
		UToolCallAsyncResultBool* Result = NewObject<UToolCallAsyncResultBool>();
		Result->SetValue(true);
		return Result;
	}

	// Force-rediscover path: re-trigger the worker handshake so the controller re-polls
	// FAutomationTestFramework. Each registered test's GetTests() runs again, picking up
	// any Python modules that were reloaded mid-session.
	UToolCallAsyncResultBool* Result = NewObject<UToolCallAsyncResultBool>();
	Subsystem->SetPendingDiscoveryResult(Result);
	Subsystem->RequestWorkerDiscovery();
	return Result;
}

FAutomationTestListResult UAutomationTestToolset::ListTests(const FString& NameFilter, const FString& TagFilter, int32 Limit)
{
	FAutomationTestListResult ListResult;

	UAutomationTestToolsetSubsystem* Subsystem = GetSubsystem();
	if (Subsystem == nullptr)
	{
		return ListResult;
	}

	IAutomationControllerManagerPtr Controller = Subsystem->GetAutomationController();
	TArray<TSharedPtr<IAutomationReport>>& TopLevelReports = Controller->GetFilteredReports();

	TArray<TSharedPtr<IAutomationReport>> LeafReports;
	UAutomationTestToolsetSubsystem::CollectLeafReports(TopLevelReports, LeafReports);

	for (const TSharedPtr<IAutomationReport>& Report : LeafReports)
	{
		if (!Report.IsValid())
		{
			continue;
		}

		const FString& FullPath = Report->GetFullTestPath();

		if (!NameFilter.IsEmpty() && !FullPath.Contains(NameFilter))
		{
			continue;
		}
		if (!TagFilter.IsEmpty() && !Report->GetTags().Contains(TagFilter))
		{
			continue;
		}

		ListResult.Total++;

		if (Limit > 0 && ListResult.Tests.Num() >= Limit)
		{
			continue;
		}

		ListResult.Tests.Add(FullPath);
	}

	ListResult.Returned = ListResult.Tests.Num();
	return ListResult;
}

UToolCallAsyncResultAutomationTestRun* UAutomationTestToolset::RunTests(const TArray<FString>& TestNames)
{
	UAutomationTestToolsetSubsystem* Subsystem = GetSubsystem();
	if (Subsystem == nullptr)
	{
		UToolCallAsyncResultAutomationTestRun* ErrorResult = NewObject<UToolCallAsyncResultAutomationTestRun>();
		ErrorResult->SetError(TEXT("AutomationTestToolsetSubsystem is not available"));
		return ErrorResult;
	}

	if (TestNames.IsEmpty())
	{
		UToolCallAsyncResultAutomationTestRun* ErrorResult = NewObject<UToolCallAsyncResultAutomationTestRun>();
		ErrorResult->SetError(TEXT("No test names provided"));
		return ErrorResult;
	}

	IAutomationControllerManagerPtr Controller = Subsystem->GetAutomationController();

	Controller->StopTests();
	Controller->SetEnabledTests(TestNames);

	UToolCallAsyncResultAutomationTestRun* Result = NewObject<UToolCallAsyncResultAutomationTestRun>();
	Subsystem->SetPendingRunResult(Result, TestNames);

	Controller->RunTests(true);

	// Enable completion polling only after RunTests has set the controller to Running.
	Subsystem->EnableRunResultPolling();

	return Result;
}

UToolCallAsyncResultAutomationTestRun* UAutomationTestToolset::RunTestsByFilter(const FString& FilterExpression)
{
	UAutomationTestToolsetSubsystem* Subsystem = GetSubsystem();
	if (Subsystem == nullptr)
	{
		UToolCallAsyncResultAutomationTestRun* ErrorResult = NewObject<UToolCallAsyncResultAutomationTestRun>();
		ErrorResult->SetError(TEXT("AutomationTestToolsetSubsystem is not available"));
		return ErrorResult;
	}

	if (FilterExpression.IsEmpty())
	{
		UToolCallAsyncResultAutomationTestRun* ErrorResult = NewObject<UToolCallAsyncResultAutomationTestRun>();
		ErrorResult->SetError(TEXT("Filter expression is empty"));
		return ErrorResult;
	}

	// Parse the filter expression. Syntax mirrors AutomationCommandline.cpp's
	// GenerateTestNamesFromCommandLine so the LLM and the -ExecCmds=Automation
	// RunTests path accept the same input.
	TArray<FString> ArgumentNames;
	FilterExpression.ParseIntoArray(ArgumentNames, TEXT("+"), true);

	UAutomationControllerSettings* Settings =
		UAutomationControllerSettings::StaticClass()->GetDefaultObject<UAutomationControllerSettings>();

	TArray<FAutomatedTestFilter> FiltersList;
	for (FString ArgumentName : ArgumentNames)
	{
		ArgumentName.TrimStartAndEndInline();
		if (ArgumentName.IsEmpty())
		{
			continue;
		}

		const FString FilterPrefix = TEXT("StartsWith:");
		const FString GroupPrefix = TEXT("Group:");

		if (ArgumentName.StartsWith(FilterPrefix))
		{
			FString FilterName = ArgumentName.RightChop(FilterPrefix.Len()).TrimStart();
			if (!FilterName.EndsWith(TEXT(".")))
			{
				FilterName += TEXT(".");
			}
			FiltersList.Add(FAutomatedTestFilter(FilterName, true, false));
		}
		else if (ArgumentName.StartsWith(GroupPrefix))
		{
			FString GroupName = ArgumentName.RightChop(GroupPrefix.Len()).TrimStart();
			bool bFoundGroup = false;
			for (const FAutomatedTestGroup& GroupEntry : Settings->Groups)
			{
				if (GroupEntry.Name == GroupName)
				{
					bFoundGroup = true;
					FiltersList.Append(GroupEntry.Filters);
					break;
				}
			}
			if (!bFoundGroup)
			{
				UToolCallAsyncResultAutomationTestRun* ErrorResult = NewObject<UToolCallAsyncResultAutomationTestRun>();
				ErrorResult->SetError(FString::Printf(TEXT("No matching automation test group named '%s'"), *GroupName));
				return ErrorResult;
			}
		}
		else
		{
			bool bMatchFromStart = false;
			bool bMatchFromEnd = false;
			if (ArgumentName.StartsWith(TEXT("^")))
			{
				bMatchFromStart = true;
				ArgumentName.RightChopInline(1);
			}
			if (ArgumentName.EndsWith(TEXT("$")))
			{
				bMatchFromEnd = true;
				ArgumentName.LeftChopInline(1);
			}
			FiltersList.Add(FAutomatedTestFilter(ArgumentName, bMatchFromStart, bMatchFromEnd));
		}
	}

	if (FiltersList.IsEmpty())
	{
		UToolCallAsyncResultAutomationTestRun* ErrorResult = NewObject<UToolCallAsyncResultAutomationTestRun>();
		ErrorResult->SetError(TEXT("Filter expression yielded no filters"));
		return ErrorResult;
	}

	IAutomationControllerManagerPtr Controller = Subsystem->GetAutomationController();
	Controller->StopTests();

	// Two-pass filter so the runner actually picks the right set:
	//   1. Widen the filter to the full tree and disable everything. The
	//      post-discovery state has bEnabled=true on every leaf, and the
	//      runner's selector (FAutomationReport::GetEnabledTestReports) walks
	//      the full ChildReports tree -- not FilteredChildReports -- collecting
	//      any leaf with bEnabled=true. If we skip this step, every test runs.
	//   2. Narrow to the filter expression and enable only the matching subset
	//      in a single recursion via SetVisibleTestsEnabled. This avoids the
	//      O(LeafReports * RequestedNames) per-leaf membership check that
	//      FAutomationReport::SetEnabledTests does in the explicit-names path.
	TSharedPtr<AutomationFilterCollection> EmptyFilters = MakeShared<AutomationFilterCollection>();
	Controller->SetFilter(EmptyFilters);
	Controller->SetVisibleTestsEnabled(false);

	TSharedPtr<AutomationFilterCollection> FilterCollection = MakeShared<AutomationFilterCollection>();
	TSharedPtr<FAutomationGroupFilter> GroupFilter = MakeShared<FAutomationGroupFilter>(FiltersList);
	FilterCollection->Add(GroupFilter);
	Controller->SetFilter(FilterCollection);
	Controller->SetVisibleTestsEnabled(true);

	TArray<FString> EnabledNames;
	Controller->GetEnabledTestNames(EnabledNames);

	if (EnabledNames.IsEmpty())
	{
		// Widen the tree back before returning; SetFilter above narrowed it.
		Controller->SetFilter(EmptyFilters);
		Controller->SetVisibleTestsEnabled(true);

		UToolCallAsyncResultAutomationTestRun* ErrorResult = NewObject<UToolCallAsyncResultAutomationTestRun>();
		ErrorResult->SetError(FString::Printf(TEXT("No automation tests matched filter '%s'"), *FilterExpression));
		return ErrorResult;
	}

	UToolCallAsyncResultAutomationTestRun* Result = NewObject<UToolCallAsyncResultAutomationTestRun>();
	Subsystem->SetPendingRunResult(Result, EnabledNames);
	Subsystem->SetRestoreFilterOnComplete(true);

	Controller->RunTests(true);
	Subsystem->EnableRunResultPolling();

	return Result;
}

FAutomationTestRunResults UAutomationTestToolset::GetTestResults()
{
	UAutomationTestToolsetSubsystem* Subsystem = GetSubsystem();
	if (Subsystem == nullptr)
	{
		return FAutomationTestRunResults();
	}

	return UAutomationTestToolsetSubsystem::BuildRunResults(Subsystem->GetAutomationController(), Subsystem->GetRunningTestNames());
}

FAutomationControllerStatus UAutomationTestToolset::GetTestStatus()
{
	FAutomationControllerStatus Status;

	UAutomationTestToolsetSubsystem* Subsystem = GetSubsystem();
	if (Subsystem == nullptr)
	{
		Status.State = TEXT("Disabled");
		return Status;
	}

	IAutomationControllerManagerPtr Controller = Subsystem->GetAutomationController();

	Status.State = TEXT("Disabled");
	switch (Controller->GetTestState())
	{
	case EAutomationControllerModuleState::Ready:    Status.State = TEXT("Ready");    break;
	case EAutomationControllerModuleState::Running:  Status.State = TEXT("Running");  break;
	case EAutomationControllerModuleState::Disabled: Status.State = TEXT("Disabled"); break;
	}

	TArray<TSharedPtr<IAutomationReport>> EnabledReports = Controller->GetEnabledReports();
	TArray<TSharedPtr<IAutomationReport>> LeafReports;
	UAutomationTestToolsetSubsystem::CollectLeafReports(EnabledReports, LeafReports);

	for (const TSharedPtr<IAutomationReport>& Report : LeafReports)
	{
		if (!Report.IsValid())
		{
			continue;
		}
		EAutomationState State = Report->GetState(0, 0);
		if (State == EAutomationState::Success)
		{
			Status.NumComplete++;
			Status.NumPassed++;
		}
		else if (State == EAutomationState::Fail)
		{
			Status.NumComplete++;
			Status.NumFailed++;
		}
		else if (State == EAutomationState::Skipped)
		{
			Status.NumComplete++;
		}
	}

	Status.NumEnabled = Controller->GetEnabledTestsNum();

	return Status;
}

bool UAutomationTestToolset::StopTests()
{
	UAutomationTestToolsetSubsystem* Subsystem = GetSubsystem();
	if (Subsystem == nullptr)
	{
		return false;
	}

	Subsystem->GetAutomationController()->StopTests();

	UToolCallAsyncResultAutomationTestRun* PendingResult = Subsystem->GetPendingRunResult();
	if (PendingResult != nullptr && !PendingResult->bIsComplete)
	{
		PendingResult->SetError(TEXT("Tests stopped by user"));
	}

	return true;
}
