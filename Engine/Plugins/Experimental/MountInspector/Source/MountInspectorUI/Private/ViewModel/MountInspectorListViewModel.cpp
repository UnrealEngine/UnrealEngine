// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ViewModel/MountInspectorListViewModel.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Math/UnrealMathUtility.h"
#include "MountInspectorModel.h"

namespace UE::MountInspector::Private
{

/** How far PageUp and PageDown move the selection. */
constexpr int32 PageRowCount = 10;

} // namespace UE::MountInspector::Private

FMountInspectorListViewModel::FMountInspectorListViewModel(const FMountInspectorModel& InModel)
	: Model(InModel)
{
}

void FMountInspectorListViewModel::Rebuild(bool bInFullPaths)
{
	bFullPaths = bInFullPaths;

	// A refresh can find that the game doesn't use install bundles, which takes the bundle filters away.
	if (!UE::MountInspector::Private::IsStateFilterAvailable(GetSnapshot(), StateFilter))
	{
		StateFilter = EMountInspectorStateFilter::All;
	}

	SelectedRow = INDEX_NONE;
	RebuildRows();
}

void FMountInspectorListViewModel::SetFilterText(FStringView Text)
{
	if (FStringView(FilterText).Equals(Text, ESearchCase::CaseSensitive))
	{
		return;
	}

	FilterText = FString(Text);
	Rebuild(bFullPaths);
}

const FString& FMountInspectorListViewModel::GetFilterText() const
{
	return FilterText;
}

void FMountInspectorListViewModel::SetStateFilter(EMountInspectorStateFilter Filter)
{
	if (StateFilter == Filter)
	{
		return;
	}

	StateFilter = Filter;
	Rebuild(bFullPaths);
}

EMountInspectorStateFilter FMountInspectorListViewModel::GetStateFilter() const
{
	return StateFilter;
}

void FMountInspectorListViewModel::SelectRow(int32 RowIndex)
{
	SelectedRow = RowIndex >= 0 && RowIndex < GetNumRows() ? RowIndex : INDEX_NONE;
	UpdateSelectionKey();
}

int32 FMountInspectorListViewModel::GetSelectedRow() const
{
	return SelectedRow;
}

bool FMountInspectorListViewModel::ConsumeScrollSelectionIntoView()
{
	const bool bScroll = bScrollSelectionIntoView;
	bScrollSelectionIntoView = false;
	return bScroll;
}

bool FMountInspectorListViewModel::HandleListAction(EMountInspectorAction Action)
{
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
	{
		// Ends at All at the latest, which is always available.
		constexpr uint8 NumStateFilters = static_cast<uint8>(EMountInspectorStateFilter::Num);
		uint8 FilterIndex = static_cast<uint8>(StateFilter);
		do
		{
			FilterIndex = (FilterIndex + 1) % NumStateFilters;
		}
		while (!UE::MountInspector::Private::IsStateFilterAvailable(GetSnapshot(), static_cast<EMountInspectorStateFilter>(FilterIndex)));

		SetStateFilter(static_cast<EMountInspectorStateFilter>(FilterIndex));
		return true;
	}

	default:
		return false;
	}
}

const FMountInspectorSnapshot& FMountInspectorListViewModel::GetSnapshot() const
{
	return Model.GetSnapshot();
}

void FMountInspectorListViewModel::RequestScrollSelectionIntoView()
{
	bScrollSelectionIntoView = true;
}

bool FMountInspectorListViewModel::MoveSelection(int32 Delta)
{
	const int32 NumRows = GetNumRows();
	if (NumRows == 0)
	{
		return false;
	}

	if (SelectedRow == INDEX_NONE)
	{
		SelectedRow = Delta > 0 ? 0 : NumRows - 1;
	}
	else
	{
		SelectedRow = FMath::Clamp(SelectedRow + Delta, 0, NumRows - 1);
	}

	UpdateSelectionKey();
	bScrollSelectionIntoView = true;
	return true;
}

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
