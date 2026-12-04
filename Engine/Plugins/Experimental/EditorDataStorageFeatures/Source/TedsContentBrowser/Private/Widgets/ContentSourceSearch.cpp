// Copyright Epic Games, Inc. All Rights Reserved.

#include "ContentSourceSearch.h"

#include "Misc/TextFilterExpressionEvaluator.h"
#include "UObject/NameTypes.h"

namespace TedsContentBrowser::Private
{
	const FText& FContentSourceSearch::GetSearchText() const
	{
		return SearchText;
	}

	void FContentSourceSearch::SetSearchText(const FText& InSearchText)
	{
		// A case-sensitive compare, as FTextFilterExpressionEvaluator::SetFilterText, and not the compare of the locale of FText
		if (!InSearchText.ToString().Equals(SearchText.ToString(), ESearchCase::CaseSensitive))
		{
			SearchText = InSearchText;
			OnSearchTextChanged.Broadcast();
		}
	}

	void FContentSourceSearch::CommitSearchText(const FText& InSearchText)
	{
		SetSearchText(InSearchText);
	}

	FString FContentSourceSearch::GetFilteringSearchText() const
	{
		// The evaluator makes an FName of each key of the search, which is fatal for a key of NAME_SIZE characters or more, so the
		// search text stays shorter
		return SearchText.ToString().Left(NAME_SIZE - 1);
	}

	FText FContentSourceSearch::GetSearchError() const
	{
		FTextFilterExpressionEvaluator SearchEvaluator(ETextFilterExpressionEvaluatorMode::Complex);
		SearchEvaluator.SetFilterText(FText::FromString(GetFilteringSearchText()));
		return SearchEvaluator.GetFilterErrorText();
	}
}
