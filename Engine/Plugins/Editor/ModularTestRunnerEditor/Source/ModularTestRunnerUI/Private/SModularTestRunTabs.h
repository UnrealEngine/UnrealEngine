// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_MODULAR_TEST_RUNNER

#include "E2E/MTFEnv.h"
#include "Widgets/SCompoundWidget.h"

class SHorizontalBox;
class SWidgetSwitcher;
struct FModularTestLiveStatus;

struct FModularTestRunTabConfig
{
	int32 CheckedTestCount = 0;
	int32 RunCount = 1;
	EMTFBackend Backend = EMTFBackend::InProcess;
	FDateTime StartedAt;
};

class SModularTestRunTabs : public SCompoundWidget
{
public:
	DECLARE_DELEGATE(FOnStopRunRequested);

	SLATE_BEGIN_ARGS(SModularTestRunTabs) {}
		SLATE_NAMED_SLOT(FArguments, TestsContent)
		SLATE_EVENT(FOnStopRunRequested, OnStopRunRequested)
	SLATE_END_ARGS()

	MODULARTESTRUNNERUI_API void Construct(const FArguments& InArgs);

	MODULARTESTRUNNERUI_API void AddRunTab(const FModularTestRunTabConfig& Config);
	MODULARTESTRUNNERUI_API void UpdateLiveProgress(const FModularTestLiveStatus& Snapshot);
	MODULARTESTRUNNERUI_API void FreezeLiveTab();
	bool HasLiveTabSeenRun() const;

private:
	// The test companion drives the tab handlers directly and reads entry state, without Slate input simulation.
	friend class FModularTestRunTabsTestAccessor;

	// No back-pointer to the panel widget: the panel's attribute payloads hold the entry strongly, so an owning pointer here would close a reference cycle.
	struct FRunTabEntry
	{
		FModularTestRunTabConfig Config;
		FString Label;
		FText HeaderText;
		int32 CompletedTests = 0;
		int32 TotalTests = 0;
		FString PhaseDisplayName;
		double LiveStartSeconds = 0.0;
		double FrozenElapsedSeconds = 0.0;
		bool bIsLive = true;
		bool bHasSeenRunningSnapshot = false;
	};

	using FRunTabEntryRef = TSharedRef<FRunTabEntry>;

	TSharedRef<SWidget> BuildRunTabPanel(const FRunTabEntryRef& Entry);
	void RebuildTabStrip();
	TSharedPtr<FRunTabEntry> FindLiveEntry() const;

	void SelectTestsTab();
	void SelectRunTab(const FRunTabEntryRef& Entry);
	MODULARTESTRUNNERUI_API bool CanCloseRunTab(FRunTabEntryRef Entry) const;
	void CloseRunTab(FRunTabEntryRef Entry);

	MODULARTESTRUNNERUI_API EVisibility GetTabStripVisibility() const;
	ECheckBoxState GetTestsTabCheckState() const;
	MODULARTESTRUNNERUI_API void OnTestsTabSelected(ECheckBoxState NewState);
	ECheckBoxState GetRunTabCheckState(FRunTabEntryRef Entry) const;
	MODULARTESTRUNNERUI_API void OnRunTabSelected(ECheckBoxState NewState, FRunTabEntryRef Entry);
	MODULARTESTRUNNERUI_API FReply OnCloseTabClicked(FRunTabEntryRef Entry);
	MODULARTESTRUNNERUI_API FText GetRunTabProgressText(FRunTabEntryRef Entry) const;
	FText GetRunTabElapsedText(FRunTabEntryRef Entry) const;
	MODULARTESTRUNNERUI_API EVisibility GetStopButtonVisibility(FRunTabEntryRef Entry) const;
	MODULARTESTRUNNERUI_API FReply OnStopClicked();

	TSharedPtr<SHorizontalBox> TabStrip;
	TSharedPtr<SWidgetSwitcher> ContentSwitcher;
	TArray<FRunTabEntryRef> RunTabEntries;
	int32 NextRunOrdinal = 1;
	FOnStopRunRequested OnStopRunRequested;
};

#endif // WITH_MODULAR_TEST_RUNNER
