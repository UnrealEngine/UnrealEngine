// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SContentSourceSearchBox.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateTypes.h"
#include "Styling/StyleColors.h"
#include "Styling/StyleDefaults.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "ContentSourceSearchBox"

namespace TedsContentBrowser::Private
{
	// The delay of SSearchBox before it gives a changed text while the user types
	constexpr float TextChangedDelay = 0.25f;

	// The height of the drop-down of SAssetSearchBox
	constexpr float SuggestionListHeight = 250.f;

	// The number of recent searches of SFilterSearchBox
	constexpr int32 MaxSearchHistory = 10;

	// The space on each side of the ':' of a query label
	constexpr float QuerySignPadding = 2.f;

	// Returns the index of the first character of the last word of Text, or the length of Text when it ends with a space
	static int32 FindLastWordStart(const FString& Text)
	{
		int32 WordStart = Text.Len();
		while (WordStart > 0 && !FChar::IsWhitespace(Text[WordStart - 1]))
		{
			--WordStart;
		}
		return WordStart;
	}

	// Returns true for a character of a word of a query, such as "access" in "<access>:public"
	static bool IsQueryWordChar(TCHAR Char)
	{
		return FChar::IsAlnum(Char) || Char == TEXT('_');
	}

	// Returns the label of Query, such as "<access>:public", with its symbols in SymbolColor. A symbol is each character which is not a
	// letter, a digit or '_'. Each ':' has padding on its sides
	static TSharedRef<SWidget> MakeQueryLabel(FStringView Query, const FTextBlockStyle& TextStyle, const FSlateColor& SymbolColor)
	{
		const TSharedRef<SHorizontalBox> Label = SNew(SHorizontalBox);
		int32 RunStart = 0;
		while (RunStart < Query.Len())
		{
			const bool bIsWord = IsQueryWordChar(Query[RunStart]);
			const bool bIsSign = Query[RunStart] == TEXT(':');
			int32 RunEnd = RunStart + 1;
			while (!bIsSign
				&& RunEnd < Query.Len()
				&& IsQueryWordChar(Query[RunEnd]) == bIsWord
				&& Query[RunEnd] != TEXT(':'))
			{
				++RunEnd;
			}
			Label->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(bIsSign ? QuerySignPadding : 0.f, 0.f)
				[
					SNew(STextBlock)
					.TextStyle(&TextStyle)
					.ColorAndOpacity(bIsWord ? FSlateColor::UseForeground() : SymbolColor)
					.Text(FText::FromStringView(Query.Mid(RunStart, RunEnd - RunStart)))
				];
			RunStart = RunEnd;
		}
		return Label;
	}

	/**
	 * The badges and the text of the search box on one line. When the badges don't fit, the overflow button follows the shown badges,
	 * and the text fills the rest of the line
	 */
	class SBadgeLine final : public SPanel
	{
	public:
		SLATE_BEGIN_ARGS(SBadgeLine) {}
		SLATE_END_ARGS()

		SBadgeLine()
			: Children(this)
		{
		}

		void Construct(const FArguments& InArgs)
		{
		}

		void SetWidgets(TConstArrayView<TSharedRef<SWidget>> InBadges, const TSharedRef<SWidget>& InOverflowButton, const TSharedRef<SWidget>& InText)
		{
			Children.Empty();
			for (const TSharedRef<SWidget>& Badge : InBadges)
			{
				Children.Add(Badge);
			}
			Children.Add(InOverflowButton);
			Children.Add(InText);
			NumBadges = InBadges.Num();
			NumShownBadges = NumBadges;
			Invalidate(EInvalidateWidgetReason::Layout);
		}

		int32 GetNumShownBadges() const
		{
			return NumShownBadges;
		}

		int32 GetNumHiddenBadges() const
		{
			return NumBadges - NumShownBadges;
		}

