// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestViewModel.h"

#if WITH_MODULAR_TEST_RUNNER
#include "ModularTestRunner.h"
#include "ModularTestScheduler.h"
#include "ModularTest.h"
#include "ModularTestExecutor.h"
#include "ModularTestSuite.h"
#include "TestItemDetails.h"
#include "TestItems.h"

#include "Containers/VersePath.h"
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

	FString GetTestFullName(const UModularTest* InTest)
	{
		return FString::Format(TEXT("ModularTest.{0}.{1}.{2}"),
			{ InTest->GetPluginName(), InTest->GetTestSuite()->GetName(), InTest->GetDisplayName().ToString() });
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
		Test->SetStatus(OutInfo.bSuccessful ? EAutomationState::Success : EAutomationState::Fail);

		const FText Message = FText::Format(NSLOCTEXT("ModularTestRunnerWindow", "CompletionMessage", "Completed in {0} seconds."), {OutInfo.Duration });
		Test->AddMessageLog(FTestLogMessage{ Message.ToString(), EAutomationEventType::Info });
		for (const FAutomationExecutionEntry& Entry : OutInfo.GetEntries())
		{
			Test->AddMessageLog(FTestLogMessage{ Entry.Event.Message, Entry.Event.Type });
		}
		OnDataChanged.Broadcast();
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

	TMap<FString, TSharedPtr<FTestItemBase>> PluginItems;

	for (const FModularTestBucket& Bucket : Buckets)
	{
		const FString PluginName = Bucket.PluginName;

		TSharedPtr<FTestItemBase> PluginItem = PluginItems.FindRef(PluginName);
		if (!PluginItem.IsValid())
		{
			PluginItem = MakeShared<FPluginItem>(PluginName, EPluginMountState::Mounted, FModularTestUnresolvedPluginRef(PluginName), true);
			PluginItems.Add(PluginName, PluginItem.ToSharedRef());
		}

		if (const TStrongObjectPtr<UModularTestSuite> Suite = Bucket.Suite)
		{
			TSharedPtr<FTestItemBase> SuiteItem = MakeShared<FSuiteItem>(PluginName, Suite.Get());
			PluginItem->AddChild(SuiteItem);

			for (const TStrongObjectPtr<UModularTest>& Test : Bucket.Tests)
			{
				if (Test)
				{
					const FString FullName = ModularTestViewModel::Private::GetTestFullName(Test.Get());
					const TSharedPtr<FTestItemBase> TestItem = MakeShared<FTestCaseItem>(PluginName, Suite.Get(), Test.Get());
					TestItems.Add(FullName, TestItem);
					SuiteItem->AddChild(TestItem);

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

	const TMap<UE::Core::FVersePath, FString> VersePathToName = ModularTestViewModel::Private::BuildVersePathToPluginNameMap();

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
	ModularTestViewModel::Private::FCheckedTestsCollector Visitor;
	Visitor.VisitRecursive(RootItems);
	return Visitor.CheckedTests.Num();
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
	OnRunStateChanged.Broadcast();

	FModularTestRunParams Params;
	Params.PluginNames = CheckedPlugins;
	Params.TestFilter  = MakeUnique<FModularTestFilter>(FModularTestFilter::FPredicate::CreateLambda(
	[Tests = CheckedTests](const FModularTestFilterCandidate& Candidate)
	{
		const UModularTest* Test = Candidate.Test;

		return Tests.FindByPredicate([Tests, Test](const TSharedPtr<FTestItemBase>& TestItem)
		{
			return TestItem->GetPluginName() == Test->GetPluginName() && TestItem->GetDisplayName() == Test->GetDisplayName().ToString();
		}) != nullptr;
	}));

	Running = true;
	IsBeforeAllTestsCalled = false;
	FModularTestRunner::RunTests(MoveTemp(Params));
}

#endif // WITH_MODULAR_TEST_RUNNER