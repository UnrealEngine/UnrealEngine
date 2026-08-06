// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_MODULAR_TEST_RUNNER

#include "E2E/MTFEnv.h"
#include "Widgets/SCompoundWidget.h"

class FModularTestViewModel;
class SButton;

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

	TSharedPtr<SWidget> GetInitialFocusWidget() const;

private:
	// The editor-context test companion drives these handlers directly, without Slate input simulation.
	friend class FModularTestRunConfigDialogTestAccessor;

	struct FRunConfigCounts
	{
		int32 Checked = 0;
		int32 WillRun = 0;
		int32 SkippedSuites = 0;
		int32 SkippedTests = 0;
		bool bAnyBackendConcept = false;
	};

	// Every count on the popup comes from this one walk.
	FRunConfigCounts ComputeRunConfigCounts(TArray<FText>* OutSkippedSuiteLines = nullptr) const;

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
	MODULARTESTRUNNERUI_API bool IsRunEnabled() const;
	MODULARTESTRUNNERUI_API FText GetRunButtonText() const;
	MODULARTESTRUNNERUI_API FText GetRunButtonToolTip() const;
	MODULARTESTRUNNERUI_API FReply OnClickRun();
	MODULARTESTRUNNERUI_API FReply OnClickCancel();

	TSharedRef<SWidget> BuildBackendControl();
	TSharedRef<SWidget> BuildRunCountControl();

	TSharedPtr<FModularTestViewModel> ViewModel;
	TSharedPtr<SButton> RunButton;

	FOnRunRequested OnRunRequested;
	FOnCancelRequested OnCancelRequested;
};

#endif // WITH_MODULAR_TEST_RUNNER
