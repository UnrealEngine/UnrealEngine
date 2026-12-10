// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Framework/SlateDelegates.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "Misc/Optional.h"
#include "Styling/SlateColor.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class ITableRow;
class SBorder;
class SCheckBox;
class SEditableText;
class SMenuAnchor;
class SWidget;
class SComboButton;
class STableViewBase;
struct FSlateBrush;

namespace TedsContentBrowser::Private
{
	class SBadgeLine;

	/** The color of the bar at the start of a badge with no color of its content source */
	inline const FLinearColor DefaultSearchBadgeColor(0.6f, 0.6f, 0.6f, 1.f);

	/** A query of the search box which filters the rows, shown as a badge at the start of the box, such as "type:mesh" */
	struct FSearchBoxBadge
	{
		// The text of the badge, such as "type:mesh", or "not(type:mesh)" for a query which hides its rows
		FString Query;

		// False for a badge turned off by a click, which filters no row
		bool bIsActive = true;

		FText ToolTip;

		// The color of the bar at the start of the badge
		FLinearColor Color = DefaultSearchBadgeColor;
	};

	/** A search of the search box, which the recent searches keep */
	struct FRecentSearch
	{
		TArray<FSearchBoxBadge> Badges;

		// The search text without the badges
		FString Text;
	};


	/** An entry of the drop-down of the search box */
	struct FSearchSuggestion
	{
		// The text which replaces the last word of the search text, such as "type:" or "type:mesh"
		FString Text;

		// The header above the suggestion in the drop-down, such as "Type". Suggestions with the same category follow each other
		FText Category;
	};

	/**
	 * The search box of SNavigableContentView: the badges of the queries which filter the rows, then the search text. While the user
	 * types, a drop-down lists the suggestions for the last word, such as the keys of the queries of the content source, and their
	 * values after "type:"
	 */
	class SContentSourceSearchBox final : public SCompoundWidget
	{
	public:
		DECLARE_DELEGATE_RetVal_OneParam(TArray<FSearchSuggestion>, FOnGetSuggestions, const FString& /*Text*/);
		DECLARE_DELEGATE_OneParam(FOnBadgeAction, int32 /*BadgeIndex*/);
		DECLARE_DELEGATE_OneParam(FOnRecentSearchChosen, const FRecentSearch& /*RecentSearch*/);

		SLATE_BEGIN_ARGS(SContentSourceSearchBox) {}
			SLATE_ATTRIBUTE(FText, HintText)

			// Runs a short time after the user stops typing or chooses a suggestion which ends with ':', and at once on a commit, a click on
			// the clear button or another chosen suggestion
			SLATE_EVENT(FOnTextChanged, OnTextChanged)

			SLATE_EVENT(FOnTextCommitted, OnTextCommitted)

			// Returns the suggestions for the last word of the search text, or none to close the drop-down
			SLATE_EVENT(FOnGetSuggestions, OnGetSuggestions)

			// Runs on a click on a badge, which turns its filter off, or back on, and on Backspace in an empty search text for the last
			// badge which is on
			SLATE_EVENT(FOnBadgeAction, OnBadgeToggled)

			// Runs when the user picks a recent search, before the search text changes to the text of the recent search, to show
			// its badges
			SLATE_EVENT(FOnRecentSearchChosen, OnRecentSearchChosen)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

		// Shows Badges at the start of the box, in their order
		void SetBadges(TArray<FSearchBoxBadge> InBadges);

		TConstArrayView<FSearchBoxBadge> GetBadges() const;

		// The number of badges which don't fit on the line, which the +N button lists
		int32 GetNumHiddenBadges() const;

		// Sets the search text with no OnTextChanged. An open drop-down shows the suggestions of the new text
		void SetText(const FText& InText);

		FText GetText() const;

		// Shows the error of a search text which does not parse, or no error for an empty text
		void SetError(const FText& InError);

		// Opens the drop-down with the recent searches, as the arrow at the end of the box does
		void ShowSearchHistory();

