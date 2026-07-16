// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestViewModel.h"

#if WITH_MODULAR_TEST_RUNNER
#include "ModularTestRunner.h"
#include "ModularTestScheduler.h"
#include "ModularSpec.h"
#include "ModularTest.h"
#include "ModularTestExecutor.h"
#include "ModularTestSuite.h"
#include "TestItemDetails.h"
#include "TestItems.h"

#include "Containers/VersePath.h"
#include "HAL/IConsoleManager.h"
#include "IAutomationControllerManager.h"
#include "IAutomationControllerModule.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/ScopedSlowTask.h"
#include "Modules/ModuleManager.h"
#include "ModularTestConfigRegistry.h"
#include "MTFPluginMount.h"

namespace ModularTestViewModel::Private
{
	struct FCheckedTestsCollector : ITestItemVisitor
	{
		TSet<FString> CheckedPluginNames = {};
		TArray<TSharedPtr<FTestItemBase>> CheckedTests = {};

		virtual void Visit(TSharedRef<FTestCaseItem> Item) override
		{
			if (Item->IsChecked())
			{
				CheckedTests.Add(Item);
				if (!Item->GetPluginName().IsEmpty())
				{
					CheckedPluginNames.Add(Item->GetPluginName());
				}
			}
		}
	};

	// The shim's automation name replaces spaces with underscores; lookup keys must match its broadcasts.
	FString MakeBroadcastKey(const FString& RegisteredPath)
	{
		return RegisteredPath.Replace(TEXT(" "), TEXT("_"));
	}

	FString ReadGlobalTagFilter()
	{
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Automation.TestTagGlobalFilter")))
		{
			return CVar->GetString();
		}

		return FString();
	}

	// Skips report bSuccessful=true; the executor's skip marker is the Info entry text.
	bool HasSkipEntry(const FAutomationTestExecutionInfo& Info)
	{
		for (const FAutomationExecutionEntry& Entry : Info.GetEntries())
		{
			if (Entry.Event.Type == EAutomationEventType::Info && (Entry.Event.Message == TEXT("Skipped") || Entry.Event.Message.StartsWith(TEXT("Skipped: "))))
			{
				return true;
			}
		}

		return false;
	}

	struct FPreservedTestState
	{
		bool bChecked = false;
		EAutomationState Status = EAutomationState::NotRun;
		TArray<TSharedRef<FTestLogMessage>> LogMessages;
	};

	struct FPreserveStateVisitor : ITestItemVisitor
	{
		TMap<FName, FPreservedTestState> States;
		TMap<FName, TArray<TSharedRef<FTestLogMessage>>> PluginLogs;
		TMap<FName, FPreservedTestState> SuiteStates;

		virtual void Visit(TSharedRef<FPluginItem> Item) override
		{
			if (Item->GetMountState() == EPluginMountState::Mounted && !Item->GetMessageLogs().IsEmpty())
			{
				PluginLogs.Add(Item->GetPathKey(), Item->GetMessageLogs());
			}
		}

		virtual void Visit(TSharedRef<FSuiteItem> Item) override
		{
			FPreservedTestState State;
			State.Status = Item->GetLifecycleStatus();
			State.LogMessages = Item->GetMessageLogs();
			SuiteStates.Add(Item->GetPathKey(), MoveTemp(State));
		}

		virtual void Visit(TSharedRef<FTestCaseItem> Item) override
		{
			FPreservedTestState State;
			State.bChecked = Item->IsChecked();
			State.Status = Item->GetStatus();
			State.LogMessages = Item->GetMessageLogs();
			States.Add(Item->GetPathKey(), MoveTemp(State));
		}
	};

	TMap<UE::Core::FVersePath, FString> BuildVersePathToPluginNameMap()
	{
		TMap<UE::Core::FVersePath, FString> VersePathToName;

		for (const TSharedRef<IPlugin>& DiscoveredPlugin : IPluginManager::Get().GetDiscoveredPlugins())
		{
			const FString& PluginVersePath = DiscoveredPlugin->GetDescriptor().VersePath;
			if (PluginVersePath.IsEmpty())
			{
				continue;
			}

			if (UE::Core::FVersePath ParsedPath; UE::Core::FVersePath::TryMake(ParsedPath, PluginVersePath) && !VersePathToName.Contains(ParsedPath))
			{
				VersePathToName.Add(MoveTemp(ParsedPath), DiscoveredPlugin->GetName());
			}
		}

		return VersePathToName;
	}

