// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Filters/TextExpressions/NavigationToolFilterTextExpressionContext.h"
#include "Sequencer.h"
#include "Tools/NavigationTool/Filters/INavigationToolFilterBar.h"
#include "Tools/NavigationTool/Items/NavigationToolItem.h"

namespace UE::Sequencer::NavigationTool
{

using namespace UE::Sequencer;

FNavigationToolFilterTextExpressionContext::FNavigationToolFilterTextExpressionContext(INavigationToolFilterBar& InFilterInterface)
	: FilterInterface(InFilterInterface)
{
}

void FNavigationToolFilterTextExpressionContext::SetFilterItem(const FNavigationToolItemPtr& InFilterItem)
{
	WeakFilterItem = InFilterItem;
}

bool FNavigationToolFilterTextExpressionContext::TestBasicStringExpression(const FTextFilterString& InValue
	, const ETextFilterTextComparisonMode InTextComparisonMode) const
{
	if (const TSharedPtr<INavigationToolItem> FilterItem = WeakFilterItem.Pin())
	{
		const FString Label = FilterItem->GetDisplayName().ToString();
		if (TextFilterUtils::TestBasicStringExpression(Label, InValue, ETextFilterTextComparisonMode::Partial))
		{
			return true;
		}
	}

	return false;
}

bool FNavigationToolFilterTextExpressionContext::TestComplexExpression(const FName& InKey
	, const FTextFilterString& InValue
	, const ETextFilterComparisonOperation InComparisonOperation
	, const ETextFilterTextComparisonMode InTextComparisonMode) const
{
	if (!WeakFilterItem.IsValid())
	{
		return false;
	}

	const TSet<FName> Keys = GetKeys();
	if (!Keys.IsEmpty() && !Keys.Contains(InKey))
	{
		return false;
	}

	return !InValue.IsEmpty();
}

UMovieSceneSequence* FNavigationToolFilterTextExpressionContext::GetFocusedMovieSceneSequence() const
{
	return FilterInterface.GetSequencer().GetFocusedMovieSceneSequence();
}

UMovieScene* FNavigationToolFilterTextExpressionContext::GetFocusedGetMovieScene() const
{
	const UMovieSceneSequence* const FocusedMovieSceneSequence = GetFocusedMovieSceneSequence();
	return IsValid(FocusedMovieSceneSequence) ? FocusedMovieSceneSequence->GetMovieScene() : nullptr;
}

}
