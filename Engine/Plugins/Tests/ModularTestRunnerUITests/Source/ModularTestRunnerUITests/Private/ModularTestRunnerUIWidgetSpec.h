// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ModularSpec.h"
#include "ModularTest.h"

#if WITH_MODULAR_TEST_RUNNER
#include "Input/Reply.h"
#include "Styling/SlateTypes.h"
#include "SModularTestRunnerWindow.h"
#endif // WITH_MODULAR_TEST_RUNNER

#include "ModularTestRunnerUIWidgetSpec.generated.h"

class FModularTestViewModel;

#if WITH_MODULAR_TEST_RUNNER

// The runner window befriends this class so tests drive its private handlers directly, without Slate input simulation.
class FModularTestRunnerWindowTestAccessor
{
public:
	static FModularTestViewModel* GetViewModel(const SModularTestRunnerWindow& Window);
	static FText OnGetCheckedTestsCount(const SModularTestRunnerWindow& Window);
	static FReply OnClickRunButton(const SModularTestRunnerWindow& Window);
	static ECheckBoxState GetCheckState(const SModularTestRunnerWindow& Window, const FTestItemPtr& Item);
	static FTestItemPtr GetSelectedItem(const SModularTestRunnerWindow& Window);
	static const TArray<FTestItemPtr>& GetFilteredRootItems(const SModularTestRunnerWindow& Window);
	static const TArray<TSharedRef<FTestLogMessage>>& GetMessageLogs(const SModularTestRunnerWindow& Window);
	static UObject* GetSelectedDetailsObject(const SModularTestRunnerWindow& Window);
	static bool DoesItemPassFilter(const SModularTestRunnerWindow& Window, const FTestItemPtr& Item);

	static void SetCheckStateForAllItems(SModularTestRunnerWindow& Window, bool bCheckAllItems);
	static void OnItemDoubleClicked(SModularTestRunnerWindow& Window, const FTestItemPtr& Item);
	static void OnSelectionChanged(SModularTestRunnerWindow& Window, const FTestItemPtr& Item);
	static void OnFilterTextChanged(SModularTestRunnerWindow& Window, const FText& FilterText);

	static TSharedRef<ITableRow> GenerateItemRow(SModularTestRunnerWindow& Window, const FTestItemPtr& Item);
	static void SetTreeSelection(SModularTestRunnerWindow& Window, const FTestItemPtr& Item);
	static TSharedPtr<SWidget> OnContextMenuOpening(const SModularTestRunnerWindow& Window);

	// The window destructor cancels the runner via its viewmodel; detach it at teardown so tests do not cancel their own live run.
	static void ReleaseViewModel(SModularTestRunnerWindow& Window);
};

#endif // WITH_MODULAR_TEST_RUNNER

UCLASS()
class UModularTestRunnerUIWidgetSpec : public UModularSpec
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<UModularTestSuite> GetTestSuite_Implementation() const override;
	virtual void Define() override;
};

// Abstract keeps this fixture out of test discovery; the spec reads it only as a CDO for a run-by-default display name distinct from the smoke test.
UCLASS(Abstract)
class UModularTestRunnerUIFilterLeafTest : public UModularTest
{
	GENERATED_BODY()
};
