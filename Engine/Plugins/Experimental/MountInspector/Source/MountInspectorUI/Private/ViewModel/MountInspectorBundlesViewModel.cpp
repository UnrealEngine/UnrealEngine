// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ViewModel/MountInspectorBundlesViewModel.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

bool FMountInspectorBundlesViewModel::HandleAction(EMountInspectorAction Action)
{
	switch (Action)
	{
	case EMountInspectorAction::Expand:
		return SetSelectedExpanded(true);

	case EMountInspectorAction::Collapse:
		return SetSelectedExpanded(false);

	case EMountInspectorAction::Activate:
		return ToggleExpanded(SelectedRow);

	default:
		return HandleListAction(Action);
	}
}

bool FMountInspectorBundlesViewModel::ToggleExpanded(int32 RowIndex)
{
	if (!Rows.IsValidIndex(RowIndex) || Rows[RowIndex].Kind == EMountInspectorBundleRowKind::Container || Rows[RowIndex].bExpansionForced)
	{
		return false;
	}

	const FMountInspectorBundleRow& Row = Rows[RowIndex];
	const bool bCollapsing = Row.bExpanded;

	// A container under the collapsed row would lose the selection, so the row takes it instead.
	bool bSelectionMovedToHeader = false;
	if (bCollapsing && IsSelectionUnder(Row.Kind, Row.BundleIndex) && !SelectedName.IsEmpty())
	{
		SelectedName.Reset();
		SelectedDirectory.Reset();
		bSelectionMovedToHeader = true;
	}

	SetUserExpanded(Row.Kind, Row.BundleIndex, !bCollapsing);

	Rebuild(bFullPaths);
	if (bSelectionMovedToHeader)
	{
		RequestScrollSelectionIntoView();
	}
	return true;
}

void FMountInspectorBundlesViewModel::SetAllExpanded(bool bExpanded)
{
	ExpandedBundles.Reset();
	if (bExpanded)
	{
		for (const FMountInspectorBundle& Bundle : GetSnapshot().Bundles)
		{
			ExpandedBundles.Add(Bundle.Name);
		}
	}
	else
	{
		SelectedName.Reset();
		SelectedDirectory.Reset();
	}
	bUnbundledGroupExpanded = bExpanded;

	Rebuild(bFullPaths);
	RequestScrollSelectionIntoView();
}

void FMountInspectorBundlesViewModel::SetShowEmptyBundles(bool bShow)
{
	if (bShowEmptyBundles == bShow)
	{
		return;
	}

	bShowEmptyBundles = bShow;
	Rebuild(bFullPaths);
}

bool FMountInspectorBundlesViewModel::GetShowEmptyBundles() const
{
	return bShowEmptyBundles;
}

TConstArrayView<FMountInspectorBundleRow> FMountInspectorBundlesViewModel::GetRows() const
{
	return Rows;
}

const FMountInspectorBundlesSummary& FMountInspectorBundlesViewModel::GetSummary() const
{
	return Summary;
}

const FString& FMountInspectorBundlesViewModel::GetBundleSummary(int32 BundleIndex) const
{
	static const FString NoSummary;
	return BundleSummaries.IsValidIndex(BundleIndex) ? BundleSummaries[BundleIndex] : NoSummary;
}

int32 FMountInspectorBundlesViewModel::GetNumContainersWithWarnings(int32 BundleIndex) const
{
	return NumContainersWithWarnings.IsValidIndex(BundleIndex) ? NumContainersWithWarnings[BundleIndex] : 0;
}

const FString& FMountInspectorBundlesViewModel::GetUnbundledGroupSummary() const
{
	return UnbundledGroupSummary;
}

const FMountInspectorBundle* FMountInspectorBundlesViewModel::GetSelectedBundle() const
{
	const int32 BundleIndex = GetSelectedBundleIndex();
	return BundleIndex != INDEX_NONE ? &GetSnapshot().Bundles[BundleIndex] : nullptr;
}

int32 FMountInspectorBundlesViewModel::GetSelectedBundleIndex() const
{
	if (!Rows.IsValidIndex(SelectedRow) || Rows[SelectedRow].Kind != EMountInspectorBundleRowKind::Bundle)
	{
		return INDEX_NONE;
	}

	const int32 BundleIndex = Rows[SelectedRow].BundleIndex;
	return GetSnapshot().Bundles.IsValidIndex(BundleIndex) ? BundleIndex : INDEX_NONE;
}

