// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ViewModel/MountInspectorViewModel.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "MountInspectorModel.h"

namespace UE::MountInspector::Private
{

static TAutoConsoleVariable<float> CVarRefreshInterval(
	TEXT("MountInspector.RefreshInterval"),
	1.0f,
	TEXT("Seconds between automatic refreshes of the mount inspector panel while it is open."),
	ECVF_Default);

constexpr bool LiveRefreshDefault = true;
constexpr bool ScanOnOpenDefault = true;
constexpr bool FullPathsDefault = false;

/** Shortest time between automatic refreshes, so a tiny RefreshInterval can't make every frame do a full gather. */
constexpr float MinRefreshIntervalSeconds = 0.1f;

static TAutoConsoleVariable<bool> CVarLiveRefresh(
	TEXT("MountInspector.LiveRefresh"),
	LiveRefreshDefault,
	TEXT("If true, the mount inspector panel re-gathers automatically while it is open. If false, only the Refresh button does."),
	ECVF_Default);

static TAutoConsoleVariable<bool> CVarScanOnOpen(
	TEXT("MountInspector.ScanOnOpen"),
	ScanOnOpenDefault,
	TEXT("If true, opening the mount inspector panel scans the pak folders for files on disk. If false, only the Refresh button scans. Useful where listing a directory is slow."),
	ECVF_Default);

static TAutoConsoleVariable<bool> CVarFullPaths(
	TEXT("MountInspector.FullPaths"),
	FullPathsDefault,
	TEXT("If true, the mount inspector panel shows full directory paths instead of paths relative to the root directory."),
	ECVF_Default);

static TAutoConsoleVariable<bool>& GetOptionVariable(EMountInspectorOption Option)
{
	switch (Option)
	{
	case EMountInspectorOption::LiveRefresh:
		return CVarLiveRefresh;
	case EMountInspectorOption::ScanOnOpen:
		return CVarScanOnOpen;
	default:
		return CVarFullPaths;
	}
}

static bool GetOptionDefault(EMountInspectorOption Option)
{
	switch (Option)
	{
	case EMountInspectorOption::LiveRefresh:
		return LiveRefreshDefault;
	case EMountInspectorOption::ScanOnOpen:
		return ScanOnOpenDefault;
	default:
		return FullPathsDefault;
	}
}

} // namespace UE::MountInspector::Private

const TCHAR* LexToString(EMountInspectorTab Tab)
{
	switch (Tab)
	{
	case EMountInspectorTab::Containers:
		return TEXT("Containers");
	case EMountInspectorTab::Bundles:
		return TEXT("Install Bundles");
	default:
		return TEXT("Unknown");
	}
}

const TCHAR* LexToString(EMountInspectorOption Option)
{
	switch (Option)
	{
	case EMountInspectorOption::LiveRefresh:
		return TEXT("Live refresh");
	case EMountInspectorOption::ScanOnOpen:
		return TEXT("Scan disk on open");
	case EMountInspectorOption::FullPaths:
		return TEXT("Show full paths");
	default:
		return TEXT("Unknown");
	}
}

FMountInspectorViewModel::FMountInspectorViewModel(FMountInspectorModel& InModel)
	: Model(InModel)
	, ContainersView(InModel)
	, BundlesView(InModel)
{
}

void FMountInspectorViewModel::Open()
{
	RefreshNow(GetOptionValue(EMountInspectorOption::ScanOnOpen));
}