	// A parseable Verse path that matches no local plugin must not fall back to raw-name lookup.
	FString ResolveRefToLocalPluginName(const FModularTestUnresolvedPluginRef& Ref, const TMap<UE::Core::FVersePath, FString>& VersePathToName)
	{
		if (UE::Core::FVersePath ParsedPath; UE::Core::FVersePath::TryMake(ParsedPath, FStringView(Ref.ToString())))
		{
			if (const FString* FoundName = VersePathToName.Find(ParsedPath))
			{
				return *FoundName;
			}

			return FString();
		}

		return Ref.ToString();
	}

	bool IsRefLocallyResolvable(const FModularTestUnresolvedPluginRef& Ref, const TMap<UE::Core::FVersePath, FString>& VersePathToName)
	{
		const FString ResolvedName = ResolveRefToLocalPluginName(Ref, VersePathToName);
		return !ResolvedName.IsEmpty() && IPluginManager::Get().FindPlugin(ResolvedName).IsValid();
	}

	bool AreAllEntryRefsLocal(const FModularTestConfig& Config, const TMap<UE::Core::FVersePath, FString>& VersePathToName)
	{
		for (const FModularTestConfigEntry& Entry : Config.Entries)
		{
			if (!IsRefLocallyResolvable(Entry.TestPlugin, VersePathToName))
			{
				return false;
			}
		}
		return true;
	}

	bool HasAnyMountedCompanion(const FModularTestConfig& Config, const TMap<UE::Core::FVersePath, FString>& VersePathToName)
	{
		for (const FModularTestConfigEntry& Entry : Config.Entries)
		{
			const FString ResolvedName = ResolveRefToLocalPluginName(Entry.TestPlugin, VersePathToName);
			if (ResolvedName.IsEmpty())
			{
				continue;
			}

			TSharedPtr<IPlugin> CompanionPlugin = IPluginManager::Get().FindPlugin(ResolvedName);
			if (CompanionPlugin.IsValid() && CompanionPlugin->IsEnabled() && CompanionPlugin->IsMounted())
			{
				return true;
			}
		}
		return false;
	}

	TArray<FString> MakeCompanionEntryStrings(const FModularTestConfig& Config)
	{
		TArray<FString> Entries;
		Entries.Reserve(Config.Entries.Num());
		for (const FModularTestConfigEntry& Entry : Config.Entries)
		{
			Entries.Add(Entry.TestPlugin.ToString());
		}
		return Entries;
	}
}

struct FItemDetailsVisitor : ITestItemVisitor
{
	TWeakObjectPtr<> DetailsObject;

	FItemDetailsVisitor()
		: DetailsObject(nullptr)
		, PluginObject(NewObject<UPluginDetailsObject>())
		, SuiteObject(NewObject<USuiteDetailsObject>())
		, TestCaseObject(NewObject<UTestCaseDetailsObject>()) {}

	virtual void Visit(TSharedRef<FPluginItem> Item) override
	{
		PluginObject->Details = Item->GetDetails();
		DetailsObject = PluginObject.Get();
	}

	virtual void Visit(TSharedRef<FSuiteItem> Item) override
	{
		SuiteObject->Details = Item->GetDetails();
		DetailsObject = SuiteObject.Get();
	}

	virtual void Visit(TSharedRef<FTestCaseItem> Item) override
	{
		TestCaseObject->Details = Item->GetDetails();
		DetailsObject = TestCaseObject.Get();
	}

private:
	TStrongObjectPtr<UPluginDetailsObject> PluginObject;
	TStrongObjectPtr<USuiteDetailsObject> SuiteObject;
	TStrongObjectPtr<UTestCaseDetailsObject> TestCaseObject;
};

FModularTestViewModel::FModularTestViewModel() 
	: ItemDetailsVisitor(MakeShared<FItemDetailsVisitor>())
{}

FModularTestViewModel::~FModularTestViewModel()
{
	FAutomationTestFramework::Get().OnBeforeAllTestsEvent.RemoveAll(this);
	FAutomationTestFramework::Get().OnAfterAllTestsEvent.RemoveAll(this);
	FAutomationTestFramework::Get().OnTestStartEvent.RemoveAll(this);
	FAutomationTestFramework::Get().OnTestEndEvent.RemoveAll(this);
}

void FModularTestViewModel::Initialize()
{
	FAutomationTestFramework::Get().OnBeforeAllTestsEvent.AddSP(this, &FModularTestViewModel::OnBeforeAllTests);
	FAutomationTestFramework::Get().OnAfterAllTestsEvent.AddSP(this, &FModularTestViewModel::OnAfterAllTests);
	FAutomationTestFramework::Get().OnTestStartEvent.AddSP(this, &FModularTestViewModel::OnTestStart);
	FAutomationTestFramework::Get().OnTestEndEvent.AddSP(this, &FModularTestViewModel::OnTestEnd);
}

