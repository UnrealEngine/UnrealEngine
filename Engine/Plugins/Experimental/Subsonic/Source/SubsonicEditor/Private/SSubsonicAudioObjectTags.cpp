// Copyright Epic Games, Inc. All Rights Reserved.

#include "SSubsonicAudioObjectTags.h"

#include "Algo/AllOf.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Internationalization/Internationalization.h"
#include "SListViewSelectorDropdownMenu.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"
#include "Styling/StyleColors.h"
#include "SubsonicAudioHandleTypes.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBorder.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SubsonicAudioObjectTags"


namespace UE::Subsonic::Editor
{
	namespace AudioObjectTagsPrivate
	{
		constexpr float TagMenuWidth = 240.0f;
		constexpr float TagMenuMaxHeight = 320.0f;

		using FTagItemPtr = TSharedPtr<FName>;

		// A tag the user typed, or NAME_None when it is blank or cannot be an FName.
		FName ParseTag(const FString& Text)
		{
			const FString Trimmed = Text.TrimStartAndEnd();
			if (Trimmed.IsEmpty() || !AudioHandleTypes::GetNameError(Trimmed).IsEmpty())
			{
				return NAME_None;
			}

			return FName(*Trimmed);
		}

		/**
		 * The Add Tag dropdown: a search box over the tags the object doesn't carry yet, and an entry under them that adds
		 * what was typed as a new tag while no offered tag is called that. Up and Down move through the tags from the
		 * search box, and Enter adds the highlighted one, or the typed tag while no tag is shown. The menu dismisses
		 * itself before it reports, so the owner may rebuild the widget that opened it.
		 */
		class STagMenu : public SCompoundWidget
		{
		public:
			DECLARE_DELEGATE_OneParam(FOnTagPicked, FName /*TagName*/);

			SLATE_BEGIN_ARGS(STagMenu)
			{ }
				// The tags to offer, in the order to list them.
				SLATE_ARGUMENT(TArray<FName>, Tags)

				// The tags the object already carries, which typing can't add again.
				SLATE_ARGUMENT(TArray<FName>, AssignedTags)

				SLATE_EVENT(FOnTagPicked, OnTagPicked)
			SLATE_END_ARGS()