void FMountInspectorViewModel::Tick(double CurrentTime)
{
	const float RefreshInterval = FMath::Max(UE::MountInspector::Private::CVarRefreshInterval.GetValueOnGameThread(), UE::MountInspector::Private::MinRefreshIntervalSeconds);
	const bool bTimeToRefresh = CurrentTime - LastRefreshTime >= RefreshInterval;
	if (bTimeToRefresh && GetOptionValue(EMountInspectorOption::LiveRefresh))
	{
		Model.Refresh(/*bScanDisk*/ false);
		LastRefreshTime = CurrentTime;
	}

	// Also with LiveRefresh off, so files matched to bundles in the background show up without a manual refresh.
	Model.UpdateBackgroundWork();

	// The option can also be changed from the console while the panel is open.
	if (Model.GetSnapshotVersion() != LastSnapshotVersion || GetOptionValue(EMountInspectorOption::FullPaths) != bViewsUseFullPaths)
	{
		RebuildViews();
	}
}

bool FMountInspectorViewModel::HandleAction(EMountInspectorAction Action)
{
	SyncViews();

	if (Action == EMountInspectorAction::OpenOptions)
	{
		bOptionsOpen = !bOptionsOpen;
		SelectedOptionRow = 0;
		return true;
	}

	if (bOptionsOpen)
	{
		return HandleOptionsAction(Action);
	}

	switch (Action)
	{
	case EMountInspectorAction::NextTab:
		return CycleTab(1);

	case EMountInspectorAction::PrevTab:
		return CycleTab(-1);

	case EMountInspectorAction::Refresh:
		RefreshNow(/*bScanDisk*/ true);
		return true;

	case EMountInspectorAction::Cancel:
		OnCloseRequested.ExecuteIfBound();
		return true;

	case EMountInspectorAction::ShowInContainers:
		return ShowSelectionInContainers();

	default:
		if (ActiveTab != EMountInspectorTab::Bundles)
		{
			return ContainersView.HandleAction(Action);
		}

		// A container row has nothing to expand, so activating it goes to the container in the flat list.
		if (Action == EMountInspectorAction::Activate && BundlesView.GetSelectedContainer() != nullptr)
		{
			return ShowSelectionInContainers();
		}

		return BundlesView.HandleAction(Action);
	}
}

void FMountInspectorViewModel::SetActiveTab(EMountInspectorTab Tab)
{
	if (Tab == ActiveTab || !IsTabAvailable(Tab))
	{
		return;
	}

	ActiveTab = Tab;
	GetActiveView().RequestScrollSelectionIntoView();
}

EMountInspectorTab FMountInspectorViewModel::GetActiveTab() const
{
	return ActiveTab;
}

bool FMountInspectorViewModel::IsTabAvailable(EMountInspectorTab Tab) const
{
	switch (Tab)
	{
	case EMountInspectorTab::Containers:
		return true;
	case EMountInspectorTab::Bundles:
		return Model.GetSnapshot().AreBundlesInUse();
	default:
		return false;
	}
}

FMountInspectorContainersViewModel& FMountInspectorViewModel::GetContainersView()
{
	return ContainersView;
}

bool FMountInspectorViewModel::ShowSelectionInContainers()
{
	SyncViews();

	if (ActiveTab != EMountInspectorTab::Bundles)
	{
		return false;
	}

	if (const FMountInspectorContainer* Container = BundlesView.GetSelectedContainer())
	{
		ContainersView.ShowContainer(Container->Name, Container->Directory);
	}
	else if (BundlesView.IsUnbundledGroupSelected())
	{
		ContainersView.ShowStateFilter(EMountInspectorStateFilter::NoBundle);
	}
	else
	{
		return false;
	}

	SetActiveTab(EMountInspectorTab::Containers);
	return true;
}

FMountInspectorBundlesViewModel& FMountInspectorViewModel::GetBundlesView()
{
	return BundlesView;
}

FMountInspectorListViewModel& FMountInspectorViewModel::GetActiveView()
{
	if (ActiveTab == EMountInspectorTab::Bundles)
	{
		return BundlesView;
	}

	return ContainersView;
}

bool FMountInspectorViewModel::GetOptionValue(EMountInspectorOption Option) const
{
	return UE::MountInspector::Private::GetOptionVariable(Option).GetValueOnGameThread();
}