void FModularTestViewModel::OnBeforeAllTests()
{
	IsBeforeAllTestsCalled = true;
}

void FModularTestViewModel::OnAfterAllTests()
{
	Running = !IsBeforeAllTestsCalled;

	if (RunTotal == 0)
	{
		return;
	}

	const FString RunSummary = FString::Printf(TEXT("Run complete: %d total, %d passed, %d failed, %d skipped."), RunTotal, RunPassed, RunFailed, RunSkipped);
	for (const TSharedPtr<FTestItemBase>& Root : RootItems)
	{
		if (Root.IsValid() && RunPluginNames.Contains(Root->GetPluginName()))
		{
			Root->AddMessageLog(FTestLogMessage{ RunSummary, RunFailed > 0 ? EAutomationEventType::Error : EAutomationEventType::Info });
		}
	}

	// The framework broadcasts this for every automation session, not just ours; spent counters must not re-append.
	RunTotal = 0;
	RunPassed = 0;
	RunFailed = 0;
	RunSkipped = 0;
	RunPluginNames.Reset();

	OnDataChanged.Broadcast();
}

void FModularTestViewModel::OnTestStart(FAutomationTestBase* StartedTest) const
{
	if (const TSharedPtr<FTestItemBase> Test = GetTestByFullName(StartedTest->GetTestFullName()))
	{
		Test->SetStatus(EAutomationState::InProcess);
		OnDataChanged.Broadcast();
	}
}

void FModularTestViewModel::OnTestEnd(FAutomationTestBase* CompletedTest) const
{
	FAutomationTestExecutionInfo OutInfo;
	CompletedTest->GetExecutionInfo(OutInfo);

	if (const TSharedPtr<FTestItemBase> Test = GetTestByFullName(CompletedTest->GetTestFullName()))
	{
		EAutomationState NewStatus = OutInfo.bSuccessful ? EAutomationState::Success : EAutomationState::Fail;
		if (OutInfo.bSuccessful && ModularTestViewModel::Private::HasSkipEntry(OutInfo))
		{
			NewStatus = EAutomationState::Skipped;
		}

		// Specs map every inner path to one item; keep the strongest result (Fail beats Success beats Skipped).
		const EAutomationState CurrentStatus = Test->GetStatus();
		const bool bKeepCurrent = CurrentStatus == EAutomationState::Fail || (CurrentStatus == EAutomationState::Success && NewStatus == EAutomationState::Skipped);
		if (!bKeepCurrent)
		{
			Test->SetStatus(NewStatus);
		}

		++RunTotal;
		if (NewStatus == EAutomationState::Fail)
		{
			++RunFailed;
		}
		else if (NewStatus == EAutomationState::Skipped)
		{
			++RunSkipped;
		}
		else
		{
			++RunPassed;
		}

		RunPluginNames.Add(Test->GetPluginName());

		const FText Message = FText::Format(NSLOCTEXT("ModularTestRunnerWindow", "CompletionMessage", "Completed in {0} seconds."), {OutInfo.Duration });
		Test->AddMessageLog(FTestLogMessage{ Message.ToString(), EAutomationEventType::Info });
		for (const FAutomationExecutionEntry& Entry : OutInfo.GetEntries())
		{
			Test->AddMessageLog(FTestLogMessage{ Entry.Event.Message, Entry.Event.Type });
		}

		AppendRunSummaryLine(*Test, CompletedTest->GetTestFullName(), NewStatus, OutInfo.Duration);

		OnDataChanged.Broadcast();
	}
}

void FModularTestViewModel::AppendRunSummaryLine(const FTestItemBase& Test, const FString& TestFullName, EAutomationState CompletionStatus, double DurationSeconds) const
{
	FString ResultPath = TestFullName;
	ResultPath.RemoveFromStart(FString::Printf(TEXT("ModularTest.%ls."), *Test.GetPluginName()));

	const TCHAR* StatusLabel = TEXT("Success");
	if (CompletionStatus == EAutomationState::Fail)
	{
		StatusLabel = TEXT("Fail");
	}
	else if (CompletionStatus == EAutomationState::Skipped)
	{
		StatusLabel = TEXT("Skipped");
	}

	for (const TSharedPtr<FTestItemBase>& Root : RootItems)
	{
		if (Root.IsValid() && Root->GetPluginName() == Test.GetPluginName())
		{
			const FString Summary = FString::Printf(TEXT("%ls: %ls (%.2fs)"), *ResultPath, StatusLabel, DurationSeconds);
			Root->AddMessageLog(FTestLogMessage{ Summary, CompletionStatus == EAutomationState::Fail ? EAutomationEventType::Error : EAutomationEventType::Info });
			return;
		}
	}
}

