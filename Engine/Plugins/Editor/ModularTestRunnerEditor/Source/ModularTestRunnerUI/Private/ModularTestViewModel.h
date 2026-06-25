// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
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

	DECLARE_MULTICAST_DELEGATE(FOnDataChanged);
	FOnDataChanged OnDataChanged;

	DECLARE_MULTICAST_DELEGATE(FOnRunStateChanged);
	FOnRunStateChanged OnRunStateChanged;

private:
	void OnBeforeAllTests();
	void OnAfterAllTests();
	void OnTestStart(FAutomationTestBase* StartedTest) const;
	void OnTestEnd(FAutomationTestBase* CompletedTest) const;
	TSharedPtr<FTestItemBase> GetTestByFullName(const FString& TestFullName) const;

	bool IsBeforeAllTestsCalled = false;
	bool Running = false;
	TArray<TSharedPtr<FTestItemBase>> RootItems;
	TMap<FString, TSharedPtr<FTestItemBase>> TestItems;
	TSharedRef<FItemDetailsVisitor> ItemDetailsVisitor;
};

#endif // WITH_MODULAR_TEST_RUNNER