			void Construct(const FArguments& InArgs)
			{
				AssignedTags = InArgs._AssignedTags;
				OnTagPicked = InArgs._OnTagPicked;

				for (const FName TagName : InArgs._Tags)
				{
					AllItems.Add(MakeShared<FName>(TagName));
				}

				// Filtered at once rather than after a pause in typing, so an Enter straight after typing acts on what was typed.
				SAssignNew(SearchBox, SSearchBox)
					.HintText(LOCTEXT("SearchTagsHint", "Search or type a new tag"))
					.DelayChangeNotificationsWhileTyping(false)
					.OnTextChanged(this, &STagMenu::HandleFilterTextChanged);

				SAssignNew(ListView, SListView<FTagItemPtr>)
					.SelectionMode(ESelectionMode::Single)
					.ListItemsSource(&ShownItems)
					.OnGenerateRow(this, &STagMenu::HandleGenerateRow)
					// Clicks act here rather than on selection, which does not change when the row is already highlighted.
					.OnMouseButtonClick(this, &STagMenu::HandleItemClicked)
					.OnSelectionChanged(this, &STagMenu::HandleSelectionChanged);

				ChildSlot
				[
					SNew(SListViewSelectorDropdownMenu<FTagItemPtr>, SearchBox, ListView)
					[
						SNew(SBox)
						.WidthOverride(TagMenuWidth)
						.MaxDesiredHeight(TagMenuMaxHeight)
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(2.0f, 2.0f)
							[
								SearchBox.ToSharedRef()
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								SNew(SSeparator)
							]
							+ SVerticalBox::Slot()
							.FillHeight(1.0f)
							[
								SNew(SOverlay)
								+ SOverlay::Slot()
								[
									SNew(SScrollBorder, ListView.ToSharedRef())
									[
										ListView.ToSharedRef()
									]
								]
								+ SOverlay::Slot()
								.HAlign(HAlign_Center)
								.VAlign(VAlign_Top)
								.Padding(8.0f, 12.0f)
								[
									SNew(STextBlock)
									.Visibility(this, &STagMenu::GetNoTagsVisibility)
									.Text(this, &STagMenu::GetNoTagsText)
									.ColorAndOpacity(FSlateColor::UseSubduedForeground())
								]
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								SNew(SSeparator)
								.Visibility(this, &STagMenu::GetNewTagVisibility)
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								SNew(SBorder)
								.Visibility(this, &STagMenu::GetNewTagVisibility)
								.BorderImage(this, &STagMenu::GetNewTagBackground)
								.Padding(0.0f)
								[
									SNew(SButton)
									.ButtonStyle(FAppStyle::Get(), "SimpleButton")
									.HAlign(HAlign_Left)
									.ContentPadding(FMargin(6.0f, 4.0f))
									.OnClicked(this, &STagMenu::HandleNewTagClicked)
									[
										SNew(SHorizontalBox)
										+ SHorizontalBox::Slot()
										.AutoWidth()
										.VAlign(VAlign_Center)
										.Padding(0.0f, 0.0f, 6.0f, 0.0f)
										[
											SNew(SImage)
											.Image(FAppStyle::Get().GetBrush("Icons.Plus"))
											.DesiredSizeOverride(FVector2D(14.0f, 14.0f))
											.ColorAndOpacity(FStyleColors::AccentGreen)
										]
										+ SHorizontalBox::Slot()
										.AutoWidth()
										.VAlign(VAlign_Center)
										[
											SNew(STextBlock)
											.Text(this, &STagMenu::GetNewTagText)
										]
									]
								]
							]
						]
					]
				];

				Populate();

				// The menu opens without keyboard focus; take it once it is up, so typing goes to the search box.
				RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSPLambda(this, [this](double, float)
				{
					FSlateApplication::Get().SetKeyboardFocus(SearchBox, EFocusCause::SetDirectly);
					return EActiveTimerReturnType::Stop;
				}));
			}

			// Caught ahead of the search box, whose Enter picks only a highlighted tag. Only while typing there: the search
			// box's clear button takes focus too, and its Enter clears.
			virtual FReply OnPreviewKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override
			{
				if (InKeyEvent.GetKey() == EKeys::Enter && SearchBox.IsValid() && SearchBox->HasKeyboardFocus() && IsNewTagHighlighted())
				{
					return HandleNewTagClicked();
				}

				return FReply::Unhandled();
			}

		private:
			// What the search box holds as a new tag: NAME_None when it is blank, cannot be a tag, or names a tag the list
			// offers or the object already carries.
			FName GetTypedTag() const
			{
				const FName TypedTag = ParseTag(FilterText.ToString());
				const bool bIsOffered = AllItems.ContainsByPredicate([TypedTag](const FTagItemPtr& Item)
				{
					return *Item == TypedTag;
				});
				return TypedTag.IsNone() || bIsOffered || AssignedTags.Contains(TypedTag) ? FName() : TypedTag;
			}

			// The new tag entry stands in for the highlighted tag while no tag is shown.
			bool IsNewTagHighlighted() const
			{
				return ShownItems.IsEmpty() && !GetTypedTag().IsNone();
			}

			EVisibility GetNewTagVisibility() const
			{
				return GetTypedTag().IsNone() ? EVisibility::Collapsed : EVisibility::Visible;
			}

			// Drawn as the list draws its highlighted row, which keyboard focus in the search box leaves inactive.
			const FSlateBrush* GetNewTagBackground() const
			{
				return IsNewTagHighlighted() ? &FCoreStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.Row").InactiveBrush : FAppStyle::GetNoBrush();
			}