void FModularTestViewModel::Refresh()
{
	ConfigsByParent = FModularTestConfigRegistry::Get().AllByParent();

	ResetMountingItems();

	if (MountedRefs.IsEmpty())
	{
		RebuildTree({}, {});
		return;
	}

	RegisterMountedUnion(NSLOCTEXT("ModularTestRunnerWindow", "RemountingTestPlugins", "Refreshing mounted test plugins..."));
}

void FModularTestViewModel::MountPlugin(const TSharedPtr<FTestItemBase>& PluginItem)
{
	MountPlugins({ PluginItem });
}

void FModularTestViewModel::MountPlugins(const TArray<TSharedPtr<FTestItemBase>>& PluginItems)
{
	if (IsDispatchBusy())
	{
		return;
	}

	TArray<FPluginItem*> MountablePlugins;
	for (const TSharedPtr<FTestItemBase>& PluginItem : PluginItems)
	{
		if (!PluginItem.IsValid() || PluginItem->GetType() != FTestItemBase::Plugin)
		{
			continue;
		}

		FPluginItem& Plugin = static_cast<FPluginItem&>(*PluginItem);
		if (Plugin.CanMount())
		{
			MountablePlugins.Add(&Plugin);
		}
	}

	if (MountablePlugins.IsEmpty())
	{
		return;
	}

	// Cancelled discoveries never fire OnComplete, so clear any Mounting row a superseding registration wedged.
	ResetMountingItems();

	bool bAllEntryRefsLocal = true;
	for (FPluginItem* Plugin : MountablePlugins)
	{
		Plugin->SetMountState(EPluginMountState::Mounting);
		MountedRefs.AddUnique(Plugin->GetRef());
		bAllEntryRefsLocal &= Plugin->AreAllEntryRefsLocal();
	}

	OnDataChanged.Broadcast();

	FText MountLabel;
	if (MountablePlugins.Num() == 1)
	{
		const FText PluginLabel = FText::FromString(MountablePlugins[0]->GetDisplayName());
		MountLabel = bAllEntryRefsLocal
			? FText::Format(NSLOCTEXT("ModularTestRunnerWindow", "MountingPluginTask", "Mounting test plugins for {0}..."), PluginLabel)
			: FText::Format(NSLOCTEXT("ModularTestRunnerWindow", "ResolvingPluginTask", "Resolving test plugins for {0} (may download)..."), PluginLabel);
	}
	else
	{
		const FText CountLabel = FText::AsNumber(MountablePlugins.Num());
		MountLabel = bAllEntryRefsLocal
			? FText::Format(NSLOCTEXT("ModularTestRunnerWindow", "MountingPluginsTask", "Mounting test plugins for {0} plugins..."), CountLabel)
			: FText::Format(NSLOCTEXT("ModularTestRunnerWindow", "ResolvingPluginsTask", "Resolving test plugins for {0} plugins (may download)..."), CountLabel);
	}

	RegisterMountedUnion(MountLabel);
}

void FModularTestViewModel::MountAll()
{
	MountPlugins(RootItems);
}

bool FModularTestViewModel::IsMountInFlight() const
{
	return FModularTestRunner::IsDiscovering();
}

bool FModularTestViewModel::IsDispatchBusy() const
{
	if (Running || FModularTestRunner::IsRunning() || FModularTestRunner::IsDiscovering())
	{
		return true;
	}

	if (FAutomationTestFramework::Get().GetCurrentTest() != nullptr)
	{
		return true;
	}

	IAutomationControllerModule* ControllerModule = FModuleManager::GetModulePtr<IAutomationControllerModule>("AutomationController");
	if (ControllerModule == nullptr)
	{
		return false;
	}

	IAutomationControllerManagerPtr Controller = ControllerModule->GetAutomationController();
	return Controller.IsValid() && Controller->GetTestState() == EAutomationControllerModuleState::Running;
}

void FModularTestViewModel::RegisterMountedUnion(const FText& SlowTaskLabel)
{
	// The local resolver completes synchronously, blocking the game thread before the row's Mounting state can paint;
	// the undelayed dialog is created and painted up front because no progress ticks happen during the block.
	FScopedSlowTask SlowTask(1.0f, SlowTaskLabel);
	SlowTask.MakeDialog();
	SlowTask.EnterProgressFrame(1.0f);

	FModularTestRunParams Params;
	Params.PluginNames = MountedRefs;

	FModularTestRunner::RegisterWithAutomation(MoveTemp(Params),
		[WeakThis = AsWeak()](TArray<FString> RegisteredParents)
		{
			TSharedPtr<FModularTestViewModel> Self = WeakThis.Pin();
			if (!Self)
			{
				return;
			}

			const TMap<FString, FString> CompanionSkipReasons = UE::MTF::GetCompanionSkipReasons();
			Self->RebuildTree(RegisteredParents, CompanionSkipReasons);
		});
}

