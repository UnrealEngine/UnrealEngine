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
	TestItems.Reset();
	RootItems.Reset();
	OnDataChanged.Broadcast(); // Clear UI while discovery is in progress

	FModularTestRunParams Params;
	Params.bRunAll = true;
	FModularTestRunner::RegisterWithAutomation(MoveTemp(Params),
		[WeakThis = AsWeak()](TArray<FString> PluginNames)
		{
			TSharedPtr<FModularTestViewModel> Self = WeakThis.Pin();
			if (!Self)
			{
				return;
			}

			const TArray<FModularTestBucket> Buckets = FModularTestScheduler::BuildBuckets(PluginNames);
			TMap<FString, TSharedPtr<FTestItemBase>> PluginItems;

			for (const FModularTestBucket& Bucket : Buckets)
			{
				const FString PluginName = Bucket.PluginName;
				TSharedPtr<FTestItemBase> PluginItem = PluginItems.FindRef(PluginName);
				if (!PluginItem.IsValid())
				{
					PluginItem = MakeShared<FPluginItem>(PluginName);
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
							Self->TestItems.Add(FullName, TestItem);
							SuiteItem->AddChild(TestItem);
						}
					}
				}
			}

			for (const FString& PluginName : PluginNames)
			{
				if (const TSharedPtr<FTestItemBase>* Found = PluginItems.Find(PluginName))
				{
					Self->RootItems.Add(*Found);
				}
			}

			Self->OnDataChanged.Broadcast();
		});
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
	if (IsRunning())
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