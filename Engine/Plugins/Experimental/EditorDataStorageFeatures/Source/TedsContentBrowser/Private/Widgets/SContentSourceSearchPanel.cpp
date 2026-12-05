// Copyright Epic Games, Inc. All Rights Reserved.

#include "SContentSourceSearchPanel.h"

#include "ContentSourceItemFilter.h"
#include "ContentSourceSearch.h"
#include "Layout/WidgetPath.h"
#include "SContentSourceSearchBox.h"
#include "SNavigableContentView.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "NavigableContentView"

namespace TedsContentBrowser::Private
{
	void SContentSourceSearchPanel::Construct(const FArguments& InArgs, const TSharedRef<SNavigableContentView>& InView)
	{
		const TSharedRef<FContentSourceSearch> InSearch = InView->GetSearch();
		Search = InSearch;
		InSearch->OnSearchBadgesChanged.AddSP(this, &SContentSourceSearchPanel::ShowSearchBadges);
		InSearch->OnSearchTextChanged.AddSP(this, &SContentSourceSearchPanel::ShowSearchText);

		ChildSlot
		[
			SNew(SHorizontalBox)
			// The filter button of SContentBrowser, before the search box
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 4.f, 0.f)
			[
				SNew(SComboButton)
				// An attribute, because OnFocusChanging reads the query keys of the content source again
				.Visibility_Lambda([this]()
				{
					const TSharedPtr<FContentSourceSearch> PinnedSearch = Search.Pin();
					return (PinnedSearch && PinnedSearch->HasQueryKeys()) ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButtonWithIcon"))
				.ForegroundColor(FSlateColor::UseStyle())
				.ToolTipText(LOCTEXT("AddFilterToolTip", "Add a filter to the search box"))
				.OnGetMenuContent(InSearch, &FContentSourceSearch::MakeFilterMenu)
				.HasDownArrow(false)
				.ButtonContent()
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.Filter"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			[
				// The badges of the queries, then the text of the search
				SAssignNew(SearchBox, SContentSourceSearchBox)
				.HintText(InView, &SNavigableContentView::GetSearchHintText)
				.OnTextChanged_Lambda([this](const FText& Text)
				{
					if (const TSharedPtr<FContentSourceSearch> PinnedSearch = Search.Pin())
					{
						const FString RemainingText = PinnedSearch->SetSearchText(Text);
						if (RemainingText != Text.ToString())
						{
							SearchBox->SetText(FText::FromString(RemainingText));
						}
					}
				})
				.OnTextCommitted_Lambda([this](const FText& Text, ETextCommit::Type)
				{
					if (const TSharedPtr<FContentSourceSearch> PinnedSearch = Search.Pin())
					{
						const FString RemainingText = PinnedSearch->CommitSearchText(Text);
						if (RemainingText != Text.ToString())
						{
							SearchBox->SetText(FText::FromString(RemainingText));
						}
					}
				})
				.OnGetSuggestions(InSearch, &FContentSourceSearch::GetSearchSuggestions)
				.OnBadgeRemoved(InSearch, &FContentSourceSearch::RemoveSearchBadge)
				.OnBadgeToggled(InSearch, &FContentSourceSearch::ToggleSearchBadge)
				.OnBadgeInverted(InSearch, &FContentSourceSearch::InvertSearchBadge)
				.OnRecentSearchChosen_Lambda([this](const FRecentSearch& RecentSearch)
				{
					if (const TSharedPtr<FContentSourceSearch> PinnedSearch = Search.Pin())
					{
						TArray<FString> Queries;
						TArray<FString> InactiveQueries;
						for (const FSearchBoxBadge& Badge : RecentSearch.Badges)
						{
							Queries.Add(Badge.Query);
							if (!Badge.bIsActive)
							{
								InactiveQueries.Add(Badge.Query);
							}
						}
						PinnedSearch->SetSearchBadges(Queries, InactiveQueries);
					}
				})
			]
		];
		// The view loads the saved badges and the search text of the session before the search box exists
		ShowSearchBadges();
		SearchBox->SetText(InSearch->GetSearchText());
		ShowSearchText();
	}

	void SContentSourceSearchPanel::OnFocusChanging(const FWeakWidgetPath& PreviousFocusPath, const FWidgetPath& NewWidgetPath, const FFocusEvent& InFocusEvent)
	{
		SCompoundWidget::OnFocusChanging(PreviousFocusPath, NewWidgetPath, InFocusEvent);
		// The query keys of the content source change rarely, so the search reads them once each time the focus enters the panel
		const TSharedPtr<FContentSourceSearch> PinnedSearch = Search.Pin();
		if (PinnedSearch && NewWidgetPath.ContainsWidget(this) && !PreviousFocusPath.ContainsWidget(this))
		{
			PinnedSearch->UpdateQueryKeys();
		}
	}

	void SContentSourceSearchPanel::ShowSearchBadges()
	{
		const TSharedPtr<FContentSourceSearch> PinnedSearch = Search.Pin();
		if (!PinnedSearch)
		{
			return;
		}
		TArray<FSearchBoxBadge> Badges;
		for (const FSearchBadgeQuery& SearchBadge : PinnedSearch->GetSearchBadges())
		{
			Badges.Add({
				.Query = SearchBadge.ToString(),
				.bIsActive = SearchBadge.bIsActive,
				.ToolTip = SearchBadge.Filter->GetToolTipText(),
				.Color = SearchBadge.Filter->GetColor() });
		}
		SearchBox->SetBadges(MoveTemp(Badges));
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

#undef LOCTEXT_NAMESPACE