void FModularTestViewModel::ResetMountingItems()
{
	for (const TSharedPtr<FTestItemBase>& Root : RootItems)
	{
		if (!Root.IsValid() || Root->GetType() != FTestItemBase::Plugin)
		{
			continue;
		}

		FPluginItem& Plugin = static_cast<FPluginItem&>(*Root);
		if (Plugin.GetMountState() == EPluginMountState::Mounting)
		{
			Plugin.ResetMountStateToPrior();
		}
	}
}

void FModularTestViewModel::RebuildTree(const TArray<FString>& RegisteredParents, const TMap<FString, FString>& CompanionSkipReasons)
{
	ModularTestViewModel::Private::FPreserveStateVisitor Preserved;
	Preserved.VisitRecursive(RootItems);

	TestItems.Reset();
	RootItems.Reset();

	TSet<FModularTestUnresolvedPluginRef> MountedRefSet;
	for (const FModularTestUnresolvedPluginRef& MountedRef : MountedRefs)
	{
		MountedRefSet.Add(MountedRef);
	}

	TSet<FString> RegisteredParentSet;
	for (const FString& RegisteredParent : RegisteredParents)
	{
		RegisteredParentSet.Add(RegisteredParent);
	}

	// BuildBuckets treats an empty filter as include-all, which is wrong for the nothing-mounted path.
	TArray<FModularTestBucket> Buckets;
	if (!RegisteredParents.IsEmpty())
	{
		Buckets = FModularTestScheduler::BuildBuckets(RegisteredParents);
	}

	const TMap<UE::Core::FVersePath, FString> VersePathToName = ModularTestViewModel::Private::BuildVersePathToPluginNameMap();
	const FString GlobalTagFilter = ModularTestViewModel::Private::ReadGlobalTagFilter();
	TMap<FString, TSet<FString>> TagPatternCache;
	TMap<FString, TSharedPtr<FTestItemBase>> PluginItems;

	for (const FModularTestBucket& Bucket : Buckets)
	{
		const FString PluginName = Bucket.PluginName;

		// Mirror the registration gates: a bucket the runner would skip must not appear as runnable rows.
		// Forward ref resolution equals the runner's reverse name-cache lookup only for locally resolvable refs.
		const FModularTestConfig* OwnerConfig = ConfigsByParent.Find(PluginName);
		const FModularTestConfigEntry* MatchingEntry = nullptr;
		if (OwnerConfig)
		{
			for (const FModularTestConfigEntry& Entry : OwnerConfig->Entries)
			{
				if (ModularTestViewModel::Private::ResolveRefToLocalPluginName(Entry.TestPlugin, VersePathToName) == Bucket.TestCompanion)
				{
					MatchingEntry = &Entry;
					break;
				}
			}

			if (!MatchingEntry)
			{
				continue;
			}
		}

		const TStrongObjectPtr<UModularTestSuite> Suite = Bucket.Suite;
		if (!Suite)
		{
			continue;
		}

		if (MatchingEntry && !FModularTestRunner::DoesEntryAllowSuite(*MatchingEntry, Suite->GetClass()->GetName()))
		{
			continue;
		}

		const FString EffectiveTagFilter = FModularTestRunner::ComposeTagFilterForTest(GlobalTagFilter, MatchingEntry ? MatchingEntry->TagFilter : FString());
		const TSet<FString>* TagAllowedPaths = nullptr;
		if (!EffectiveTagFilter.IsEmpty())
		{
			TSet<FString>* CachedPaths = TagPatternCache.Find(EffectiveTagFilter);
			if (!CachedPaths)
			{
				TArray<FString> Matched;
				FAutomationTestFramework::Get().GetTestFullNamesMatchingTagPattern(Matched, EffectiveTagFilter);
				CachedPaths = &TagPatternCache.Add(EffectiveTagFilter, TSet<FString>(Matched));
			}

			TagAllowedPaths = CachedPaths;
		}

		const FString SuiteDisplayName = Suite->GetDisplayName().ToString();

		TArray<TPair<TSharedPtr<FTestCaseItem>, TArray<FString>>> PassingTests;
		for (const TStrongObjectPtr<UModularTest>& Test : Bucket.Tests)
		{
			if (!Test)
			{
				continue;
			}

			TArray<FString> RegisteredPaths;
			if (UModularSpec* Spec = Cast<UModularSpec>(Test.Get()))
			{
				TArray<FString> SpecInnerPaths;
				Spec->EnumerateTestPaths(SpecInnerPaths);

				for (const FString& InnerPath : SpecInnerPaths)
				{
					FString FullPath = FString::Printf(TEXT("ModularTest.%ls.%ls.%ls.%ls"), *PluginName, *SuiteDisplayName, *Spec->GetClass()->GetName(), *InnerPath);
					if (!TagAllowedPaths || TagAllowedPaths->Contains(FullPath))
					{
						RegisteredPaths.Add(MoveTemp(FullPath));
					}
				}
			}
			else
			{
				FString FullPath = FString::Printf(TEXT("ModularTest.%ls.%ls.%ls"), *PluginName, *SuiteDisplayName, *Test->GetDisplayName().ToString());
				if (!TagAllowedPaths || TagAllowedPaths->Contains(FullPath))
				{
					RegisteredPaths.Add(MoveTemp(FullPath));
				}
			}

			if (RegisteredPaths.IsEmpty())
			{
				continue;
			}

			TSharedPtr<FTestCaseItem> TestItem = MakeShared<FTestCaseItem>(PluginName, Suite.Get(), Test.Get());
			TestItem->SetRunPathCount(RegisteredPaths.Num());
			PassingTests.Emplace(MoveTemp(TestItem), MoveTemp(RegisteredPaths));
		}

		if (PassingTests.IsEmpty())
		{
			continue;
		}

		TSharedPtr<FTestItemBase> PluginItem = PluginItems.FindRef(PluginName);
		if (!PluginItem.IsValid())
		{
			PluginItem = MakeShared<FPluginItem>(PluginName, EPluginMountState::Mounted, FModularTestUnresolvedPluginRef(PluginName), true);
			PluginItems.Add(PluginName, PluginItem.ToSharedRef());
		}

		TSharedPtr<FSuiteItem> SuiteItem = MakeShared<FSuiteItem>(PluginName, Suite.Get());
		PluginItem->AddChild(SuiteItem);

		if (const ModularTestViewModel::Private::FPreservedTestState* PriorSuite = Preserved.SuiteStates.Find(SuiteItem->GetPathKey()))
		{
			SuiteItem->SetStatus(PriorSuite->Status);
			for (const TSharedRef<FTestLogMessage>& Message : PriorSuite->LogMessages)
			{
				SuiteItem->AddMessageLog(*Message);
			}
		}

		// Suite setup/teardown results arrive on executor-synthesized paths with no test item of their own; the
		// executor registers lifecycle first-wins when suite display names collide, so routing must too.
		const FString SetupKey = ModularTestViewModel::Private::MakeBroadcastKey(FString::Printf(TEXT("ModularTest.%ls.%ls.SuiteSetup"), *PluginName, *SuiteDisplayName));
		if (!TestItems.Contains(SetupKey))
		{
			TestItems.Add(SetupKey, SuiteItem);
			TestItems.Add(ModularTestViewModel::Private::MakeBroadcastKey(FString::Printf(TEXT("ModularTest.%ls.%ls.SuiteTeardown"), *PluginName, *SuiteDisplayName)), SuiteItem);
		}

		for (TPair<TSharedPtr<FTestCaseItem>, TArray<FString>>& PassingTest : PassingTests)
		{
			const TSharedPtr<FTestCaseItem>& TestItem = PassingTest.Key;
			SuiteItem->AddChild(TestItem);

			for (const FString& RegisteredPath : PassingTest.Value)
			{
				TestItems.Add(ModularTestViewModel::Private::MakeBroadcastKey(RegisteredPath), TestItem);
			}

			if (const ModularTestViewModel::Private::FPreservedTestState* Prior = Preserved.States.Find(TestItem->GetPathKey()))
			{
				TestItem->SetChecked(Prior->bChecked);
				TestItem->SetStatus(Prior->Status);
				for (const TSharedRef<FTestLogMessage>& Message : Prior->LogMessages)
				{
					TestItem->AddMessageLog(*Message);
				}
			}
		}
	}

	for (const FString& RegisteredParent : RegisteredParents)
	{
		if (const TSharedPtr<FTestItemBase>* Found = PluginItems.Find(RegisteredParent))
		{
			RootItems.Add(*Found);
		}
		else
		{
			RootItems.Add(MakeShared<FPluginItem>(RegisteredParent, EPluginMountState::Mounted, FModularTestUnresolvedPluginRef(RegisteredParent), true));
		}
	}

	for (const TPair<FString, FModularTestConfig>& Pair : ConfigsByParent)
	{
		if (RegisteredParentSet.Contains(Pair.Key))
		{
			continue;
		}

		const FModularTestUnresolvedPluginRef ParentRef(Pair.Key);
		const bool bAllEntryRefsLocal = ModularTestViewModel::Private::AreAllEntryRefsLocal(Pair.Value, VersePathToName);

		EPluginMountState State = EPluginMountState::Unmounted;
		if (MountedRefSet.Contains(ParentRef))
		{
			// The runner reports the whole union empty when zero tests exist anywhere, so list-absence
			// alone cannot distinguish "mounted, no tests" from a real failure; the companions say which.
			State = ModularTestViewModel::Private::HasAnyMountedCompanion(Pair.Value, VersePathToName) ? EPluginMountState::Mounted : EPluginMountState::MountFailed;
		}

		TSharedPtr<FPluginItem> ParentItem = MakeShared<FPluginItem>(Pair.Key, State, ParentRef, bAllEntryRefsLocal);
		ParentItem->SetCompanionEntries(ModularTestViewModel::Private::MakeCompanionEntryStrings(Pair.Value));
		RootItems.Add(ParentItem);
	}

	for (const TSharedPtr<FTestItemBase>& Root : RootItems)
	{
		if (!Root.IsValid() || Root->GetType() != FTestItemBase::Plugin)
		{
			continue;
		}

		FPluginItem& Plugin = static_cast<FPluginItem&>(*Root);
		if (!MountedRefSet.Contains(Plugin.GetRef()))
		{
			continue;
		}

		if (Plugin.GetMountState() == EPluginMountState::Mounted)
		{
			if (const TArray<TSharedRef<FTestLogMessage>>* PriorLogs = Preserved.PluginLogs.Find(Plugin.GetPathKey()))
			{
				for (const TSharedRef<FTestLogMessage>& Message : *PriorLogs)
				{
					Plugin.AddMessageLog(*Message);
				}
			}
		}

		if (const FModularTestConfig* Config = ConfigsByParent.Find(Plugin.GetPluginName()))
		{
			for (const FModularTestConfigEntry& Entry : Config->Entries)
			{
				if (const FString* Reason = CompanionSkipReasons.Find(Entry.TestPlugin.ToString()))
				{
					Plugin.AddMessageLog(FTestLogMessage{ FString::Printf(TEXT("Companion '%s' skipped: %s."), *Entry.TestPlugin.ToString(), **Reason), EAutomationEventType::Warning });
				}
			}
		}

		if (Plugin.GetMountState() == EPluginMountState::MountFailed && Plugin.GetMessageLogs().IsEmpty())
		{
			Plugin.AddMessageLog(FTestLogMessage{ TEXT("No resolver could load this plugin's test companions."), EAutomationEventType::Error });
		}
	}

	RootItems.Sort([](const TSharedPtr<FTestItemBase>& Left, const TSharedPtr<FTestItemBase>& Right)
	{
		return Left->GetDisplayName().Compare(Right->GetDisplayName(), ESearchCase::IgnoreCase) < 0;
	});

	OnDataChanged.Broadcast();
}

