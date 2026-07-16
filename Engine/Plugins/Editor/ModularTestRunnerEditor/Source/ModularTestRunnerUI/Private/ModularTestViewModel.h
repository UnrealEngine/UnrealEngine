// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutomationState.h"
#include "CoreMinimal.h"
#include "ModularTestConfig.h"
#include "Widgets/Input/SCheckBox.h"

#if WITH_MODULAR_TEST_RUNNER

class UModularTestSuite;
class UModularTest;
class FTestItemBase;
struct FItemDetailsVisitor;

struct FTestLogMessage
{
	FString Text;
	EAutomationEventType Type = EAutomationEventType::Info;
};

class FModularTestViewModel : public TSharedFromThis<FModularTestViewModel>
{
public:
	FModularTestViewModel();
	~FModularTestViewModel();

	void Initialize();
	void Refresh();
	const TArray<TSharedPtr<FTestItemBase>>& GetRootItems() const { return RootItems; }
	int GetCheckedTestItemsCount() const;
	UObject* GetDetailsObject(const TSharedPtr<FTestItemBase>& Item) const;

	void RunCheckedTests();
	bool IsRunning() const;
	void CancelTests();
	bool CanRun() const;
	void ClearResults();

	void MountPlugin(const TSharedPtr<FTestItemBase>& PluginItem);
	void MountPlugins(const TArray<TSharedPtr<FTestItemBase>>& PluginItems);
	void MountAll();
	bool IsMountInFlight() const;
	bool IsDispatchBusy() const;

	DECLARE_MULTICAST_DELEGATE(FOnDataChanged);
	FOnDataChanged OnDataChanged;

	DECLARE_MULTICAST_DELEGATE(FOnRunStateChanged);
	FOnRunStateChanged OnRunStateChanged;

private:
	void OnBeforeAllTests();
	void OnAfterAllTests();
	void OnTestStart(FAutomationTestBase* StartedTest) const;
	void OnTestEnd(FAutomationTestBase* CompletedTest) const;
	void AppendRunSummaryLine(const FTestItemBase& Test, const FString& TestFullName, EAutomationState CompletionStatus, double DurationSeconds) const;
	TSharedPtr<FTestItemBase> GetTestByFullName(const FString& TestFullName) const;

	void RegisterMountedUnion(const FText& SlowTaskLabel);
	void RebuildTree(const TArray<FString>& RegisteredParents, const TMap<FString, FString>& CompanionSkipReasons);
	void ResetMountingItems();

	bool IsBeforeAllTestsCalled = false;
	bool Running = false;
	mutable int32 RunTotal = 0;
	mutable int32 RunPassed = 0;
	mutable int32 RunFailed = 0;
	mutable int32 RunSkipped = 0;
	mutable TSet<FString> RunPluginNames;
	TArray<TSharedPtr<FTestItemBase>> RootItems;
	TMap<FString, TSharedPtr<FTestItemBase>> TestItems;
	TSharedRef<FItemDetailsVisitor> ItemDetailsVisitor;

	TArray<FModularTestUnresolvedPluginRef> MountedRefs;
	TMap<FString, FModularTestConfig> ConfigsByParent;
};

#endif // WITH_MODULAR_TEST_RUNNER