			FText GetNewTagText() const
			{
				return FText::Format(LOCTEXT("AddNewTag", "Add \"{0}\" as a new tag"), FText::FromName(GetTypedTag()));
			}

			// Rebuilds the shown tags from the search: every word must be part of a tag.
			void Populate()
			{
				TArray<FString> Words;
				FilterText.ToString().ParseIntoArrayWS(Words);

				ShownItems = AllItems.FilterByPredicate([&Words](const FTagItemPtr& Item)
				{
					const FString TagString = Item->ToString();
					return Algo::AllOf(Words, [&TagString](const FString& Word)
					{
						return TagString.Contains(Word);
					});
				});

				ListView->RequestListRefresh();

				// Enter adds the highlighted tag: the first shown, which is a search's first match.
				if (ShownItems.IsEmpty())
				{
					ListView->ClearSelection();
				}
				else
				{
					ListView->SetSelection(ShownItems[0], ESelectInfo::OnNavigation);
					ListView->RequestScrollIntoView(ShownItems[0]);
				}
			}

			TSharedRef<ITableRow> HandleGenerateRow(FTagItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable)
			{
				return SNew(STableRow<FTagItemPtr>, OwnerTable)
				[
					SNew(SBox)
					.Padding(6.0f, 3.0f)
					[
						SNew(STextBlock)
						.Text(FText::FromName(*Item))
						.HighlightText(this, &STagMenu::GetFilterText)
					]
				];
			}

			void HandleItemClicked(FTagItemPtr Item)
			{
				if (Item.IsValid())
				{
					Pick(*Item);
				}
			}

			void HandleSelectionChanged(FTagItemPtr Item, ESelectInfo::Type SelectInfo)
			{
				// Enter re-selects the highlighted row directly (see SListViewSelectorDropdownMenu); arrows navigate, and
				// clicks go to HandleItemClicked.
				if (Item.IsValid() && SelectInfo == ESelectInfo::Direct)
				{
					Pick(*Item);
				}
			}

			void HandleFilterTextChanged(const FText& InFilterText)
			{
				FilterText = InFilterText;
				Populate();
			}

			FReply HandleNewTagClicked()
			{
				const FName TypedTag = GetTypedTag();
				if (!TypedTag.IsNone())
				{
					Pick(TypedTag);
				}
				return FReply::Handled();
			}

			void Pick(FName TagName)
			{
				// Copied first: dismissing the menu releases this widget.
				const FOnTagPicked TagPicked = OnTagPicked;
				FSlateApplication::Get().DismissAllMenus();
				TagPicked.ExecuteIfBound(TagName);
			}

			FText GetFilterText() const
			{
				return FilterText;
			}

			EVisibility GetNoTagsVisibility() const
			{
				return ShownItems.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed;
			}

			FText GetNoTagsText() const
			{
				return AllItems.IsEmpty()
					? LOCTEXT("NoOtherTags", "No other tags yet")
					: LOCTEXT("NoMatchingTags", "No matching tags");
			}

			TArray<FName> AssignedTags;
			FOnTagPicked OnTagPicked;
			FText FilterText;

			// Every tag offered, then those the search leaves.
			TArray<FTagItemPtr> AllItems;
			TArray<FTagItemPtr> ShownItems;

