// Copyright Epic Games, Inc. All Rights Reserved.

#include "SContentSourceSearchPanel.h"

#include "ContentSourceSearch.h"
#include "SNavigableContentView.h"
#include "Widgets/Input/SSearchBox.h"

namespace TedsContentBrowser::Private
{
	void SContentSourceSearchPanel::Construct(const FArguments& InArgs, const TSharedRef<SNavigableContentView>& InView)
	{
		const TSharedRef<FContentSourceSearch> InSearch = InView->GetSearch();
		Search = InSearch;
		InSearch->OnSearchTextChanged.AddSP(this, &SContentSourceSearchPanel::ShowSearchText);

		ChildSlot
		[
			SAssignNew(SearchBox, SSearchBox)
			.HintText(InView, &SNavigableContentView::GetSearchHintText)
			.OnTextChanged_Lambda([this](const FText& Text)
			{
				if (const TSharedPtr<FContentSourceSearch> PinnedSearch = Search.Pin())
				{
					PinnedSearch->SetSearchText(Text);
				}
			})
			.OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type)
			{
				if (const TSharedPtr<FContentSourceSearch> PinnedSearch = Search.Pin())
				{
					PinnedSearch->CommitSearchText(Text);
					// The search box clears its error on a commit, also of an unchanged text which broadcasts no change
					ShowSearchText();
				}
			})
		];
		// The view can set a search text before the search box exists
		ShowSearchText();
	}

	void SContentSourceSearchPanel::ShowSearchText()
	{
		if (const TSharedPtr<FContentSourceSearch> PinnedSearch = Search.Pin())
		{
			// The view can also change the search text on its own
			if (!SearchBox->GetText().EqualTo(PinnedSearch->GetSearchText()))
			{
				SearchBox->SetText(PinnedSearch->GetSearchText());
			}
			SearchBox->SetError(PinnedSearch->GetSearchError());
		}
	}
}