		virtual void OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const override
		{
			if (Children.Num() != NumBadges + 2)
			{
				return;
			}
			const FVector2f Size = AllottedGeometry.GetLocalSize();
			const float TextWidth = Children.GetChildAt(NumBadges + 1)->GetDesiredSize().X;
			float BadgesWidth = 0.f;
			for (int32 Index = 0; Index < NumBadges; ++Index)
			{
				BadgesWidth += Children.GetChildAt(Index)->GetDesiredSize().X + Spacing;
			}
			// Every badge, or the badges which fit before the overflow button
			float BadgesEnd = Size.X - TextWidth;
			if (BadgesWidth > BadgesEnd)
			{
				BadgesEnd -= Children.GetChildAt(NumBadges)->GetDesiredSize().X + Spacing;
			}
			auto Arrange = [&AllottedGeometry, &ArrangedChildren, &Size](const TSharedRef<const SWidget>& Child, float ChildX, float ChildWidth)
			{
				const EVisibility ChildVisibility = Child->GetVisibility();
				if (ArrangedChildren.Accepts(ChildVisibility))
				{
					const float ChildHeight = FMath::Min<float>(Child->GetDesiredSize().Y, Size.Y);
					ArrangedChildren.AddWidget(ChildVisibility, AllottedGeometry.MakeChild(
						ConstCastSharedRef<SWidget>(Child), FVector2f(ChildX, (Size.Y - ChildHeight) * 0.5f), FVector2f(ChildWidth, ChildHeight)));
				}
			};
			float X = 0.f;
			int32 NumShown = 0;
			for (; NumShown < NumBadges; ++NumShown)
			{
				const TSharedRef<const SWidget> Badge = Children.GetChildAt(NumShown);
				const float BadgeWidth = Badge->GetDesiredSize().X;
				if (X + BadgeWidth > BadgesEnd)
				{
					break;
				}
				Arrange(Badge, X, BadgeWidth);
				X += BadgeWidth + Spacing;
			}
			NumShownBadges = NumShown;
			if (NumShown < NumBadges)
			{
				const TSharedRef<const SWidget> OverflowButton = Children.GetChildAt(NumBadges);
				const float OverflowWidth = OverflowButton->GetDesiredSize().X;
				Arrange(OverflowButton, X, OverflowWidth);
				X += OverflowWidth + Spacing;
			}
			// The rest of the line, which is less than the text width only when the overflow button alone leaves no room for it
			Arrange(Children.GetChildAt(NumBadges + 1), X, FMath::Max(0.f, Size.X - X));
		}

		virtual FVector2D ComputeDesiredSize(float) const override
		{
			FVector2D LineSize = FVector2D::ZeroVector;
			for (int32 Index = 0; Index < Children.Num(); ++Index)
			{
				LineSize.Y = FMath::Max<double>(LineSize.Y, Children.GetChildAt(Index)->GetDesiredSize().Y);
			}
			// Only the text box, so the badges never widen the search box
			if (Children.Num() > 0)
			{
				LineSize.X = Children.GetChildAt(Children.Num() - 1)->GetDesiredSize().X;
			}
			return LineSize;
		}

		virtual FChildren* GetChildren() override
		{
			return &Children;
		}

	private:
		static constexpr float Spacing = 4.f;

		TSlotlessChildren<SWidget> Children;
		int32 NumBadges = 0;
		mutable int32 NumShownBadges = 0;
	};

	void SContentSourceSearchBox::Construct(const FArguments& InArgs)
	{
		OnTextChanged = InArgs._OnTextChanged;
		OnTextCommitted = InArgs._OnTextCommitted;
		OnGetSuggestions = InArgs._OnGetSuggestions;
		OnBadgeToggled = InArgs._OnBadgeToggled;
		OnRecentSearchChosen = InArgs._OnRecentSearchChosen;

		const FSearchBoxStyle& SearchBoxStyle = FAppStyle::Get().GetWidgetStyle<FSearchBoxStyle>("SearchBox");
		ChildSlot
		[
			SAssignNew(SuggestionAnchor, SMenuAnchor)
			.Placement(MenuPlacement_BelowAnchor)
			[
				// The text box of SSearchBox, with the badges inside it before the text
				SAssignNew(Box, SBorder)
				.BorderImage(this, &SContentSourceSearchBox::GetBackgroundImage)
				.BorderBackgroundColor_Lambda([this]()
				{
					return ErrorText.IsEmpty() ? FSlateColor(FLinearColor::White) : FSlateColor(FStyleColors::Error);
				})
				// The padding of the text box, with its bottom padding also at the top, so the badges and the glass are centered. The
				// text box style has 1 pixel less at the top, for the baseline of a line of text
				.Padding(FMargin(
					SearchBoxStyle.TextBoxStyle.Padding.Left,
					SearchBoxStyle.TextBoxStyle.Padding.Bottom,
					SearchBoxStyle.TextBoxStyle.Padding.Right,
					SearchBoxStyle.TextBoxStyle.Padding.Bottom))
				.ToolTipText_Lambda([this]()
				{
					return ErrorText;
				})
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(SearchBoxStyle.ImagePadding)
					[
						SNew(SImage)
						.Image(&SearchBoxStyle.GlassImage)
						.ColorAndOpacity(FSlateColor::UseForeground())
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.VAlign(VAlign_Center)
					.Padding(4.f, 0.f, 0.f, 0.f)
					[
						// The height of a badge from the start, so the box keeps its height when the first badge comes
						SNew(SBox)
						.MinDesiredHeight(FAppStyle::GetBrush("FilterBar.FilterImage")->ImageSize.Y)
						.VAlign(VAlign_Center)
						[
							SAssignNew(Content, SBadgeLine)
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "SimpleButton")
						.ContentPadding(0.f)
						// Keeps the focus in the text box, so no commit turns its queries into badges before the clear
						.IsFocusable(false)
						.ToolTipText(LOCTEXT("ClearSearchToolTip", "Clear the search text"))
						.Visibility_Lambda([this]()
						{
							return (TextBox.IsValid() && !TextBox->GetText().IsEmpty()) ? EVisibility::Visible : EVisibility::Collapsed;
						})
						.OnClicked_Lambda([this]()
						{
							SetText(FText::GetEmpty());
							OnTextChanged.ExecuteIfBound(FText::GetEmpty());
							return FReply::Handled();
						})
						[
							SNew(SImage)
							.Image(&SearchBoxStyle.ClearImage)
							.ColorAndOpacity(FSlateColor::UseForeground())
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.f, 0.f, 0.f, 0.f)
					[
						// The arrow of SFilterSearchBox which opens the recent searches
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "HoverOnlyButton")
						.ContentPadding(0.f)
						.ClickMethod(EButtonClickMethod::MouseDown)
						// Keeps the focus in the text box, which closes the drop-down when it loses the focus
						.IsFocusable(false)
						.ToolTipText(LOCTEXT("SearchHistoryToolTip", "Show recent searches."))
						.OnClicked_Lambda([this]()
						{
							if (SuggestionAnchor->IsOpen())
							{
								SuggestionAnchor->SetIsOpen(false);
							}
							else
							{
								ShowSearchHistory();
							}
							return FReply::Handled();
						})
						[
							SNew(SImage)
							.Image(FAppStyle::Get().GetBrush("Icons.ChevronDown"))
							.ColorAndOpacity(FSlateColor::UseForeground())
						]
					]
				]
			]
			.MenuContent
			(
				// The drop-down of SAssetSearchBox
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("Menu.Background"))
				.Padding(2.f)
				[
					SNew(SBox)
					.WidthOverride_Lambda([this]()
					{
						return Box.IsValid() ? FOptionalSize(Box->GetTickSpaceGeometry().GetLocalSize().X) : FOptionalSize();
					})
					.MaxDesiredHeight(SuggestionListHeight)
					[
						SAssignNew(SuggestionList, SListView<TSharedPtr<FSuggestionEntry>>)
						// The arrow keys of the text box move the selection
						.IsFocusable(false)
						.ListItemsSource(&SuggestionEntries)
						.SelectionMode(ESelectionMode::Single)
						.OnGenerateRow(this, &SContentSourceSearchBox::MakeSuggestionRow)
						.OnMouseButtonClick_Lambda([this](TSharedPtr<FSuggestionEntry> Entry)
						{
							if (Entry && !Entry->IsHeader())
							{
								ChooseEntry(*Entry);
							}
						})
					]
				]
			)
		];

