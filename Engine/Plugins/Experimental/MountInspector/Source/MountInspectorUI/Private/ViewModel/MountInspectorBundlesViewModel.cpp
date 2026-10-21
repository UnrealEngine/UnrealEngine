// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewModel/MountInspectorBundlesViewModel.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Templates/Tuple.h"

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
	if (!Rows.IsValidIndex(RowIndex) || Rows[RowIndex].Kind != EMountInspectorBundleRowKind::Bundle || Rows[RowIndex].bExpansionForced)
	{
		return false;
	}

	const FName BundleName = GetSnapshot().Bundles[Rows[RowIndex].BundleIndex].Name;
	bool bSelectionMovedToBundle = false;
	if (ExpandedBundles.Remove(BundleName) > 0)
	{
		// A container under the collapsed bundle would lose the selection, so the bundle takes it instead.
		if (SelectedBundle == BundleName && !SelectedName.IsEmpty())
		{
			SelectedName.Reset();
			SelectedDirectory.Reset();
			bSelectionMovedToBundle = true;
		}
	}
	else
	{
		ExpandedBundles.Add(BundleName);
	}

	Rebuild(bFullPaths);
	if (bSelectionMovedToBundle)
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

const FMountInspectorBundle* FMountInspectorBundlesViewModel::GetSelectedBundle() const
{
	if (!Rows.IsValidIndex(SelectedRow) || Rows[SelectedRow].Kind != EMountInspectorBundleRowKind::Bundle)
	{
		return nullptr;
	}

	const TArray<FMountInspectorBundle>& Bundles = GetSnapshot().Bundles;
	const int32 BundleIndex = Rows[SelectedRow].BundleIndex;
	return Bundles.IsValidIndex(BundleIndex) ? &Bundles[BundleIndex] : nullptr;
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
				const bool bContainerPasses = UE::MountInspector::Private::PassesStateFilter(Container, StateFilter)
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

		if (SelectedBundle == Bundle.Name && SelectedName.IsEmpty())
		{
			SelectedRow = Rows.Num();
		}

		// A bundle shown only because of its containers' names is held open, or nothing would show why it matched.
		const bool bExpanded = !bBundleNameMatches || ExpandedBundles.Contains(Bundle.Name);
		FMountInspectorBundleRow& BundleRow = Rows.AddDefaulted_GetRef();
		BundleRow.Kind = EMountInspectorBundleRowKind::Bundle;
		BundleRow.BundleIndex = BundleIndex;
		BundleRow.bExpanded = bExpanded;
		BundleRow.bExpansionForced = !bBundleNameMatches;
		++Summary.NumShown;

		if (!bExpanded)
		{
			continue;
		}

		for (const TPair<int32, uint8>& BundleContainer : BundleContainers)
		{
			const FMountInspectorContainer& Container = Snapshot.Containers[BundleContainer.Key];
			if (SelectedBundle == Bundle.Name
				&& Container.Name.Equals(SelectedName, ESearchCase::IgnoreCase)
				&& Container.Directory.Equals(SelectedDirectory, ESearchCase::IgnoreCase))
			{
				SelectedRow = Rows.Num();
			}

			FMountInspectorBundleRow& ContainerRow = Rows.AddDefaulted_GetRef();
			ContainerRow.Kind = EMountInspectorBundleRowKind::Container;
			ContainerRow.BundleIndex = BundleIndex;
			ContainerRow.ContainerIndex = BundleContainer.Key;
			ContainerRow.FileTypeMask = BundleContainer.Value;
			ContainerRow.Directory = UE::MountInspector::Private::MakeDisplayDirectory(Container.Directory, bFullPaths);
		}
	}
}

int32 FMountInspectorBundlesViewModel::GetNumRows() const
{
	return Rows.Num();
}

void FMountInspectorBundlesViewModel::UpdateSelectionKey()
{
	SelectedBundle = FName();
	SelectedName.Reset();
	SelectedDirectory.Reset();

	if (!Rows.IsValidIndex(SelectedRow))
	{
		return;
	}

	const FMountInspectorBundleRow& Row = Rows[SelectedRow];
	const FMountInspectorSnapshot& Snapshot = GetSnapshot();
	SelectedBundle = Snapshot.Bundles[Row.BundleIndex].Name;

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
	for (const FMountInspectorBundle& Bundle : Snapshot.Bundles)
	{
		int32 NumContainers = 0;
		int32 LastContainerIndex = INDEX_NONE;
		uint8 FileTypeMask = 0;
		for (const FMountInspectorBundleFileRef& FileRef : Bundle.Files)
		{
			if (FileRef.ContainerIndex != LastContainerIndex)
			{
				++NumContainers;
				LastContainerIndex = FileRef.ContainerIndex;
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

bool FMountInspectorBundlesViewModel::SetSelectedExpanded(bool bExpanded)
{
	if (!Rows.IsValidIndex(SelectedRow))
	{
		return false;
	}

	const FMountInspectorBundleRow& Row = Rows[SelectedRow];
	if (Row.Kind == EMountInspectorBundleRowKind::Bundle)
	{
		if (Row.bExpanded == bExpanded)
		{
			return false;
		}

		return ToggleExpanded(SelectedRow);
	}

	// Collapsing from a container goes to its bundle, as in a tree view. A bundle held open by the filter stays open, so its
	// stored expansion is left alone and the bundle keeps it once the filter is cleared.
	if (!bExpanded)
	{
		bool bBundleHeldOpen = false;
		for (int32 RowIndex = SelectedRow - 1; RowIndex >= 0; --RowIndex)
		{
			if (Rows[RowIndex].Kind == EMountInspectorBundleRowKind::Bundle)
			{
				bBundleHeldOpen = Rows[RowIndex].bExpansionForced;
				break;
			}
		}

		if (!bBundleHeldOpen)
		{
			ExpandedBundles.Remove(GetSnapshot().Bundles[Row.BundleIndex].Name);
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
