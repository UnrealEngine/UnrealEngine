// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Filters/ISequencerTextFilterExpressionContext.h"
#include "Filters/SequencerTrackFilterBase.h"
#include "Tools/NavigationTool/Filters/INavigationToolFilterBar.h"
#include "Tools/NavigationTool/NavigationToolDefines.h"

class UMovieScene;
class UMovieSceneSequence;

namespace UE::Sequencer::NavigationTool
{

class FNavigationToolFilterTextExpressionContext : public ISequencerTextFilterExpressionContext
{ 
public:
	SEQUENCER_API FNavigationToolFilterTextExpressionContext(INavigationToolFilterBar& InFilterInterface);

	void SetFilterItem(const FNavigationToolItemPtr& InFilterItem);

	//~ Begin ITextFilterExpressionContext

	SEQUENCER_API virtual bool TestBasicStringExpression(const FTextFilterString& InValue
		, const ETextFilterTextComparisonMode InTextComparisonMode) const override;

	SEQUENCER_API virtual bool TestComplexExpression(const FName& InKey
		, const FTextFilterString& InValue
		, const ETextFilterComparisonOperation InComparisonOperation
		, const ETextFilterTextComparisonMode InTextComparisonMode) const override;

	//~ End ITextFilterExpressionContext

protected:
	SEQUENCER_API UMovieSceneSequence* GetFocusedMovieSceneSequence() const;
	SEQUENCER_API UMovieScene* GetFocusedGetMovieScene() const;

	INavigationToolFilterBar& FilterInterface;

	FNavigationToolItemWeakPtr WeakFilterItem;
};

}