		SAssignNew(TextBox, SEditableText)
			.HintText(InArgs._HintText)
			.Font(SearchBoxStyle.TextBoxStyle.TextStyle.Font)
			.ColorAndOpacity(SearchBoxStyle.TextBoxStyle.ForegroundColor)
			.OnTextChanged(this, &SContentSourceSearchBox::HandleTextChanged)
			.OnTextCommitted(this, &SContentSourceSearchBox::HandleTextCommitted)
			.OnKeyDownHandler(this, &SContentSourceSearchBox::HandleKeyDown)
			// As SSearchBox, once Escape closed the suggestions
			.RevertTextOnEscape(true)
			// The text box keeps the focus after Enter, as SSearchBox, so the user can type the next query
			.ClearKeyboardFocusOnCommit(false)
			.MinDesiredWidth(60.f);
		SAssignNew(OverflowButton, SComboButton)
			.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
			.ContentPadding(FMargin(2.f, 0.f))
			.IsFocusable(false)
			.ToolTipText(LOCTEXT("OverflowBadgesToolTip", "The filters which don't fit in the search box"))
			.OnGetMenuContent(this, &SContentSourceSearchBox::MakeOverflowMenu)
			.ButtonContent()
			[
				SNew(STextBlock)
				.Text_Lambda([this]()
				{
					return FText::Format(LOCTEXT("OverflowBadgesCount", "+{0}"), GetNumHiddenBadges());
				})
			];
		SetBadges({});
	}

	void SContentSourceSearchBox::SetBadges(TArray<FSearchBoxBadge> InBadges)
	{
		// A badge toggled with the keyboard builds the badges again, so the new badge at its place takes the focus of the old one
		int32 FocusedBadgeIndex = INDEX_NONE;
		FChildren* const BadgeSlots = Content->GetChildren();
		for (int32 BadgeIndex = 0; BadgeIndex < Badges.Num() && BadgeIndex < BadgeSlots->Num(); ++BadgeIndex)
		{
			if (BadgeSlots->GetChildAt(BadgeIndex)->HasFocusedDescendants())
			{
				FocusedBadgeIndex = BadgeIndex;
			}
		}
		Badges = MoveTemp(InBadges);
		// The badges of an open overflow menu are stale now
		if (OverflowButton->IsOpen())
		{
			OverflowButton->SetIsOpen(false);
		}
		TArray<TSharedRef<SWidget>> BadgeWidgets;
		TSharedPtr<SWidget> FocusedToggleButton;
		for (int32 BadgeIndex = 0; BadgeIndex < Badges.Num(); ++BadgeIndex)
		{
			const FBadgeWidget BadgeWidget = MakeBadgeWidget(BadgeIndex);
			BadgeWidgets.Add(BadgeWidget.Widget);
			if (BadgeIndex == FocusedBadgeIndex)
			{
				FocusedToggleButton = BadgeWidget.ToggleButton;
			}
		}
		Content->SetWidgets(BadgeWidgets, OverflowButton.ToSharedRef(), TextBox.ToSharedRef());
		if (FocusedToggleButton)
		{
			FSlateApplication::Get().SetKeyboardFocus(FocusedToggleButton.ToSharedRef(), EFocusCause::Navigation);
		}
		// With no badge left at the place of the focused one, the text box takes the focus, so the user can type on
		if (FocusedBadgeIndex >= Badges.Num())
		{
			FSlateApplication::Get().SetKeyboardFocus(TextBox, EFocusCause::Navigation);
		}
	}

	TConstArrayView<FSearchBoxBadge> SContentSourceSearchBox::GetBadges() const
	{
		return Badges;
	}

	int32 SContentSourceSearchBox::GetNumHiddenBadges() const
	{
		return Content.IsValid() ? Content->GetNumHiddenBadges() : 0;
	}

	void SContentSourceSearchBox::SetText(const FText& InText)
	{
		// A cursor before the changed part of the text keeps its place. A cursor after it keeps its distance to the end, so it stays
		// after the text typed last when a query of that text becomes a badge. A cursor between two changed parts, such as after a
		// paste of two queries, stays after the same kept letters. SetText alone moves it to the end
		const FString OldText = TextBox->GetText().ToString();
		const FString NewText = InText.ToString();
		int32 SamePrefixLength = 0;
		while (SamePrefixLength < OldText.Len() && SamePrefixLength < NewText.Len() && OldText[SamePrefixLength] == NewText[SamePrefixLength])
		{
			++SamePrefixLength;
		}
		int32 SameSuffixLength = 0;
		while (SameSuffixLength < OldText.Len() - SamePrefixLength && SameSuffixLength < NewText.Len() - SamePrefixLength
			&& OldText[OldText.Len() - 1 - SameSuffixLength] == NewText[NewText.Len() - 1 - SameSuffixLength])
		{
			++SameSuffixLength;
		}
		// LocationB of the selection is the cursor, which a selection made backward puts before LocationA
		const int32 OldCursor = TextBox->GetSelection().LocationB.GetOffset();
		int32 NewCursor = OldCursor;
		if (OldCursor > SamePrefixLength && OldText.Len() - OldCursor <= SameSuffixLength)
		{
			NewCursor = NewText.Len() - (OldText.Len() - OldCursor);
		}
		else if (OldCursor > SamePrefixLength)
		{
			// The new text is the old text with parts taken out, so each letter of the new text before the cursor is in the old
			// text, in the same order
			NewCursor = SamePrefixLength;
			for (int32 OldIndex = SamePrefixLength; OldIndex < OldCursor && NewCursor < NewText.Len() - SameSuffixLength; ++OldIndex)
			{
				if (OldText[OldIndex] == NewText[NewCursor])
				{
					++NewCursor;
				}
			}
		}
		NewCursor = FMath::Clamp(NewCursor, 0, NewText.Len());
		// The drop-down stays open on the text which stays, as when a typed query becomes a badge
		const bool bWasListOpen = SuggestionAnchor->IsOpen();
		// SetText runs HandleTextChanged, which starts the delay and opens the drop-down
		TextBox->SetText(InText);
		TextBox->GoTo(FTextLocation(0, NewCursor));
		PendingText = InText;
		if (TextChangedTimer.IsValid())
		{
			UnRegisterActiveTimer(TextChangedTimer.ToSharedRef());
			TextChangedTimer.Reset();
		}
		if (bWasListOpen)
		{
			UpdateSuggestions();
		}
		else
		{
			SuggestionAnchor->SetIsOpen(false);
		}
	}

	FText SContentSourceSearchBox::GetText() const
	{
		return TextBox->GetText();
	}

	void SContentSourceSearchBox::SetError(const FText& InError)
	{
		ErrorText = InError;
	}

	void SContentSourceSearchBox::ShowSearchHistory()
	{
		// The timer of the typed text would turn its queries into badges after the history opens, and SetText would then show the
		// suggestions in place of the history
		if (TextChangedTimer.IsValid())
		{
			NotifyTextChanged();
		}
		SuggestionEntries.Reset();
		SuggestionEntries.Add(MakeShared<FSuggestionEntry>(FSuggestionEntry{ .DisplayText = SearchHistory.IsEmpty()
			? LOCTEXT("EmptySearchHistory", "The Search History is Empty")
			: LOCTEXT("SearchHistoryCategory", "Recent Searches") }));
		for (const FRecentSearch& RecentSearch : SearchHistory)
		{
			SuggestionEntries.Add(MakeShared<FSuggestionEntry>(FSuggestionEntry{ .RecentSearch = RecentSearch }));
		}
		SuggestionList->RequestListRefresh();
		SuggestionList->ClearSelection();
		bIsSelectionFocused = false;
		SuggestionAnchor->SetIsOpen(true, /*bFocusMenu=*/ false);
		// The text box takes the keys of the list, Up, Down and Enter, and the history button cannot take the focus
		FSlateApplication::Get().SetKeyboardFocus(TextBox, EFocusCause::SetDirectly);
	}

	// Returns true if Left and Right have the same badges, each on or off alike, and the same text
	static bool IsSameSearch(const FRecentSearch& Left, const FRecentSearch& Right)
	{
		if (Left.Text != Right.Text || Left.Badges.Num() != Right.Badges.Num())
		{
			return false;
		}
		for (int32 Index = 0; Index < Left.Badges.Num(); ++Index)
		{
			if (Left.Badges[Index].Query != Right.Badges[Index].Query || Left.Badges[Index].bIsActive != Right.Badges[Index].bIsActive)
			{
				return false;
			}
		}
		return true;
	}

	void SContentSourceSearchBox::AddToSearchHistory()
	{
		FRecentSearch RecentSearch{ .Badges = Badges, .Text = TextBox->GetText().ToString().TrimStartAndEnd() };
		if (RecentSearch.Badges.IsEmpty() && RecentSearch.Text.IsEmpty())
		{
			return;
		}
		SearchHistory.RemoveAll([&RecentSearch](const FRecentSearch& OtherSearch)
		{
			return IsSameSearch(OtherSearch, RecentSearch);
		});
		SearchHistory.Insert(MoveTemp(RecentSearch), 0);
		if (SearchHistory.Num() > MaxSearchHistory)
		{
			SearchHistory.SetNum(MaxSearchHistory);
		}
	}

	void SContentSourceSearchBox::HandleTextChanged(const FText& NewText)
	{
		PendingText = NewText;
		// Each change waits the whole delay again, so the rows update once the user stops typing
		if (TextChangedTimer.IsValid())
		{
			UnRegisterActiveTimer(TextChangedTimer.ToSharedRef());
		}
		TextChangedTimer = RegisterActiveTimer(TextChangedDelay, FWidgetActiveTimerDelegate::CreateSP(this, &SContentSourceSearchBox::NotifyTextChangedAfterDelay));
		UpdateSuggestions();
	}

	EActiveTimerReturnType SContentSourceSearchBox::NotifyTextChangedAfterDelay(double InCurrentTime, float InDeltaTime)
	{
		TextChangedTimer.Reset();
		OnTextChanged.ExecuteIfBound(PendingText);
		return EActiveTimerReturnType::Stop;
	}

	void SContentSourceSearchBox::NotifyTextChanged()
	{
		if (TextChangedTimer.IsValid())
		{
			UnRegisterActiveTimer(TextChangedTimer.ToSharedRef());
			TextChangedTimer.Reset();
		}
		OnTextChanged.ExecuteIfBound(TextBox->GetText());
	}

	void SContentSourceSearchBox::HandleTextCommitted(const FText& NewText, ETextCommit::Type CommitType)
	{
		// A press on a suggestion gives the focus to the menu, which holds the list, and the click which chooses the suggestion comes
		// at the release. ChooseEntry then gives the focus back to the text box. A release on a heading or beside the entries chooses
		// nothing, so the text box takes the focus back after the release. Slate marks the button as pressed before it moves the focus,
		// so a Tab while the mouse rests on the list moves the focus on
		const bool bIsPressOnList = SuggestionList->IsHovered() && FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton);
		if (CommitType == ETextCommit::OnUserMovedFocus && SuggestionAnchor->IsOpen() && bIsPressOnList)
		{
			RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSPLambda(this, [this](double, float)
			{
				if (FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton))
				{
					return EActiveTimerReturnType::Continue;
				}
				if (SuggestionAnchor->IsOpen() && !TextBox->HasKeyboardFocus())
				{
					FSlateApplication::Get().SetKeyboardFocus(TextBox, EFocusCause::SetDirectly);
				}
				return EActiveTimerReturnType::Stop;
			}));
			return;
		}
		// Enter on a selected suggestion chooses it, in HandleKeyDown
		const bool bEndsSearch = CommitType == ETextCommit::OnEnter || CommitType == ETextCommit::OnUserMovedFocus;
		if (bEndsSearch)
		{
			SuggestionAnchor->SetIsOpen(false);
		}
		NotifyTextChanged();
		OnTextCommitted.ExecuteIfBound(NewText, CommitType);
		// After OnTextCommitted, which turns the queries of the text into badges
		if (bEndsSearch)
		{
			AddToSearchHistory();
		}
	}

	FReply SContentSourceSearchBox::HandleKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
	{
		const FKey Key = InKeyEvent.GetKey();
		const bool bIsListOpen = SuggestionAnchor->IsOpen();
		if (bIsListOpen && (Key == EKeys::Up || Key == EKeys::Down))
		{
			SelectNextSuggestion(Key == EKeys::Up ? -1 : 1);
			return FReply::Handled();
		}
		// As in an IDE, Tab chooses the first suggestion, which is selected by default. Enter chooses only a suggestion selected
		// with Up or Down, so Enter on a typed text keeps the text
		if (bIsListOpen && ((Key == EKeys::Tab && !InKeyEvent.IsShiftDown()) || (Key == EKeys::Enter && bIsSelectionFocused)))
		{
			const TArray<TSharedPtr<FSuggestionEntry>> SelectedEntries = SuggestionList->GetSelectedItems();
			if (!SelectedEntries.IsEmpty() && !SelectedEntries[0]->IsHeader())
			{
				ChooseEntry(*SelectedEntries[0]);
				return FReply::Handled();
			}
		}
		if (bIsListOpen && Key == EKeys::Escape)
		{
			SuggestionAnchor->SetIsOpen(false);
			return FReply::Handled();
		}
		// Backspace in an empty text turns the last badge which is on off, as a click on it
		const int32 LastActiveBadgeIndex = Badges.FindLastByPredicate([](const FSearchBoxBadge& Badge)
		{
			return Badge.bIsActive;
		});
		if (Key == EKeys::BackSpace && TextBox->GetText().IsEmpty() && LastActiveBadgeIndex != INDEX_NONE)
		{
			OnBadgeToggled.ExecuteIfBound(LastActiveBadgeIndex);
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}

	void SContentSourceSearchBox::UpdateSuggestions()
	{
		const TArray<TSharedPtr<FSuggestionEntry>> SelectedEntries = SuggestionList->GetSelectedItems();
		const FString SelectedText = (!SelectedEntries.IsEmpty() && SelectedEntries[0]->Suggestion.IsSet()) ? SelectedEntries[0]->Suggestion->Text : FString();
		SuggestionEntries.Reset();
		const FString Text = TextBox->GetText().ToString();
		const TArray<FSearchSuggestion> Suggestions = OnGetSuggestions.IsBound() && FindLastWordStart(Text) < Text.Len()
			? OnGetSuggestions.Execute(Text)
			: TArray<FSearchSuggestion>();
		FText LastCategory;
		TSharedPtr<FSuggestionEntry> FirstEntry;
		TSharedPtr<FSuggestionEntry> KeptEntry;
		for (const FSearchSuggestion& Suggestion : Suggestions)
		{
			if (!Suggestion.Category.IsEmpty() && !Suggestion.Category.EqualTo(LastCategory))
			{
				SuggestionEntries.Add(MakeShared<FSuggestionEntry>(FSuggestionEntry{ .DisplayText = Suggestion.Category }));
			}
			LastCategory = Suggestion.Category;
			const TSharedPtr<FSuggestionEntry>& Entry = SuggestionEntries.Add_GetRef(MakeShared<FSuggestionEntry>(FSuggestionEntry{ .Suggestion = Suggestion, .DisplayText = FText::FromString(Suggestion.Text) }));
			if (!FirstEntry)
			{
				FirstEntry = Entry;
			}
			if (!KeptEntry && !SelectedText.IsEmpty() && Suggestion.Text == SelectedText)
			{
				KeptEntry = Entry;
			}
		}
		SuggestionList->RequestListRefresh();
		if (!KeptEntry)
		{
			bIsSelectionFocused = false;
		}
		if (const TSharedPtr<FSuggestionEntry> SelectedEntry = KeptEntry ? KeptEntry : FirstEntry)
		{
			SuggestionList->SetSelection(SelectedEntry, ESelectInfo::Direct);
		}
		else
		{
			SuggestionList->ClearSelection();
		}
		SuggestionAnchor->SetIsOpen(!SuggestionEntries.IsEmpty(), /*bFocusMenu=*/ false);
	}

	void SContentSourceSearchBox::ChooseEntry(const FSuggestionEntry& Entry)
	{
		FString NewText;
		bool bWaitsForValue = false;
		if (Entry.RecentSearch.IsSet())
		{
			OnRecentSearchChosen.ExecuteIfBound(Entry.RecentSearch.GetValue());
			NewText = Entry.RecentSearch->Text.IsEmpty() ? FString() : Entry.RecentSearch->Text + TEXT(" ");
		}
		else
		{
			const FString& SuggestionText = Entry.Suggestion->Text;
			const FString Text = TextBox->GetText().ToString();
			bWaitsForValue = SuggestionText.EndsWith(TEXT(":"));
			// The space ends the word, which the view turns into a badge
			NewText = Text.Left(FindLastWordStart(Text)) + SuggestionText + (bWaitsForValue ? TEXT("") : TEXT(" "));
		}
		TextBox->SetText(FText::FromString(NewText));
		FSlateApplication::Get().SetKeyboardFocus(TextBox, EFocusCause::SetDirectly);
		TextBox->GoTo(ETextLocation::EndOfDocument);
		if (bWaitsForValue)
		{
			UpdateSuggestions();
		}
		else
		{
			SuggestionAnchor->SetIsOpen(false);
			NotifyTextChanged();
		}
	}

	void SContentSourceSearchBox::SelectNextSuggestion(int32 Direction)
	{
		const TArray<TSharedPtr<FSuggestionEntry>> SelectedEntries = SuggestionList->GetSelectedItems();
		// With no selection, such as in the search history, Up starts after the last entry and Down before the first
		int32 Index = SelectedEntries.IsEmpty()
			? (Direction < 0 ? SuggestionEntries.Num() : INDEX_NONE)
			: SuggestionEntries.IndexOfByKey(SelectedEntries[0]);
		do
		{
			Index += Direction;
		}
		while (SuggestionEntries.IsValidIndex(Index) && SuggestionEntries[Index]->IsHeader());
		// A key which cannot move the selection, such as Up on the first suggestion, keeps Enter on the typed text
		if (SuggestionEntries.IsValidIndex(Index))
		{
			SuggestionList->SetSelection(SuggestionEntries[Index], ESelectInfo::OnNavigation);
			SuggestionList->RequestScrollIntoView(SuggestionEntries[Index]);
			bIsSelectionFocused = true;
		}
	}

	const FSlateBrush* SContentSourceSearchBox::GetSuggestionBackground(TSharedPtr<FSuggestionEntry> Entry) const
	{
		// The list never takes the keyboard focus from the text box, so a selected row shows the active brush only after Up or Down
		if (bIsSelectionFocused && SuggestionList->IsItemSelected(Entry))
		{
			return &FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.Row").ActiveBrush;
		}
		return FStyleDefaults::GetNoBrush();
	}

	TSharedRef<ITableRow> SContentSourceSearchBox::MakeSuggestionRow(TSharedPtr<FSuggestionEntry> Entry, const TSharedRef<STableViewBase>& OwnerTable)
	{
		// The headers and the entries of SAssetSearchBox
		const bool bIsHeader = Entry->IsHeader();
		TSharedRef<SWidget> EntryContent = SNew(STextBlock)
			.Text(Entry->DisplayText)
			.Font(bIsHeader ? FAppStyle::GetFontStyle("BoldFont") : FAppStyle::GetFontStyle("NormalFont"))
			.ColorAndOpacity(bIsHeader ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground());
		if (Entry->RecentSearch.IsSet())
		{
			// The queries of the badges, each badge which is off in the subdued color, then the text
			const TSharedRef<SHorizontalBox> RecentSearchContent = SNew(SHorizontalBox);
			for (const FSearchBoxBadge& Badge : Entry->RecentSearch->Badges)
			{
				RecentSearchContent->AddSlot()
					.AutoWidth()
					.Padding(0.f, 0.f, 6.f, 0.f)
					[
						SNew(STextBlock)
						.Text(FText::FromString(Badge.Query))
						.Font(FAppStyle::GetFontStyle("NormalFont"))
						.ColorAndOpacity(Badge.bIsActive ? FSlateColor::UseForeground() : FSlateColor::UseSubduedForeground())
					];
			}
			RecentSearchContent->AddSlot()
				.AutoWidth()
				[
					SNew(STextBlock)
					.Text(FText::FromString(Entry->RecentSearch->Text))
					.Font(FAppStyle::GetFontStyle("NormalFont"))
				];
			EntryContent = RecentSearchContent;
		}
		return SNew(STableRow<TSharedPtr<FSuggestionEntry>>, OwnerTable)
			.ShowSelection(!bIsHeader)
			[
				SNew(SBorder)
				.BorderImage(this, &SContentSourceSearchBox::GetSuggestionBackground, Entry)
				.Padding(bIsHeader ? FMargin(2.f) : FMargin(12.f, 2.f, 2.f, 2.f))
				[
					EntryContent
				]
			];
	}

	SContentSourceSearchBox::FBadgeWidget SContentSourceSearchBox::MakeBadgeWidget(int32 BadgeIndex)
	{
		const FSearchBoxBadge& Badge = Badges[BadgeIndex];
		const FText ToolTip = FText::Format(
			Badge.bIsActive ? LOCTEXT("ActiveBadgeToolTip", "{0}\nClick to turn the filter off") : LOCTEXT("InactiveBadgeToolTip", "{0}\nClick to turn the filter on"),
			Badge.ToolTip.IsEmpty() ? FText::FromString(Badge.Query) : Badge.ToolTip);
		const FTextBlockStyle& TextStyle = FAppStyle::Get().GetWidgetStyle<FSearchBoxStyle>("SearchBox").TextBoxStyle.TextStyle;
		// The rounded shape of the filter pill of SFilter, in white, so the border gives the badge the color of its state
		static const FSlateRoundedBoxBrush ToggleBackground(FStyleColors::White, FVector4(3.f, 3.f, 3.f, 3.f));
		const bool bIsActive = Badge.bIsActive;
		const TSharedRef<SCheckBox> ToggleButton = SNew(SCheckBox)
			.Style(FAppStyle::Get(), "FilterBar.FilterButton")
			.Padding(0.f)
			// On the press, before the focus leaves the text box, whose commit builds the badges again
			.ClickMethod(EButtonClickMethod::MouseDown)
			.ToolTipText(ToolTip)
			.IsChecked(bIsActive ? ECheckBoxState::Checked : ECheckBoxState::Unchecked)
			.OnCheckStateChanged_Lambda([this, BadgeIndex](ECheckBoxState)
			{
				OnBadgeToggled.ExecuteIfBound(BadgeIndex);
			})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("FilterBar.FilterImage"))
					// Half the width of the color bar of SFilter, for a badge inside a line of text
					.DesiredSizeOverride(FVector2D(4.f, 22.f))
					.ColorAndOpacity(bIsActive ? FSlateColor(Badge.Color) : FAppStyle::Get().GetSlateColor("Colors.Recessed"))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(6.f, 1.f, 4.f, 1.f)
				[
					SNew(SBox)
					.IsEnabled(bIsActive)
					[
						MakeQueryLabel(Badge.Query, TextStyle, FSlateColor::UseSubduedForeground())
					]
				]
			];
		const TWeakPtr<SCheckBox> WeakToggleButton = ToggleButton;
		const TSharedRef<SWidget> Widget = SNew(SBorder)
			.BorderImage(&ToggleBackground)
			.BorderBackgroundColor_Lambda([this, WeakToggleButton, bIsActive]()
			{
				const TSharedPtr<SCheckBox> PinnedToggleButton = WeakToggleButton.Pin();
				return GetBadgeBackgroundColor(
					bIsActive,
					PinnedToggleButton && PinnedToggleButton->IsHovered(),
					PinnedToggleButton && PinnedToggleButton->IsPressed());
			})
			.Padding(0.f)
			[
				ToggleButton
			];
		return { .Widget = Widget, .ToggleButton = ToggleButton };
	}

	TSharedRef<SWidget> SContentSourceSearchBox::MakeOverflowMenu()
	{
		const TSharedRef<SVerticalBox> List = SNew(SVerticalBox);
		for (int32 BadgeIndex = Content->GetNumShownBadges(); BadgeIndex < Badges.Num(); ++BadgeIndex)
		{
			List->AddSlot()
				.AutoHeight()
				.HAlign(HAlign_Left)
				.Padding(4.f, 2.f)
				[
					MakeBadgeWidget(BadgeIndex).Widget
				];
		}
		return SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Menu.Background"))
			.Padding(4.f)
			[
				List
			];
	}

	FSlateColor SContentSourceSearchBox::GetBadgeBackgroundColor(bool bIsActive, bool bIsHovered, bool bIsPressed) const
	{
		if (!bIsActive)
		{
			return bIsPressed ? FStyleColors::Header : (bIsHovered ? FStyleColors::Hover : FStyleColors::Secondary);
		}
		// The inactive selection color of "TableView.Row" while the search box has the focus, so the focus border of a badge stays
		// visible on it, and the color of the parents of the selected folders in the folder tree otherwise
		const bool bHasFocus = HasKeyboardFocus() || HasFocusedDescendants();
		const FLinearColor BaseColor = (bHasFocus ? FStyleColors::SelectInactive : FStyleColors::SelectParent).GetSpecifiedColor();
		if (!bIsHovered && !bIsPressed)
		{
			return BaseColor;
		}
		// Twice as bright when hovered, as the hovered parent rows of the Sequencer outliner, and half as bright when pressed
		FLinearColor ShadedColor = BaseColor.LinearRGBToHSV();
		ShadedColor.B = bIsPressed ? ShadedColor.B * 0.5f : FMath::Min(1.f, ShadedColor.B * 2.f);
		return ShadedColor.HSVToLinearRGB();
	}

	const FSlateBrush* SContentSourceSearchBox::GetBackgroundImage() const
	{
		const FEditableTextBoxStyle& TextBoxStyle = FAppStyle::Get().GetWidgetStyle<FSearchBoxStyle>("SearchBox").TextBoxStyle;
		if (TextBox.IsValid() && TextBox->HasKeyboardFocus())
		{
			return &TextBoxStyle.BackgroundImageFocused;
		}
		return IsHovered() ? &TextBoxStyle.BackgroundImageHovered : &TextBoxStyle.BackgroundImageNormal;
	}
} // namespace TedsContentBrowser::Private

#undef LOCTEXT_NAMESPACE