int FModularTestViewModel::GetCheckedTestItemsCount() const
{
	int32 TotalRunPaths = 0;
	TSet<FString> CountedLifecycleKeys;

	for (const TSharedPtr<FTestItemBase>& Root : RootItems)
	{
		if (!Root.IsValid())
		{
			continue;
		}

		for (const TSharedPtr<FTestItemBase>& SuiteItem : Root->GetChildren())
		{
			if (!SuiteItem.IsValid())
			{
				continue;
			}

			int32 CheckedInSuite = 0;
			for (const TSharedPtr<FTestItemBase>& TestItem : SuiteItem->GetChildren())
			{
				if (TestItem.IsValid() && TestItem->GetType() == FTestItemBase::Test && TestItem->IsChecked())
				{
					CheckedInSuite += static_cast<const FTestCaseItem&>(*TestItem).GetRunPathCount();
				}
			}

			// The executor dispatches SuiteSetup and SuiteTeardown once per suite display name with a checked test,
			// no matter which of the colliding suites ends up carrying them.
			if (CheckedInSuite > 0)
			{
				bool bLifecycleAlreadyCounted = false;
				CountedLifecycleKeys.Add(ModularTestViewModel::Private::MakeBroadcastKey(SuiteItem->GetPluginName() + TEXT(".") + SuiteItem->GetDisplayName()), &bLifecycleAlreadyCounted);

				TotalRunPaths += CheckedInSuite + (bLifecycleAlreadyCounted ? 0 : 2);
			}
		}
	}

	return TotalRunPaths;
}