	private:
		struct FSuggestionEntry
		{
			// Returns true for the header of a category, which the user cannot choose
			bool IsHeader() const
			{
				return !Suggestion.IsSet() && !RecentSearch.IsSet();
			}

			// The suggestion, unset for a header and for a recent search
			TOptional<FSearchSuggestion> Suggestion;

			// The recent search, which replaces the badges and the whole search text, unset for a header and for a suggestion
			TOptional<FRecentSearch> RecentSearch;

			FText DisplayText;
		};

		void HandleTextChanged(const FText& NewText);

		void HandleTextCommitted(const FText& NewText, ETextCommit::Type CommitType);

		FReply HandleKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent);

		// Gives the pending search text to OnTextChanged, and stops the delay
		void NotifyTextChanged();

		EActiveTimerReturnType NotifyTextChangedAfterDelay(double InCurrentTime, float InDeltaTime);

		// Reads the suggestions for the last word of the search text, and shows the drop-down while there are some. As in an IDE,
		// the selection stays on its suggestion while the suggestion still matches, else it goes to the first suggestion
		void UpdateSuggestions();

		// Replaces the last word of the search text with the suggestion of Entry, or the badges and the whole text with a recent
		// search. A suggestion which ends with ':' waits for its value, and another one ends the word
		void ChooseEntry(const FSuggestionEntry& Entry);

		// Puts the badges and the search text first in the recent searches, as SFilterSearchBox keeps them
		void AddToSearchHistory();

		// Selects the next suggestion in Direction (-1 for up, 1 for down), past the headers of the categories
		void SelectNextSuggestion(int32 Direction);

		// Returns the background of the row of Entry: the color of a focused selection once Up or Down moved the selection
		const FSlateBrush* GetSuggestionBackground(TSharedPtr<FSuggestionEntry> Entry) const;

		TSharedRef<ITableRow> MakeSuggestionRow(TSharedPtr<FSuggestionEntry> Entry, const TSharedRef<STableViewBase>& OwnerTable);

		// The widget of one badge, and its toggle button, which takes the focus of the keyboard
		struct FBadgeWidget
		{
			TSharedRef<SWidget> Widget;
			TSharedPtr<SWidget> ToggleButton;
		};

		FBadgeWidget MakeBadgeWidget(int32 BadgeIndex);

		FSlateColor GetBadgeBackgroundColor(bool bIsActive, bool bIsHovered, bool bIsPressed) const;

		// The badges which don't fit on the line of the search box
		TSharedRef<SWidget> MakeOverflowMenu();

		const FSlateBrush* GetBackgroundImage() const;

	private:
		FOnTextChanged OnTextChanged;
		FOnTextCommitted OnTextCommitted;
		FOnGetSuggestions OnGetSuggestions;
		FOnBadgeAction OnBadgeToggled;
		FOnRecentSearchChosen OnRecentSearchChosen;

		TArray<FSearchBoxBadge> Badges;

		// The recent searches, the most recent first
		TArray<FRecentSearch> SearchHistory;

		// True once Up or Down moved the selection of the drop-down. Enter chooses only a selection moved this way, and Tab chooses
		// any selection
		bool bIsSelectionFocused = false;

		// The search text which OnTextChanged gets once the delay ends
		FText PendingText;
		TSharedPtr<FActiveTimerHandle> TextChangedTimer;

		FText ErrorText;

		TSharedPtr<SBorder> Box;
		TSharedPtr<SBadgeLine> Content;
		TSharedPtr<SComboButton> OverflowButton;
		TSharedPtr<SEditableText> TextBox;
		TSharedPtr<SMenuAnchor> SuggestionAnchor;
		TSharedPtr<SListView<TSharedPtr<FSuggestionEntry>>> SuggestionList;
		TArray<TSharedPtr<FSuggestionEntry>> SuggestionEntries;
	};
} // namespace TedsContentBrowser::Private

template <>
struct TWidgetTypeTraits<TedsContentBrowser::Private::SContentSourceSearchBox>
{
	static constexpr bool SupportsInvalidation() { return true; }
};