const FMountInspectorContainer* FMountInspectorBundlesViewModel::GetSelectedContainer() const
{
	if (!Rows.IsValidIndex(SelectedRow) || Rows[SelectedRow].Kind != EMountInspectorBundleRowKind::Container)
	{
		return nullptr;
	}

	const TArray<FMountInspectorContainer>& Containers = GetSnapshot().Containers;
	const int32 ContainerIndex = Rows[SelectedRow].ContainerIndex;
	return Containers.IsValidIndex(ContainerIndex) ? &Containers[ContainerIndex] : nullptr;
}

bool FMountInspectorBundlesViewModel::IsUnbundledGroupSelected() const
{
	return Rows.IsValidIndex(SelectedRow) && Rows[SelectedRow].Kind == EMountInspectorBundleRowKind::UnbundledGroup;
}

void FMountInspectorBundlesViewModel::RebuildRows()
{
	const FMountInspectorSnapshot& Snapshot = GetSnapshot();

	Rows.Reset();
	Summary = FMountInspectorBundlesSummary();
	Summary.NumBundles = Snapshot.Bundles.Num();
	RebuildBundleSummaries();

	// The containers a bundle owns files in, with one bit per owned file type.
	TArray<TPair<int32, uint8>> BundleContainers;

	for (int32 BundleIndex = 0; BundleIndex < Snapshot.Bundles.Num(); ++BundleIndex)
	{
		const FMountInspectorBundle& Bundle = Snapshot.Bundles[BundleIndex];
		if (Bundle.bMounted)
		{
			++Summary.NumMounted;
		}

		const bool bBundleNameMatches = FilterText.IsEmpty() || Bundle.Name.ToString().Contains(FilterText);

		// FMountInspectorBundle::Files is in container order, so a container's files are next to each other.
		BundleContainers.Reset();
		int32 RejectedContainerIndex = INDEX_NONE;
		for (const FMountInspectorBundleFileRef& FileRef : Bundle.Files)
		{
			if (FileRef.ContainerIndex == RejectedContainerIndex)
			{
				continue;
			}

			if (BundleContainers.IsEmpty() || BundleContainers.Last().Key != FileRef.ContainerIndex)
			{
				const FMountInspectorContainer& Container = Snapshot.Containers[FileRef.ContainerIndex];
				const bool bContainerPasses = UE::MountInspector::Private::PassesStateFilter(Snapshot, Container, StateFilter)
					&& (bBundleNameMatches || Container.Name.Contains(FilterText));
				if (!bContainerPasses)
				{
					RejectedContainerIndex = FileRef.ContainerIndex;
					continue;
				}

				BundleContainers.Emplace(FileRef.ContainerIndex, static_cast<uint8>(0));
			}

			BundleContainers.Last().Value |= static_cast<uint8>(1 << static_cast<uint8>(FileRef.FileType));
		}

		// A bundle with no files is only listed when asked for, and never when a filter is asking for something it can't have.
		const bool bStateFilterActive = StateFilter != EMountInspectorStateFilter::All;
		if (BundleContainers.IsEmpty() && (!bShowEmptyBundles || bStateFilterActive || !bBundleNameMatches))
		{
			continue;
		}

		AddHeaderRows(EMountInspectorBundleRowKind::Bundle, BundleIndex, bBundleNameMatches, ExpandedBundles.Contains(Bundle.Name), BundleContainers);
		++Summary.NumShown;
	}

	AddUnbundledGroupRows();
}

int32 FMountInspectorBundlesViewModel::GetNumRows() const
{
	return Rows.Num();
}

void FMountInspectorBundlesViewModel::UpdateSelectionKey()
{
	SelectedBundle = FName();
	bSelectionInUnbundledGroup = false;
	SelectedName.Reset();
	SelectedDirectory.Reset();

	if (!Rows.IsValidIndex(SelectedRow))
	{
		return;
	}

	const FMountInspectorBundleRow& Row = Rows[SelectedRow];
	const FMountInspectorSnapshot& Snapshot = GetSnapshot();
	if (Row.BundleIndex == INDEX_NONE)
	{
		bSelectionInUnbundledGroup = true;
	}
	else
	{
		SelectedBundle = Snapshot.Bundles[Row.BundleIndex].Name;
	}

	if (Row.Kind == EMountInspectorBundleRowKind::Container)
	{
		const FMountInspectorContainer& Container = Snapshot.Containers[Row.ContainerIndex];
		SelectedName = Container.Name;
		SelectedDirectory = Container.Directory;
	}
}