TSharedPtr<FTestItemBase> FModularTestViewModel::GetTestByFullName(const FString& TestFullName) const
{
	if (const TSharedPtr<FTestItemBase> Test = TestItems.FindRef(TestFullName))
	{
		return Test;
	}
	return nullptr;
}

bool FModularTestViewModel::IsRunning() const
{
	return Running;
}

void FModularTestViewModel::CancelTests()
{
	FModularTestRunner::CancelTests();
}

bool FModularTestViewModel::CanRun() const
{
	if (IsRunning() || FModularTestRunner::IsDiscovering())
	{
		return false;
	}

	for (const TSharedPtr<FTestItemBase>& Root : RootItems)
	{
		if (Root->GetCheckState() != ECheckBoxState::Unchecked) { return true; }
	}
	return false;
}

void FModularTestViewModel::ClearResults()
{
	for (const TSharedPtr<FTestItemBase>& Item : RootItems)
	{
		Item->ClearResults();
	}
	OnDataChanged.Broadcast();
}

UObject* FModularTestViewModel::GetDetailsObject(const TSharedPtr<FTestItemBase>& Item) const
{
	if (Item)
	{
		Item->Accept(ItemDetailsVisitor.Get());
		return ItemDetailsVisitor->DetailsObject.Get();
	}
	return nullptr;
}

