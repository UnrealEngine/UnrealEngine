// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewModel/MountInspectorViewModel.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Paths.h"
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

/** Directory text for a row. The root directory is the one that holds the Engine and game folders. */
static FString MakeDisplayDirectory(const FString& Directory, bool bFullPaths)
{
	if (bFullPaths)
	{
		return Directory;
	}

	static const FString RootDirectory = []()
	{
		FString RootDirectoryPath = FPaths::ConvertRelativePathToFull(FPaths::RootDir());
		FPaths::NormalizeDirectoryName(RootDirectoryPath);
		return RootDirectoryPath + TEXT("/");
	}();

	if (Directory.StartsWith(RootDirectory, ESearchCase::IgnoreCase))
	{
		return Directory.RightChop(RootDirectory.Len());
	}

	return Directory;
}

/** How far PageUp and PageDown move the selection. */
constexpr int32 PageRowCount = 10;

static bool IsProblemState(EMountInspectorEntryState State)
{
	return State == EMountInspectorEntryState::PendingEncryptionKey
		|| State == EMountInspectorEntryState::PendingHostGroup
		|| State == EMountInspectorEntryState::MountFailed;
}

static bool HasFileInState(const FMountInspectorContainer& Container, bool (*StatePredicate)(EMountInspectorEntryState))
{
	for (const TOptional<FMountInspectorFileEntry>& File : Container.Files)
	{
		if (File.IsSet() && StatePredicate(File->State))
		{
			return true;
		}
	}

	return false;
}

static bool HasProblem(const FMountInspectorContainer& Container)
{
	return HasFileInState(Container, &IsProblemState);
}

static bool HasUnmountedFile(const FMountInspectorContainer& Container)
{
	return HasFileInState(Container,
		[](EMountInspectorEntryState State)
		{
			return State == EMountInspectorEntryState::Unmounted;
		});
}

static bool HasMissingFile(const FMountInspectorContainer& Container)
{
	return HasFileInState(Container,
		[](EMountInspectorEntryState State)
		{
			return State == EMountInspectorEntryState::Missing;
		});
}

} // namespace UE::MountInspector::Private

const TCHAR* LexToString(EMountInspectorStateFilter Filter)
{
	switch (Filter)
	{
	case EMountInspectorStateFilter::All:
		return TEXT("All");
	case EMountInspectorStateFilter::Mounted:
		return TEXT("Mounted");
	case EMountInspectorStateFilter::Unmounted:
		return TEXT("Unmounted");
	case EMountInspectorStateFilter::Missing:
		return TEXT("Missing");
	case EMountInspectorStateFilter::Problems:
		return TEXT("Problems");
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

	// The option can also be changed from the console while the panel is open.
	if (Model.GetSnapshotVersion() != LastSnapshotVersion || GetOptionValue(EMountInspectorOption::FullPaths) != bRowDirectoriesAreFull)
	{
		RebuildRows();
	}
}

bool FMountInspectorViewModel::HandleAction(EMountInspectorAction Action)
{
	SyncRows();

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
	case EMountInspectorAction::Up:
		return MoveSelection(-1);

	case EMountInspectorAction::Down:
		return MoveSelection(1);

	case EMountInspectorAction::PageUp:
		return MoveSelection(-UE::MountInspector::Private::PageRowCount);

	case EMountInspectorAction::PageDown:
		return MoveSelection(UE::MountInspector::Private::PageRowCount);

	case EMountInspectorAction::CycleStateFilter:
		SetStateFilter(static_cast<EMountInspectorStateFilter>((static_cast<uint8>(StateFilter) + 1) % static_cast<uint8>(EMountInspectorStateFilter::Num)));
		return true;

	case EMountInspectorAction::Refresh:
		RefreshNow(/*bScanDisk*/ true);
		return true;

	case EMountInspectorAction::Cancel:
		OnCloseRequested.ExecuteIfBound();
		return true;

	default:
		return false;
	}
}

void FMountInspectorViewModel::SetFilterText(FStringView Text)
{
	if (FStringView(FilterText).Equals(Text, ESearchCase::CaseSensitive))
	{
		return;
	}

	FilterText = FString(Text);
	RebuildRows();
}

void FMountInspectorViewModel::SetStateFilter(EMountInspectorStateFilter Filter)
{
	if (StateFilter == Filter)
	{
		return;
	}

	StateFilter = Filter;
	RebuildRows();
}

