// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Providers/NavigationToolProvider.h"
#include "Tools/NavigationTool/INavigationTool.h"

namespace UE::Sequencer::NavigationTool
{

void FNavigationToolProvider::OnExtendColumnViews(TSet<FNavigationToolColumnView>& OutColumnViews)
{
	INavigationToolProvider::OnExtendColumnViews(OutColumnViews);

	ExtendedColumnViewNames.Reset(OutColumnViews.Num());
	for (const FNavigationToolColumnView& ColumnView : OutColumnViews)
	{
		ExtendedColumnViewNames.Add(ColumnView.ViewName);
	}
}

void FNavigationToolProvider::OnExtendBuiltInFilters(TArray<FNavigationToolBuiltInFilterParams>& OutFilterParams)
{
	INavigationToolProvider::OnExtendBuiltInFilters(OutFilterParams);

	ExtendedBuiltInFilterNames.Reset(OutFilterParams.Num());
	for (const FNavigationToolBuiltInFilterParams& FilterParams : OutFilterParams)
	{
		ExtendedBuiltInFilterNames.Add(FilterParams.GetFilterId());
	}
}

void FNavigationToolProvider::UpdateItemIdContexts(const INavigationTool& InTool)
{
	FNavigationToolSaveState* const SaveState = GetSaveState(InTool);
	if (!ensure(SaveState))
	{
		return;
	}

	const FString ContextString = GetIdentifier().ToString();

	// Already updated
	if (SaveState->ContextPath == ContextString)
	{
		return;
	}

	ON_SCOPE_EXIT
	{
		SaveState->ContextPath = ContextString;
	};

	auto FixItemIdMap = [&ContextPath = SaveState->ContextPath, &ContextString]<typename InValueType>(TMap<FString, InValueType>& InItemIdMap)
		{
			TMap<FString, InValueType> ItemIdMapTemp = InItemIdMap;
			for (TPair<FString, InValueType>& Pair : ItemIdMapTemp)
			{
				FSoftObjectPath ObjectPath;
				ObjectPath.SetPath(ContextPath);

				FString AssetPath = ObjectPath.GetAssetPath().ToString();
				if (AssetPath.IsEmpty() || Pair.Key.StartsWith(AssetPath))
				{
					InItemIdMap.Remove(Pair.Key);

					Pair.Key.RemoveFromStart(AssetPath);
					Pair.Key.RemoveFromStart(TEXT(":"));

					FSoftObjectPath NewPath;
					NewPath.SetPath(ContextString);
					NewPath.SetSubPathString(Pair.Key);

					InItemIdMap.Add(NewPath.ToString(), Pair.Value);
				}
			}
		};

	FixItemIdMap(SaveState->ItemColorMap);

	for (FNavigationToolViewSaveState& ViewState : SaveState->ToolViewSaveStates)
	{
		FixItemIdMap(ViewState.ViewItemFlags);
	}
}

FNavigationToolViewSaveState* FNavigationToolProvider::GetViewSaveState(const INavigationTool& InTool, const int32 InToolViewId) const
{
	FNavigationToolSaveState* const SaveState = GetSaveState(InTool);
	if (!ensure(SaveState))
	{
		return nullptr;
	}

	if (!SaveState->ToolViewSaveStates.IsValidIndex(InToolViewId))
	{
		return nullptr;
	}

	return &SaveState->ToolViewSaveStates[InToolViewId];
}

void FNavigationToolProvider::EnsureToolViewCount(const INavigationTool& InTool, const int32 InToolViewId)
{
	FNavigationToolSaveState* const SaveState = GetSaveState(InTool);
	if (!ensure(SaveState))
	{
		return;
	}

	const int32 CurrentCount = SaveState->ToolViewSaveStates.Num();
	const int32 MinViewCount = InToolViewId + 1;

	if (CurrentCount < MinViewCount)
	{
		SaveState->ToolViewSaveStates.AddDefaulted(MinViewCount - CurrentCount);
	}
}

const TArray<FName>& FNavigationToolProvider::GetExtendedColumnViewNames() const
{
	return ExtendedColumnViewNames;
}

const TArray<FName>& FNavigationToolProvider::GetExtendedBuiltInFilterNames() const
{
	return ExtendedBuiltInFilterNames;
}

TOptional<EItemDropZone> FNavigationToolProvider::OnToolItemCanAcceptDrop(const FDragDropEvent& InDragDropEvent
	, EItemDropZone InDropZone
	, const FNavigationToolItemPtr& InTargetItem) const
{
	return TOptional<EItemDropZone>();
}

FReply FNavigationToolProvider::OnToolItemAcceptDrop(const FDragDropEvent& InDragDropEvent
	, EItemDropZone InDropZone
	, const FNavigationToolItemPtr& InTargetItem)
{
	return FReply::Unhandled();
}

}
