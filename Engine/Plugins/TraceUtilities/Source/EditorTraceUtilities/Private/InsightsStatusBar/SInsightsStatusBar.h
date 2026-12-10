// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditorTraceUtilities.h"
#include "Templates/UniquePtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SWidget.h"
#include "Widgets/SCompoundWidget.h"

class FLiveSessionTracker;
class FMenuBuilder;
class FUICommandList;
namespace UE::Insights { class FTraceServerControl; }

TSharedRef<SWidget> CreateInsightsStatusBarWidget();

namespace UE::EditorTraceUtilities
{
/**
 * Creates the command list holding the trace commands. The actions drive global trace state rather than any one
 * status bar, so FSharedTraceStatusBarState owns the single list every bar builds its menu from.
 */
TSharedRef<FUICommandList> MakeTraceCommandList();

struct FTraceFileInfo
{
	FString FilePath;
	FDateTime ModifiedTime;
	bool bIsFromTraceStore;

	bool operator <(const FTraceFileInfo& rhs)
	{
		return this->ModifiedTime > rhs.ModifiedTime;
	}
};

/**
 *  Status bar widget for Unreal Insights.
 *  Shows buttons to start tracing either to a file or to the trace store and allows saving a snapshot to file.
 *
 *  One instance exists per status bar, so this widget covers presentation only. Anything that acts on global
 *  trace state - reacting to the trace lifecycle events, the command list bound into the main frame - belongs to
 *  the FSharedTraceStatusBarState every bar holds, otherwise it would run once per bar.
 */
class SInsightsStatusBarWidget : public SCompoundWidget
{
	struct FChannelData
	{
		FString Name;
		FString Desc;
		bool bIsEnabled = false;
		bool bIsReadOnly = false;
	};

public:

	/** Settings this widget uses. */
	static FStatusBarTraceSettings StatusBarTraceSettings;

	SLATE_BEGIN_ARGS(SInsightsStatusBarWidget) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	FText	GetTitleToolTipText() const;

	void LaunchUnrealInsights_OnClicked();

	void OpenLiveSession_OnClicked();

	void OpenProfilingDirectory_OnClicked();
	void OpenProfilingDirectory();

	void OpenTraceStoreDirectory_OnClicked();

	void SetTraceDestination_Execute(ETraceDestination InDestination);
	bool SetTraceDestination_CanExecute();
	bool SetTraceDestination_IsChecked(ETraceDestination InDestination);

	void SaveSnapshot();
	bool SaveSnapshot_CanExecute() const;

	FText GetTraceMenuItemText() const;
	FText GetTraceMenuItemTooltipText() const;

	bool PauseTrace_CanExecute();
	FText GetPauseTraceMenuItemTooltipText() const;
	void TogglePauseTrace_OnClicked();

	TSharedRef<SWidget> MakeTraceMenu();
	void Channels_BuildMenu(FMenuBuilder& MenuBuilder);
	void Traces_BuildMenu(FMenuBuilder& MenuBuilder);

	void ShowNotification(const FText& Text, const FText& SubText);

	void ToggleChannel_Execute(int32 Index);
	bool ToggleChannel_IsChecked(int32 Index);

	void CreateChannelsInfo();
	void UpdateChannelsInfo();

	FText GetTraceScreenshotTooltipText() const;

	FText GetTraceBookmarkTooltipText() const;

	FText GetTraceRegionName();
	FText TraceRegionName = FText();
	FText GetTraceRegionNameDesc();

	void ToggleRegion_Execute();
	bool ToggleRegion_CanExecute() const;
	bool RegionIsActive() const;
	FText GetRegionSwitchLabelText() const;
	FText GetRegionSwitchDescText() const;

	void PopulateRecentTracesList(const FString& InTraceStorePath);

	void OpenTrace(int32 Index);

private:
	static const TCHAR* DefaultPreset;
	static const TCHAR* MemoryPreset;
	static const TCHAR* TaskGraphPreset;
	static const TCHAR* ContextSwitchesPreset;

	bool bIsTraceRecordButtonHovered = false;
	mutable double ConnectionStartTime = 0.0f;

	TArray<FChannelData> ChannelsInfo;
	bool bShouldUpdateChannels = false;

	TSharedPtr<FLiveSessionTracker> LiveSessionTracker;

	TSharedPtr<FSharedTraceStatusBarState> SharedState;

	// Each control binds delegates and tasks to its own address.
	TArray<TUniquePtr<UE::Insights::FTraceServerControl>> ServerControls;

	TArray<TSharedPtr<FTraceFileInfo>> Traces;

	uint64 RegionId = 0;
};
}