			TSharedPtr<SSearchBox> SearchBox;
			TSharedPtr<SListView<FTagItemPtr>> ListView;
		};
	} // namespace AudioObjectTagsPrivate

	void SSubsonicAudioObjectTags::Construct(const FArguments& InArgs)
	{
		Tags = InArgs._Tags;
		Tags.Sort(FNameLexicalLess());
		OnGetTagsToOffer = InArgs._OnGetTagsToOffer;
		OnTagsChanged = InArgs._OnTagsChanged;

		const bool bIsReadOnly = InArgs._bIsReadOnly;
		const TSharedRef<SWrapBox> TagBox = SNew(SWrapBox)
			.UseAllottedSize(true)
			.InnerSlotPadding(FVector2D(4.0f, 4.0f));
		for (const FName TagName : Tags)
		{
			TagBox->AddSlot()
			.VAlign(VAlign_Center)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
				.Padding(6.0f, 2.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(FText::FromName(TagName))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.0f, 0.0f, 0.0f, 0.0f)
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "SimpleButton")
						.ContentPadding(0.0f)
						.Visibility(bIsReadOnly ? EVisibility::Collapsed : EVisibility::Visible)
						.ToolTipText(FText::Format(LOCTEXT("RemoveTagToolTip", "Remove the tag {0}"), FText::FromName(TagName)))
						.OnClicked_Lambda([this, TagName]()
						{
							// Kept current here: the owner builds this widget again on a later tick, and another edit can
							// come first.
							Tags.Remove(TagName);
							OnTagsChanged.ExecuteIfBound(Tags);
							return FReply::Handled();
						})
						[
							SNew(SImage)
							.DesiredSizeOverride(FVector2D(12.0f, 12.0f))
							.Image(FAppStyle::GetBrush("Icons.X"))
							.ColorAndOpacity(FSlateColor::UseForeground())
						]
					]
				]
			];
		}

		if (!bIsReadOnly)
		{
			TagBox->AddSlot()
			.VAlign(VAlign_Center)
			[
				BuildAddTagButton()
			];
		}
		else if (Tags.IsEmpty())
		{
			TagBox->AddSlot()
			[
				SNew(STextBlock)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(LOCTEXT("NoTags", "No tags"))
			];
		}

		// A Details row gives its value no space above or below, and the Add Tag button is taller than the row, so the tags
		// keep their own.
		ChildSlot
		.Padding(0.0f, 4.0f)
		[
			TagBox
		];
	}

	TSharedRef<SWidget> SSubsonicAudioObjectTags::BuildAddTagButton()
	{
		using namespace AudioObjectTagsPrivate;

		return SNew(SComboButton)
			.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("ComboButton"))
			.HasDownArrow(true)
			.ContentPadding(FMargin(4.0f, 4.0f, 6.0f, 4.0f))
			.ToolTipText(LOCTEXT("AddTagToolTip", "Add a tag already used in this collection or a collection that inherits from it, or a new tag"))
			.OnGetMenuContent_Lambda([this]() -> TSharedRef<SWidget>
			{
				TArray<FName> TagsToOffer = OnGetTagsToOffer.IsBound() ? OnGetTagsToOffer.Execute() : TArray<FName>();
				TagsToOffer.RemoveAll([this](FName TagName)
				{
					return Tags.Contains(TagName);
				});
				TagsToOffer.Sort(FNameLexicalLess());

				// Copied out: the owner builds this widget again once the tags change.
				const FOnTagsChanged TagsChanged = OnTagsChanged;
				const TArray<FName> CurrentTags = Tags;
				return SNew(STagMenu)
					.Tags(MoveTemp(TagsToOffer))
					.AssignedTags(CurrentTags)
					.OnTagPicked_Lambda([WeakThis = TWeakPtr<SSubsonicAudioObjectTags>(SharedThis(this)), TagsChanged, CurrentTags](FName TagName)
					{
						TArray<FName> NewTags = CurrentTags;
						NewTags.AddUnique(TagName);

						// Kept current, as a removal does, while this widget waits to be built again.
						if (const TSharedPtr<SSubsonicAudioObjectTags> TagsWidget = WeakThis.Pin())
						{
							TagsWidget->Tags = NewTags;
						}
						TagsChanged.ExecuteIfBound(MoveTemp(NewTags));
					});
			})
			.ButtonContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 2.0f, 0.0f)
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.Plus"))
					.DesiredSizeOverride(FVector2D(14.0f, 14.0f))
					.ColorAndOpacity(FStyleColors::AccentGreen)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("AddTagButtonLabel", "Add Tag"))
					.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
				]
			];
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
