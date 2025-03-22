// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "NavigationToolSequence.h"
#include "Algo/AllOf.h"
#include "MVVM/ViewModelPtr.h"
#include "Tools/NavigationTool/Items/INavigationToolItem.h"
#include "Tools/NavigationTool/NavigationToolDefines.h"

class UMovieSceneMetaData;
class UMovieSceneSubSection;

namespace UE::Sequencer::NavigationTool
{

class INavigationTool;
class FNavigationToolItem;
class FNavigationToolSequence;

/**
 * Compares the absolute order of the items in the Navigation Tool and returns true if A comes before B in the Navigation Tool.
 * Useful to use when sorting Items.
 */
bool CompareToolItemOrder(const FNavigationToolItemPtr& A, const FNavigationToolItemPtr& B);

/** Returns two subset arrays of Items: one is containing only Sortable Items and the other Non Sortable Items */
void SplitSortableAndUnsortableItems(const TArray<FNavigationToolItemPtr>& InItems
	, TArray<FNavigationToolItemPtr>& OutSortable
	, TArray<FNavigationToolItemPtr>& OutUnsortable);

/**  */
UMovieSceneSubSection* GetSequenceItemSubSection(const FNavigationToolItemPtr& InItem);

/**  */
UMovieSceneMetaData* GetSequenceItemMetaData(const TSharedPtr<INavigationToolItem>& InItem);

/**  */
SEQUENCER_API FText SequenceDisplayNameWithModifyAndInactiveStatus(const TSharedPtr<FNavigationToolSequence>& InSequenceItem
	, const bool bInRemoveParentName
	, const bool bInIsActive);

/**  */
enum class ENavigationToolCompareState
{
	NoneTrue    = 0,
	AllTrue     = 1 << 0,
	PartialTrue = 1 << 1,
};
ENUM_CLASS_FLAGS(ENavigationToolCompareState)

/**  */
template<typename InItemType>
ENavigationToolCompareState CompareChildrenItemState(const INavigationToolItem* const InItem
	, const TFunctionRef<bool(const InItemType* const)>& InTrueFunction
	, const TFunctionRef<bool(const InItemType* const)>& InFalseFunction
	, const ENavigationToolCompareState InDefaultState = ENavigationToolCompareState::NoneTrue)
{
	if (!InItem)
	{
		return InDefaultState;
	}

	const TArray<const InItemType*> Children = InItem->GetChildrenOfType<const InItemType>();
	if (Children.IsEmpty())
	{
		return InDefaultState;
	}

	const bool bAllMatch = Algo::AllOf(Children,
		[&InTrueFunction](const InItemType* const InItem)
		{
			return InTrueFunction(InItem);
		});
	if (bAllMatch)
	{
		return ENavigationToolCompareState::AllTrue;
	}

	const bool bAllNoMatch = Algo::AllOf(Children,
		[&InFalseFunction](const InItemType* const InItem)
		{
			return InFalseFunction(InItem);
		});
	if (bAllNoMatch)
	{
		return ENavigationToolCompareState::NoneTrue;
	}

	return ENavigationToolCompareState::PartialTrue;
}

/**  */
template<typename InItemType>
ENavigationToolCompareState CompareChildrenItemStateSimple(const INavigationToolItem* const InItem
	, const TFunctionRef<bool(const InItemType* const)>& InTrueFunction)
{
	if (!InItem)
	{
		return ENavigationToolCompareState::NoneTrue;
	}

	const TArray<const InItemType*> Children = InItem->GetChildrenOfType<const InItemType>();

	const bool bAllMatch = Algo::AllOf(Children,
		[&InTrueFunction](const InItemType* const InItem)
		{
			return InTrueFunction(InItem);
		});
	if (bAllMatch)
	{
		return ENavigationToolCompareState::AllTrue;
	}

	const bool bAllNoMatch = Algo::AllOf(Children,
		[&InTrueFunction](const InItemType* const InItem)
		{
			return !InTrueFunction(InItem);
		});
	if (bAllNoMatch)
	{
		return ENavigationToolCompareState::NoneTrue;
	}

	return ENavigationToolCompareState::PartialTrue;
}

/**  */
template<typename InItemType>
ENavigationToolCompareState CompareArrayState(const TArray<InItemType*>& InArray
	, const TFunctionRef<bool(const InItemType* const)>& InTrueFunction
	, const TFunctionRef<bool(const InItemType* const)>& InFalseFunction)
{
	if (InArray.IsEmpty())
	{
		return ENavigationToolCompareState::AllTrue;
	}

	const bool bAllMatch = Algo::AllOf(InArray,
		[&InTrueFunction](const InItemType* const InItem)
		{
			return InTrueFunction(InItem);
		});
	if (bAllMatch)
	{
		return ENavigationToolCompareState::AllTrue;
	}

	const bool bAllNoMatch = Algo::AllOf(InArray,
		[&InFalseFunction](const InItemType* const InItem)
		{
			return InFalseFunction(InItem);
		});
	if (bAllNoMatch)
	{
		return ENavigationToolCompareState::NoneTrue;
	}

	return ENavigationToolCompareState::PartialTrue;
}

/**  */
template<typename InItemType>
ENavigationToolCompareState CompareArrayStateSimple(const TArray<InItemType*>& InArray
	, const TFunctionRef<bool(const InItemType* const)>& InTrueFunction)
{
	if (InArray.IsEmpty())
	{
		return ENavigationToolCompareState::AllTrue;
	}

	const bool bAllMatch = Algo::AllOf(InArray,
		[&InTrueFunction](const InItemType* const InItem)
		{
			return InTrueFunction(InItem);
		});
	if (bAllMatch)
	{
		return ENavigationToolCompareState::AllTrue;
	}

	const bool bAllNoMatch = Algo::AllOf(InArray,
		[&InTrueFunction](const InItemType* const InItem)
		{
			return !InTrueFunction(InItem);
		});
	if (bAllNoMatch)
	{
		return ENavigationToolCompareState::NoneTrue;
	}

	return ENavigationToolCompareState::PartialTrue;
}

}
