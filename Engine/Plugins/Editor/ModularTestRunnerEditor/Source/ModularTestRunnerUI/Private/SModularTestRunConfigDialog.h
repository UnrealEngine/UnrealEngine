// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_MODULAR_TEST_RUNNER

#include "E2E/MTFEnv.h"
#include "ModularTestRunnerUICore.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SHeaderRow.h"

class FModularTestViewModel;
class ITableRow;
class STableViewBase;
template <typename ItemType> class SListView;

// The env-recycle override is genuinely three-valued: leave it to each suite, force on, or force off.
enum class EMTFEnvRecycleChoice : uint8
{
	SuiteDefault,
	ForceOn,
	ForceOff
};

class SModularTestRunConfigDialog : public SCompoundWidget
{
public:
	DECLARE_DELEGATE(FOnRunRequested);
	DECLARE_DELEGATE(FOnCancelRequested);

	SLATE_BEGIN_ARGS(SModularTestRunConfigDialog) {}
		SLATE_ARGUMENT(TSharedPtr<FModularTestViewModel>, ViewModel)
		SLATE_EVENT(FOnRunRequested, OnRunRequested)
		SLATE_EVENT(FOnCancelRequested, OnCancelRequested)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	// Escape and Enter are handled here rather than per control, so the popup answers them wherever focus sits.
	virtual bool SupportsKeyboardFocus() const override { return true; }
	MODULARTESTRUNNERUI_API virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

private:
	// The editor-context test companion drives these handlers directly, without Slate input simulation.
	friend class FModularTestRunConfigDialogTestAccessor;

	// Every count on the popup comes from the viewmodel's fold, the same one the window's checked count reads.
	ModularTestRunnerUICore::FRunConfigCounts ComputeRunConfigCounts(TArray<ModularTestRunnerUICore::FRunConfigSuiteRow>* OutSuiteRows = nullptr) const;

	TSharedRef<SWidget> BuildSuiteBreakdown();
	EActiveTimerReturnType RefreshSuiteRowsTick(double InCurrentTime, float InDeltaTime);
	MODULARTESTRUNNERUI_API void RefreshSuiteRows();
	void SortSuiteRows();
	MODULARTESTRUNNERUI_API void OnSuiteRowsSortChanged(EColumnSortPriority::Type SortPriority, const FName& ColumnId, EColumnSortMode::Type NewSortMode);
	MODULARTESTRUNNERUI_API EColumnSortMode::Type GetSuiteRowsSortMode(FName ColumnId) const;

	MODULARTESTRUNNERUI_API FText GetCheckedTestsSummary() const;
	MODULARTESTRUNNERUI_API FText GetCheckedTestsSummaryToolTip() const;
	EMTFBackend GetBackend() const;
	void OnBackendChanged(EMTFBackend NewBackend);
	MODULARTESTRUNNERUI_API int32 GetRunCount() const;
	MODULARTESTRUNNERUI_API void OnRunCountChanged(int32 NewRunCount);
	MODULARTESTRUNNERUI_API void OnRunCountCommitted(int32 NewRunCount, ETextCommit::Type CommitType);
	TOptional<FText> GetTransientConfigDisabledReason() const;
	TOptional<FText> GetBackendControlDisabledReason() const;
	TOptional<FText> GetRunCountDisabledReason() const;
	bool IsBackendControlEnabled() const;
	bool IsRunCountControlEnabled() const;
	FText GetBackendControlToolTip() const;
	FText GetRunCountControlToolTip() const;

	MODULARTESTRUNNERUI_API ECheckBoxState GetTestDependenciesCheckState() const;
	MODULARTESTRUNNERUI_API void OnTestDependenciesChanged(ECheckBoxState NewState);
	MODULARTESTRUNNERUI_API ECheckBoxState GetSuspendTimeoutsCheckState() const;
	MODULARTESTRUNNERUI_API void OnSuspendTimeoutsChanged(ECheckBoxState NewState);
	MODULARTESTRUNNERUI_API ECheckBoxState GetTimeoutScaleEnabledCheckState() const;
	MODULARTESTRUNNERUI_API void OnTimeoutScaleEnabledChanged(ECheckBoxState NewState);
	MODULARTESTRUNNERUI_API double GetTimeoutScaleValue() const;
	MODULARTESTRUNNERUI_API void OnTimeoutScaleChanged(double NewScale);
	MODULARTESTRUNNERUI_API void OnTimeoutScaleCommitted(double NewScale, ETextCommit::Type CommitType);
	MODULARTESTRUNNERUI_API EMTFEnvRecycleChoice GetRecycleEnvChoice() const;
	MODULARTESTRUNNERUI_API void OnRecycleEnvChanged(EMTFEnvRecycleChoice NewChoice);
	MODULARTESTRUNNERUI_API bool IsResetAdvancedEnabled() const;
	MODULARTESTRUNNERUI_API FReply OnClickResetAdvanced();
	bool IsAdvancedControlEnabled() const;
	bool IsTimeoutScaleValueEnabled() const;
	FText GetAdvancedControlToolTip(FText EnabledToolTip) const;
	MODULARTESTRUNNERUI_API bool IsRunEnabled() const;
	MODULARTESTRUNNERUI_API FText GetRunButtonText() const;
	MODULARTESTRUNNERUI_API FText GetRunButtonToolTip() const;
	MODULARTESTRUNNERUI_API FReply OnClickRun();
	MODULARTESTRUNNERUI_API FReply OnClickCancel();

	TSharedRef<SWidget> BuildBackendControl();
	TSharedRef<SWidget> BuildRunCountControl();
	TSharedRef<SWidget> BuildAdvancedHeader();
	TSharedRef<SWidget> BuildAdvancedControls();
	TSharedRef<SWidget> BuildTimeoutScaleControl();
	TSharedRef<SWidget> BuildRecycleEnvControl();

	TSharedPtr<FModularTestViewModel> ViewModel;

	// Re-minted from the fold on every timer tick; nothing outside a single tick may hold a row pointer.
	TArray<TSharedPtr<ModularTestRunnerUICore::FRunConfigSuiteRow>> SuiteRows;
	TSharedPtr<SListView<TSharedPtr<ModularTestRunnerUICore::FRunConfigSuiteRow>>> SuiteRowsListView;

	FName SuiteRowsSortColumn;
	EColumnSortMode::Type SuiteRowsSortMode = EColumnSortMode::Descending;

	FOnRunRequested OnRunRequested;
	FOnCancelRequested OnCancelRequested;
};

#endif // WITH_MODULAR_TEST_RUNNER