void FMountInspectorBundlesViewModel::RebuildBundleSummaries()
{
	const FMountInspectorSnapshot& Snapshot = GetSnapshot();

	BundleSummaries.Reset(Snapshot.Bundles.Num());
	NumContainersWithWarnings.Reset(Snapshot.Bundles.Num());
	for (const FMountInspectorBundle& Bundle : Snapshot.Bundles)
	{
		int32 NumContainers = 0;
		int32& NumWithWarnings = NumContainersWithWarnings.Add_GetRef(0);
		int32 LastContainerIndex = INDEX_NONE;
		uint8 FileTypeMask = 0;
		for (const FMountInspectorBundleFileRef& FileRef : Bundle.Files)
		{
			if (FileRef.ContainerIndex != LastContainerIndex)
			{
				++NumContainers;
				LastContainerIndex = FileRef.ContainerIndex;
				if (Snapshot.Containers[FileRef.ContainerIndex].BundleWarnings != EMountInspectorBundleWarnings::None)
				{
					++NumWithWarnings;
				}
			}
			FileTypeMask |= static_cast<uint8>(1 << static_cast<uint8>(FileRef.FileType));
		}

		if (NumContainers == 0)
		{
			BundleSummaries.Emplace(TEXT("No files"));
			continue;
		}

		FString& BundleSummary = BundleSummaries.Emplace_GetRef(FString::Printf(TEXT("%d %s -"), NumContainers, NumContainers == 1 ? TEXT("container") : TEXT("containers")));
		for (uint8 FileTypeIndex = 0; FileTypeIndex < static_cast<uint8>(EMountInspectorFileType::Num); ++FileTypeIndex)
		{
			if ((FileTypeMask & (1 << FileTypeIndex)) != 0)
			{
				BundleSummary.Appendf(TEXT(" %s"), LexToString(static_cast<EMountInspectorFileType>(FileTypeIndex)));
			}
		}
	}
}

void FMountInspectorBundlesViewModel::AddUnbundledGroupRows()
{
	const FMountInspectorSnapshot& Snapshot = GetSnapshot();

	UnbundledGroupSummary.Reset();

	// Until ownership is known, every file would be listed as unbundled.
	if (Snapshot.BundleOwnership != EMountInspectorBundleOwnership::Known)
	{
		return;
	}

	// The containers with files no bundle owns, with one bit per unowned file type.
	TArray<TPair<int32, uint8>> GroupContainers;

	for (int32 ContainerIndex = 0; ContainerIndex < Snapshot.Containers.Num(); ++ContainerIndex)
	{
		const FMountInspectorContainer& Container = Snapshot.Containers[ContainerIndex];
		const uint8 FileTypeMask = UE::MountInspector::Private::GetUnbundledFileTypeMask(Container);
		if (FileTypeMask == 0)
		{
			continue;
		}

		++Summary.NumUnbundledContainers;
		for (uint8 FileTypeIndex = 0; FileTypeIndex < static_cast<uint8>(EMountInspectorFileType::Num); ++FileTypeIndex)
		{
			if ((FileTypeMask & (1 << FileTypeIndex)) != 0 && Container.Files[FileTypeIndex]->State == EMountInspectorEntryState::Mounted)
			{
				++Summary.NumUnbundledMounted;
				break;
			}
		}

		if (UE::MountInspector::Private::PassesStateFilter(Snapshot, Container, StateFilter) && (FilterText.IsEmpty() || Container.Name.Contains(FilterText)))
		{
			GroupContainers.Emplace(ContainerIndex, FileTypeMask);
		}
	}

	UnbundledGroupSummary = FString::Printf(TEXT("%d %s - %d mounted"),
		Summary.NumUnbundledContainers, Summary.NumUnbundledContainers == 1 ? TEXT("container") : TEXT("containers"), Summary.NumUnbundledMounted);

	if (!GroupContainers.IsEmpty())
	{
		AddHeaderRows(EMountInspectorBundleRowKind::UnbundledGroup, INDEX_NONE, FilterText.IsEmpty(), bUnbundledGroupExpanded, GroupContainers);
	}
}