void FMountInspectorViewModel::SetOptionValue(EMountInspectorOption Option, bool bValue)
{
	if (GetOptionValue(Option) == bValue)
	{
		return;
	}

	UE::MountInspector::Private::GetOptionVariable(Option).AsVariable()->Set(bValue ? TEXT("1") : TEXT("0"), ECVF_SetByConsole);
}

void FMountInspectorViewModel::ResetOptions()
{
	for (uint8 OptionIndex = 0; OptionIndex < static_cast<uint8>(EMountInspectorOption::Num); ++OptionIndex)
	{
		const EMountInspectorOption Option = static_cast<EMountInspectorOption>(OptionIndex);
		SetOptionValue(Option, UE::MountInspector::Private::GetOptionDefault(Option));
	}
}

bool FMountInspectorViewModel::IsOptionsOpen() const
{
	return bOptionsOpen;
}

int32 FMountInspectorViewModel::GetSelectedOptionRow() const
{
	return SelectedOptionRow;
}

const FMountInspectorSnapshot& FMountInspectorViewModel::GetSnapshot() const
{
	return Model.GetSnapshot();
}

void FMountInspectorViewModel::RefreshNow(bool bScanDisk)
{
	Model.Refresh(bScanDisk);
	LastRefreshTime = FPlatformTime::Seconds();
	RebuildViews();
}

void FMountInspectorViewModel::RebuildViews()
{
	LastSnapshotVersion = Model.GetSnapshotVersion();
	bViewsUseFullPaths = GetOptionValue(EMountInspectorOption::FullPaths);

	// The bundle manager can go away, or a refresh can find it null or with no bundles.
	if (!IsTabAvailable(ActiveTab))
	{
		ActiveTab = EMountInspectorTab::Containers;
	}

	// Both tabs are rebuilt, so switching tabs never shows rows from an old snapshot.
	ContainersView.Rebuild(bViewsUseFullPaths);
	BundlesView.Rebuild(bViewsUseFullPaths);
}

void FMountInspectorViewModel::SyncViews()
{
	if (Model.GetSnapshotVersion() != LastSnapshotVersion)
	{
		RebuildViews();
	}
}

bool FMountInspectorViewModel::CycleTab(int32 Delta)
{
	constexpr int32 NumTabs = static_cast<int32>(EMountInspectorTab::Num);
	for (int32 Step = 1; Step < NumTabs; ++Step)
	{
		const int32 TabIndex = ((static_cast<int32>(ActiveTab) + Delta * Step) % NumTabs + NumTabs) % NumTabs;
		const EMountInspectorTab Tab = static_cast<EMountInspectorTab>(TabIndex);
		if (IsTabAvailable(Tab))
		{
			SetActiveTab(Tab);
			return true;
		}
	}

	return false;
}

bool FMountInspectorViewModel::HandleOptionsAction(EMountInspectorAction Action)
{
	constexpr int32 NumOptions = static_cast<int32>(EMountInspectorOption::Num);
	constexpr int32 ResetRow = NumOptions;

	switch (Action)
	{
	case EMountInspectorAction::Up:
		SelectedOptionRow = FMath::Max(SelectedOptionRow - 1, 0);
		return true;

	case EMountInspectorAction::Down:
		SelectedOptionRow = FMath::Min(SelectedOptionRow + 1, ResetRow);
		return true;

	case EMountInspectorAction::Activate:
		if (SelectedOptionRow == ResetRow)
		{
			ResetOptions();
		}
		else
		{
			const EMountInspectorOption Option = static_cast<EMountInspectorOption>(SelectedOptionRow);
			SetOptionValue(Option, !GetOptionValue(Option));
		}
		return true;

	case EMountInspectorAction::Refresh:
		RefreshNow(/*bScanDisk*/ true);
		return true;

	case EMountInspectorAction::Cancel:
		bOptionsOpen = false;
		return true;

	default:
		return false;
	}
}

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