void FMountInspectorViewModel::SelectRow(int32 RowIndex)
{
	SyncRows();

	SetSelectedRow(Rows.IsValidIndex(RowIndex) ? RowIndex : INDEX_NONE);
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

const FString& FMountInspectorViewModel::GetRowDirectory(int32 RowIndex) const
{
	static const FString NoDirectory;
	return RowDirectories.IsValidIndex(RowIndex) ? RowDirectories[RowIndex] : NoDirectory;
}

const FString& FMountInspectorViewModel::GetFilterText() const
{
	return FilterText;
}

EMountInspectorStateFilter FMountInspectorViewModel::GetStateFilter() const
{
	return StateFilter;
}

TConstArrayView<FMountInspectorRow> FMountInspectorViewModel::GetRows() const
{
	return Rows;
}

const FMountInspectorSummary& FMountInspectorViewModel::GetSummary() const
{
	return Summary;
}

const FMountInspectorSnapshot& FMountInspectorViewModel::GetSnapshot() const
{
	return Model.GetSnapshot();
}

int32 FMountInspectorViewModel::GetSelectedRow() const
{
	return SelectedRow;
}

const FMountInspectorContainer* FMountInspectorViewModel::GetSelectedContainer() const
{
	if (!Rows.IsValidIndex(SelectedRow))
	{
		return nullptr;
	}

	const TArray<FMountInspectorContainer>& Containers = Model.GetSnapshot().Containers;
	const int32 DataIndex = Rows[SelectedRow].DataIndex;
	return Containers.IsValidIndex(DataIndex) ? &Containers[DataIndex] : nullptr;
}

bool FMountInspectorViewModel::ConsumeScrollSelectionIntoView()
{
	const bool bScroll = bScrollSelectionIntoView;
	bScrollSelectionIntoView = false;
	return bScroll;
}

void FMountInspectorViewModel::SyncRows()
{
	// Something else can refresh the shared model between two ticks, which leaves the row indices pointing into the old snapshot.
	if (Model.GetSnapshotVersion() != LastSnapshotVersion)
	{
		RebuildRows();
	}
}

void FMountInspectorViewModel::RefreshNow(bool bScanDisk)
{
	Model.Refresh(bScanDisk);
	LastRefreshTime = FPlatformTime::Seconds();
	RebuildRows();
}

void FMountInspectorViewModel::RebuildRows()
{
	const FMountInspectorSnapshot& Snapshot = Model.GetSnapshot();
	LastSnapshotVersion = Model.GetSnapshotVersion();

	bRowDirectoriesAreFull = GetOptionValue(EMountInspectorOption::FullPaths);

	Rows.Reset();
	RowDirectories.Reset();
	Summary = FMountInspectorSummary();
	Summary.NumContainers = Snapshot.Containers.Num();

	SelectedRow = INDEX_NONE;
	for (int32 ContainerIndex = 0; ContainerIndex < Snapshot.Containers.Num(); ++ContainerIndex)
	{
		const FMountInspectorContainer& Container = Snapshot.Containers[ContainerIndex];

		if (Container.IsAnyFileMounted())
		{
			++Summary.NumMounted;
		}

		if (UE::MountInspector::Private::HasProblem(Container))
		{
			++Summary.NumProblems;
		}

		if (!PassesFilters(Container))
		{
			continue;
		}

		if (Container.Name.Equals(SelectedName, ESearchCase::IgnoreCase) && Container.Directory.Equals(SelectedDirectory, ESearchCase::IgnoreCase))
		{
			SelectedRow = Rows.Num();
		}

		FMountInspectorRow& Row = Rows.AddDefaulted_GetRef();
		Row.DataIndex = ContainerIndex;
		RowDirectories.Add(UE::MountInspector::Private::MakeDisplayDirectory(Container.Directory, bRowDirectoriesAreFull));
	}

	Summary.NumShown = Rows.Num();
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

bool FMountInspectorViewModel::PassesFilters(const FMountInspectorContainer& Container) const
{
	if (!FilterText.IsEmpty() && !Container.Name.Contains(FilterText))
	{
		return false;
	}

	switch (StateFilter)
	{
	case EMountInspectorStateFilter::Mounted:
		return Container.IsAnyFileMounted();
	case EMountInspectorStateFilter::Unmounted:
		return UE::MountInspector::Private::HasUnmountedFile(Container);
	case EMountInspectorStateFilter::Missing:
		return UE::MountInspector::Private::HasMissingFile(Container);
	case EMountInspectorStateFilter::Problems:
		return UE::MountInspector::Private::HasProblem(Container);
	default:
		return true;
	}
}

bool FMountInspectorViewModel::MoveSelection(int32 Delta)
{
	if (Rows.IsEmpty())
	{
		return false;
	}

	int32 NewRow;
	if (SelectedRow == INDEX_NONE)
	{
		NewRow = Delta > 0 ? 0 : Rows.Num() - 1;
	}
	else
	{
		NewRow = FMath::Clamp(SelectedRow + Delta, 0, Rows.Num() - 1);
	}

	SetSelectedRow(NewRow);
	bScrollSelectionIntoView = true;
	return true;
}

void FMountInspectorViewModel::SetSelectedRow(int32 RowIndex)
{
	SelectedRow = RowIndex;

	if (const FMountInspectorContainer* Container = GetSelectedContainer())
	{
		SelectedName = Container->Name;
		SelectedDirectory = Container->Directory;
	}
	else
	{
		SelectedName.Reset();
		SelectedDirectory.Reset();
	}
}

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