void FMountInspectorBundlesViewModel::AddHeaderRows(EMountInspectorBundleRowKind Kind, int32 BundleIndex, bool bNameMatches, bool bUserExpanded, TConstArrayView<TPair<int32, uint8>> Containers)
{
	const FMountInspectorSnapshot& Snapshot = GetSnapshot();
	const bool bSelectionUnder = IsSelectionUnder(Kind, BundleIndex);

	if (bSelectionUnder && SelectedName.IsEmpty())
	{
		SelectedRow = Rows.Num();
	}

	// A row shown only because of its containers' names is held open, or nothing would show why it matched.
	const bool bExpanded = !bNameMatches || bUserExpanded;
	FMountInspectorBundleRow& HeaderRow = Rows.AddDefaulted_GetRef();
	HeaderRow.Kind = Kind;
	HeaderRow.BundleIndex = BundleIndex;
	HeaderRow.bExpanded = bExpanded;
	HeaderRow.bExpansionForced = !bNameMatches;

	if (!bExpanded)
	{
		return;
	}

	for (const TPair<int32, uint8>& HeaderContainer : Containers)
	{
		const FMountInspectorContainer& Container = Snapshot.Containers[HeaderContainer.Key];
		if (bSelectionUnder
			&& Container.Name.Equals(SelectedName, ESearchCase::IgnoreCase)
			&& Container.Directory.Equals(SelectedDirectory, ESearchCase::IgnoreCase))
		{
			SelectedRow = Rows.Num();
		}

		FMountInspectorBundleRow& ContainerRow = Rows.AddDefaulted_GetRef();
		ContainerRow.Kind = EMountInspectorBundleRowKind::Container;
		ContainerRow.BundleIndex = BundleIndex;
		ContainerRow.ContainerIndex = HeaderContainer.Key;
		ContainerRow.FileTypeMask = HeaderContainer.Value;
		ContainerRow.Directory = UE::MountInspector::Private::MakeDisplayDirectory(Container.Directory, bFullPaths);
	}
}

bool FMountInspectorBundlesViewModel::IsSelectionUnder(EMountInspectorBundleRowKind Kind, int32 BundleIndex) const
{
	if (Kind == EMountInspectorBundleRowKind::UnbundledGroup)
	{
		return bSelectionInUnbundledGroup;
	}

	return !bSelectionInUnbundledGroup && GetSnapshot().Bundles.IsValidIndex(BundleIndex) && SelectedBundle == GetSnapshot().Bundles[BundleIndex].Name;
}

void FMountInspectorBundlesViewModel::SetUserExpanded(EMountInspectorBundleRowKind Kind, int32 BundleIndex, bool bExpanded)
{
	if (Kind == EMountInspectorBundleRowKind::UnbundledGroup)
	{
		bUnbundledGroupExpanded = bExpanded;
		return;
	}

	const FName BundleName = GetSnapshot().Bundles[BundleIndex].Name;
	if (bExpanded)
	{
		ExpandedBundles.Add(BundleName);
	}
	else
	{
		ExpandedBundles.Remove(BundleName);
	}
}

bool FMountInspectorBundlesViewModel::SetSelectedExpanded(bool bExpanded)
{
	if (!Rows.IsValidIndex(SelectedRow))
	{
		return false;
	}

	const FMountInspectorBundleRow& Row = Rows[SelectedRow];
	if (Row.Kind != EMountInspectorBundleRowKind::Container)
	{
		if (Row.bExpanded == bExpanded)
		{
			return false;
		}

		return ToggleExpanded(SelectedRow);
	}

	// Collapsing from a container goes to the row above it, as in a tree view. A row held open by the filter stays open, so its
	// stored expansion is left alone and the row keeps it once the filter is cleared.
	if (!bExpanded)
	{
		for (int32 RowIndex = SelectedRow - 1; RowIndex >= 0; --RowIndex)
		{
			const FMountInspectorBundleRow& HeaderRow = Rows[RowIndex];
			if (HeaderRow.Kind != EMountInspectorBundleRowKind::Container)
			{
				if (!HeaderRow.bExpansionForced)
				{
					SetUserExpanded(HeaderRow.Kind, HeaderRow.BundleIndex, false);
				}
				break;
			}
		}

		SelectedName.Reset();
		SelectedDirectory.Reset();
		Rebuild(bFullPaths);
		RequestScrollSelectionIntoView();
		return true;
	}

	return false;
}

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