void FModularTestViewModel::RunCheckedTests()
{
	if (!CanRun())
	{
		return;
	}

	ResetMountingItems();

	ModularTestViewModel::Private::FCheckedTestsCollector Visitor;
	Visitor.VisitRecursive(RootItems);

	TArray<FModularTestUnresolvedPluginRef> CheckedPlugins;
	Algo::Transform(Visitor.CheckedPluginNames, CheckedPlugins, [](const FString& PluginName) { return FModularTestUnresolvedPluginRef(PluginName); });

	if (CheckedPlugins.Num() == 0)
	{
		return;
	}

	const TArray<TSharedPtr<FTestItemBase>>& CheckedTests = Visitor.CheckedTests;
	for (const TSharedPtr<FTestItemBase>& TestItem : CheckedTests)
	{
		TestItem->SetStatus(EAutomationState::NotRun);
		TestItem->ClearMessageLog();
	}

	for (const TSharedPtr<FTestItemBase>& Root : RootItems)
	{
		if (!Root.IsValid() || !Visitor.CheckedPluginNames.Contains(Root->GetPluginName()))
		{
			continue;
		}

		Root->ClearMessageLog();

		// Lifecycle failure state is fail-sticky; suites about to re-run must start clean or the new result is refused.
		for (const TSharedPtr<FTestItemBase>& SuiteItem : Root->GetChildren())
		{
			if (!SuiteItem.IsValid() || SuiteItem->GetType() != FTestItemBase::Suite)
			{
				continue;
			}

			bool bHasCheckedChild = false;
			for (const TSharedPtr<FTestItemBase>& TestItem : SuiteItem->GetChildren())
			{
				if (TestItem.IsValid() && TestItem->IsChecked())
				{
					bHasCheckedChild = true;
					break;
				}
			}

			if (bHasCheckedChild)
			{
				static_cast<FSuiteItem&>(*SuiteItem).ResetLifecycleStatus();
				SuiteItem->ClearMessageLog();
			}
		}
	}

	RunTotal = 0;
	RunPassed = 0;
	RunFailed = 0;
	RunSkipped = 0;
	RunPluginNames.Reset();

	OnRunStateChanged.Broadcast();

	// Filtering by the items' exact registered paths keeps the dispatch identical to the Run button's count.
	TSet<FString> CheckedRunPaths;
	for (const TPair<FString, TSharedPtr<FTestItemBase>>& PathPair : TestItems)
	{
		if (PathPair.Value.IsValid() && PathPair.Value->GetType() == FTestItemBase::Test && PathPair.Value->IsChecked())
		{
			CheckedRunPaths.Add(PathPair.Key);
		}
	}

	FModularTestRunParams Params;
	Params.PluginNames = CheckedPlugins;
	Params.TestFilter  = MakeUnique<FModularTestFilter>(FModularTestFilter::FPredicate::CreateLambda(
	[CheckedRunPaths = MoveTemp(CheckedRunPaths)](const FModularTestFilterCandidate& Candidate)
	{
		return CheckedRunPaths.Contains(ModularTestViewModel::Private::MakeBroadcastKey(FString(Candidate.FullPath)));
	}));

	Running = true;
	IsBeforeAllTestsCalled = false;
	FModularTestRunner::RunTests(MoveTemp(Params));
}

#endif // WITH_MODULAR_TEST_RUNNER