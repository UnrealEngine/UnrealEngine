// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ViewModel/MountInspectorContainersViewModel.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "MountInspectorTypes.h"

bool FMountInspectorContainersViewModel::HandleAction(EMountInspectorAction Action)
{
	return HandleListAction(Action);
}

void FMountInspectorContainersViewModel::ShowStateFilter(EMountInspectorStateFilter Filter)
{
	FilterText.Reset();
	StateFilter = Filter;
	Rebuild(bFullPaths);
	RequestScrollSelectionIntoView();
}

void FMountInspectorContainersViewModel::ShowContainer(const FString& Name, const FString& Directory)
{
	SelectedName = Name;
	SelectedDirectory = Directory;
	Rebuild(bFullPaths);

	if (SelectedRow == INDEX_NONE)
	{
		FilterText.Reset();
		StateFilter = EMountInspectorStateFilter::All;
		Rebuild(bFullPaths);
	}

	RequestScrollSelectionIntoView();
}

TConstArrayView<FMountInspectorContainerRow> FMountInspectorContainersViewModel::GetRows() const
{
	return Rows;
}

const FMountInspectorContainersSummary& FMountInspectorContainersViewModel::GetSummary() const
{
	return Summary;
}

const FMountInspectorContainer* FMountInspectorContainersViewModel::GetSelectedContainer() const
{
	if (!Rows.IsValidIndex(SelectedRow))
	{
		return nullptr;
	}

	const TArray<FMountInspectorContainer>& Containers = GetSnapshot().Containers;
	const int32 ContainerIndex = Rows[SelectedRow].ContainerIndex;
	return Containers.IsValidIndex(ContainerIndex) ? &Containers[ContainerIndex] : nullptr;
}

void FMountInspectorContainersViewModel::RebuildRows()
{
	const FMountInspectorSnapshot& Snapshot = GetSnapshot();

	Rows.Reset();
	Summary = FMountInspectorContainersSummary();
	Summary.NumContainers = Snapshot.Containers.Num();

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

		if (Container.BundleWarnings != EMountInspectorBundleWarnings::None)
		{
			++Summary.NumBundleWarnings;
		}

		if (!PassesFilters(Container))
		{
			continue;
		}

		if (Container.Name.Equals(SelectedName, ESearchCase::IgnoreCase) && Container.Directory.Equals(SelectedDirectory, ESearchCase::IgnoreCase))
		{
			SelectedRow = Rows.Num();
		}

		FMountInspectorContainerRow& Row = Rows.AddDefaulted_GetRef();
		Row.ContainerIndex = ContainerIndex;
		Row.Directory = UE::MountInspector::Private::MakeDisplayDirectory(Container.Directory, bFullPaths);
	}

	Summary.NumShown = Rows.Num();
}

int32 FMountInspectorContainersViewModel::GetNumRows() const
{
	return Rows.Num();
}

void FMountInspectorContainersViewModel::UpdateSelectionKey()
{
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

bool FMountInspectorContainersViewModel::PassesFilters(const FMountInspectorContainer& Container) const
{
	if (!FilterText.IsEmpty() && !Container.Name.Contains(FilterText))
	{
		return false;
	}

	return UE::MountInspector::Private::PassesStateFilter(GetSnapshot(), Container, StateFilter);
}

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
