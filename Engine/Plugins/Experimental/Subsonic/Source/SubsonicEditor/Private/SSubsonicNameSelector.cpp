// Copyright Epic Games, Inc. All Rights Reserved.

#include "SSubsonicNameSelector.h"

#include "Algo/AllOf.h"
#include "Containers/UnrealString.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Internationalization/Internationalization.h"
#include "SListViewSelectorDropdownMenu.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateTypes.h"
#include "Styling/StyleColors.h"
#include "SubsonicNameTypes.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBorder.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SubsonicNameSelector"


namespace UE::Subsonic::Editor
{
	namespace NameSelectorPrivate
	{
		constexpr float MinSelectorWidth = 120.0f;
		constexpr float MenuWidth = 260.0f;
		constexpr float MenuMaxHeight = 360.0f;

		// Frames to wait for the text box to take focus before giving up.
		constexpr int32 MaxFocusAttempts = 10;

		using FNameItemPtr = TSharedPtr<FName>;

		/**
		 * The list the selector's combo button opens: a search box over the names that match it, and a New Name entry
		 * under them, followed by a Rename entry when there is a name to rename. Up and Down move through the names from
		 * the search box, and Enter picks the highlighted one, or New Name, highlighted in its place, while no name is
		 * shown. The menu dismisses itself before it reports, so the owner may rebuild the widget that opened it.
		 */
		class SNameMenu : public SCompoundWidget
		{
		public:
			DECLARE_DELEGATE_OneParam(FOnNamePicked, FName /*Name*/);
			DECLARE_DELEGATE_OneParam(FOnNewNameRequested, const FText& /*SeedText*/);

			SLATE_BEGIN_ARGS(SNameMenu)
			{ }
				SLATE_ARGUMENT(TArray<FName>, Names)

				// The name to highlight while there is no search.
				SLATE_ARGUMENT(FName, SelectedName)

				// The name the Rename entry offers to rename. NAME_None leaves the entry out.
				SLATE_ARGUMENT(FName, RenamableName)

				SLATE_EVENT(FOnNamePicked, OnNamePicked)

				SLATE_EVENT(FOnNewNameRequested, OnNewNameRequested)

				SLATE_EVENT(FSimpleDelegate, OnRenameRequested)
			SLATE_END_ARGS()

			void Construct(const FArguments& InArgs)
			{
				SelectedName = InArgs._SelectedName;
				OnNamePicked = InArgs._OnNamePicked;
				OnNewNameRequested = InArgs._OnNewNameRequested;
				OnRenameRequested = InArgs._OnRenameRequested;

				for (const FName Name : InArgs._Names)
				{
					AllItems.Add(MakeShared<FName>(Name));
				}

				SAssignNew(SearchBox, SSearchBox)
					.HintText(LOCTEXT("SearchHint", "Search names"))
					.OnTextChanged(this, &SNameMenu::HandleFilterTextChanged);

				SAssignNew(ListView, SListView<FNameItemPtr>)
					.SelectionMode(ESelectionMode::Single)
					.ListItemsSource(&ShownItems)
					.OnGenerateRow(this, &SNameMenu::HandleGenerateRow)
					// Clicks act here rather than on selection, which does not change when the row is already highlighted.
					.OnMouseButtonClick(this, &SNameMenu::HandleItemClicked)
					.OnSelectionChanged(this, &SNameMenu::HandleSelectionChanged);

				ChildSlot
				[
					SNew(SListViewSelectorDropdownMenu<FNameItemPtr>, SearchBox, ListView)
					[
						SNew(SBox)
						.WidthOverride(MenuWidth)
						.MaxDesiredHeight(MenuMaxHeight)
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
									.Visibility(this, &SNameMenu::GetNoNamesVisibility)
									.Text(this, &SNameMenu::GetNoNamesText)
									.ColorAndOpacity(FSlateColor::UseSubduedForeground())
								]
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								SNew(SSeparator)
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								SNew(SBorder)
								.BorderImage(this, &SNameMenu::GetNewNameBackground)
								.Padding(0.0f)
								[
									SNew(SButton)
									.ButtonStyle(FAppStyle::Get(), "SimpleButton")
									.HAlign(HAlign_Left)
									.ContentPadding(FMargin(6.0f, 4.0f))
									.OnClicked(this, &SNameMenu::HandleNewNameClicked)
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
											.Text(LOCTEXT("NewName", "New Name..."))
										]
									]
								]
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							[
								SNew(SButton)
								.ButtonStyle(FAppStyle::Get(), "SimpleButton")
								.HAlign(HAlign_Left)
								.ContentPadding(FMargin(6.0f, 4.0f))
								.Visibility(InArgs._RenamableName.IsNone() ? EVisibility::Collapsed : EVisibility::Visible)
								.ToolTipText(LOCTEXT("RenameToolTip", "Renames this name on every action in this collection that uses it (does not update referenced collection identifiers, only local ones)."))
								.OnClicked(this, &SNameMenu::HandleRenameClicked)
								[
									SNew(SHorizontalBox)
									+ SHorizontalBox::Slot()
									.AutoWidth()
									.VAlign(VAlign_Center)
									.Padding(0.0f, 0.0f, 6.0f, 0.0f)
									[
										SNew(SImage)
										.Image(FAppStyle::Get().GetBrush("Icons.Edit"))
										.DesiredSizeOverride(FVector2D(14.0f, 14.0f))
										.ColorAndOpacity(FSlateColor::UseForeground())
									]
									+ SHorizontalBox::Slot()
									.AutoWidth()
									.VAlign(VAlign_Center)
									[
										SNew(STextBlock)
										.Text(FText::Format(LOCTEXT("RenameName", "Rename \"{0}\"..."), FText::FromName(InArgs._RenamableName)))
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

			// Caught ahead of the search box, whose Enter picks only a highlighted name.
			virtual FReply OnPreviewKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override
			{
				if (InKeyEvent.GetKey() == EKeys::Enter && IsNewNameHighlighted())
				{
					return HandleNewNameClicked();
				}

				return FReply::Unhandled();
			}

		private:
			// New Name stands in for the highlighted name while no name is shown.
			bool IsNewNameHighlighted() const
			{
				return ShownItems.IsEmpty();
			}

			// Drawn as the list draws its highlighted row, which keyboard focus in the search box leaves inactive.
			const FSlateBrush* GetNewNameBackground() const
			{
				return IsNewNameHighlighted() ? &FCoreStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.Row").InactiveBrush : FAppStyle::GetNoBrush();
			}

			// Rebuilds the shown names from the search: every word must be part of a name.
			void Populate()
			{
				TArray<FString> Words;
				FilterText.ToString().ParseIntoArrayWS(Words);

				ShownItems = AllItems.FilterByPredicate([&Words](const FNameItemPtr& Item)
				{
					const FString NameString = Item->ToString();
					return Algo::AllOf(Words, [&NameString](const FString& Word)
					{
						return NameString.Contains(Word);
					});
				});

				ListView->RequestListRefresh();

				// Enter picks the highlighted name: the current one while there is no search, else the first shown,
				// which is a search's first match, or the most recently used name when there is no current one.
				FNameItemPtr Highlighted = ShownItems.IsEmpty() ? FNameItemPtr() : ShownItems[0];
				if (Words.IsEmpty())
				{
					const FNameItemPtr* SelectedItem = ShownItems.FindByPredicate([this](const FNameItemPtr& Item)
					{
						return *Item == SelectedName;
					});
					if (SelectedItem)
					{
						Highlighted = *SelectedItem;
					}
				}

				if (Highlighted.IsValid())
				{
					ListView->SetSelection(Highlighted, ESelectInfo::OnNavigation);
					ListView->RequestScrollIntoView(Highlighted);
				}
				else
				{
					ListView->ClearSelection();
				}
			}

			TSharedRef<ITableRow> HandleGenerateRow(FNameItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable)
			{
				const bool bIsSelectedName = *Item == SelectedName;
				return SNew(STableRow<FNameItemPtr>, OwnerTable)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(0.0f, 0.0f, 6.0f, 0.0f)
					[
						SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("Icons.Check"))
						.Visibility(bIsSelectedName ? EVisibility::Visible : EVisibility::Hidden)
						.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
						.ColorAndOpacity(FSlateColor::UseForeground())
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					.Padding(0.0f, 3.0f, 6.0f, 3.0f)
					[
						SNew(STextBlock)
						.Text(FText::FromName(*Item))
						.HighlightText(this, &SNameMenu::GetFilterText)
					]
				];
			}

			void HandleItemClicked(FNameItemPtr Item)
			{
				if (Item.IsValid())
				{
					Pick(*Item);
				}
			}

			void HandleSelectionChanged(FNameItemPtr Item, ESelectInfo::Type SelectInfo)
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

			FReply HandleNewNameClicked()
			{
				// Copied first: dismissing the menu releases this widget.
				const FOnNewNameRequested NewNameRequested = OnNewNameRequested;
				const FText SeedText = FilterText;
				FSlateApplication::Get().DismissAllMenus();
				NewNameRequested.ExecuteIfBound(SeedText);
				return FReply::Handled();
			}

			FReply HandleRenameClicked()
			{
				// Copied first: dismissing the menu releases this widget.
				const FSimpleDelegate RenameRequested = OnRenameRequested;
				FSlateApplication::Get().DismissAllMenus();
				RenameRequested.ExecuteIfBound();
				return FReply::Handled();
			}

			void Pick(FName Name)
			{
				const FOnNamePicked NamePicked = OnNamePicked;
				FSlateApplication::Get().DismissAllMenus();
				NamePicked.ExecuteIfBound(Name);
			}

			FText GetFilterText() const
			{
				return FilterText;
			}

			EVisibility GetNoNamesVisibility() const
			{
				return ShownItems.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed;
			}

			FText GetNoNamesText() const
			{
				return FilterText.IsEmptyOrWhitespace()
					? LOCTEXT("NoNames", "No names yet")
					: LOCTEXT("NoMatchingNames", "No matching names");
			}

			FOnNamePicked OnNamePicked;
			FOnNewNameRequested OnNewNameRequested;
			FSimpleDelegate OnRenameRequested;
			FName SelectedName;
			FText FilterText;

			// Every name offered, then those the search leaves.
			TArray<FNameItemPtr> AllItems;
			TArray<FNameItemPtr> ShownItems;

			TSharedPtr<SSearchBox> SearchBox;
			TSharedPtr<SListView<FNameItemPtr>> ListView;
		};
	} // namespace NameSelectorPrivate

	void SSubsonicNameSelector::Construct(const FArguments& InArgs)
	{
		using namespace NameSelectorPrivate;

		NameType = InArgs._NameType;
		SelectedName = InArgs._SelectedName;
		OnGetNames = InArgs._OnGetNames;
		OnNameCommitted = InArgs._OnNameCommitted;
		OnNameRequestDeclined = InArgs._OnNameRequestDeclined;
		OnNameRenamed = InArgs._OnNameRenamed;
		bIsRequestingName = InArgs._bRequestName;

		// Styled as the combo box the Event Tree's action type picker uses.
		const FComboBoxStyle& ComboBoxStyle = FAppStyle::Get().GetWidgetStyle<FComboBoxStyle>("ComboBox");

		ChildSlot
		[
			SNew(SBox)
			.MinDesiredWidth(MinSelectorWidth)
			[
				SNew(SWidgetSwitcher)
				.WidgetIndex(this, &SSubsonicNameSelector::GetActiveModeIndex)
				+ SWidgetSwitcher::Slot()
				[
					SAssignNew(ComboButton, SComboButton)
					.ComboButtonStyle(&ComboBoxStyle.ComboButtonStyle)
					.ContentPadding(ComboBoxStyle.ContentPadding)
					.ToolTipText(this, &SSubsonicNameSelector::GetToolTipText)
					.OnGetMenuContent(this, &SSubsonicNameSelector::BuildMenuContent)
					.OnMenuOpenChanged(this, &SSubsonicNameSelector::HandleMenuOpenChanged)
					.ButtonContent()
					[
						SNew(STextBlock)
						.Text(this, &SSubsonicNameSelector::GetSelectedNameText)
						.ColorAndOpacity(this, &SSubsonicNameSelector::GetSelectedNameColor)
						.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					]
				]
				+ SWidgetSwitcher::Slot()
				[
					SAssignNew(NewNameTextBox, SEditableTextBox)
					.HintText(this, &SSubsonicNameSelector::GetNewNameHintText)
					.ToolTipText(this, &SSubsonicNameSelector::GetToolTipText)
					.SelectAllTextWhenFocused(this, &SSubsonicNameSelector::IsRenaming)
					.OnKeyDownHandler(this, &SSubsonicNameSelector::HandleNewNameKeyDown)
					.OnVerifyTextChanged(this, &SSubsonicNameSelector::VerifyNewNameText)
					.OnTextCommitted(this, &SSubsonicNameSelector::HandleNewNameTextCommitted)
				]
			]
		];

		if (bIsRequestingName)
		{
			RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SSubsonicNameSelector::HandleOpenNameRequest));
		}
	}

	TSharedRef<SWidget> SSubsonicNameSelector::BuildMenuContent()
	{
		TArray<FName> Names = OnGetNames.IsBound() ? OnGetNames.Execute() : TArray<FName>();

		// The selected name is always among the choices, even when its owner has not stored it where the list looks.
		const FName CurrentName = SelectedName.Get(NAME_None);
		if (!CurrentName.IsNone() && !Names.Contains(CurrentName))
		{
			Names.Insert(CurrentName, 0);
		}

		return SNew(NameSelectorPrivate::SNameMenu)
			.Names(MoveTemp(Names))
			.SelectedName(CurrentName)
			.RenamableName(OnNameRenamed.IsBound() ? CurrentName : NAME_None)
			.OnNamePicked(NameSelectorPrivate::SNameMenu::FOnNamePicked::CreateSP(this, &SSubsonicNameSelector::HandleNamePicked))
			.OnNewNameRequested(NameSelectorPrivate::SNameMenu::FOnNewNameRequested::CreateSP(this, &SSubsonicNameSelector::BeginNewName))
			.OnRenameRequested(FSimpleDelegate::CreateSP(this, &SSubsonicNameSelector::BeginRename));
	}

	void SSubsonicNameSelector::BeginNewName(const FText& SeedText)
	{
		RenamedName = NAME_None;
		BeginTextEntry(SeedText);
	}

	void SSubsonicNameSelector::BeginRename()
	{
		const FName CurrentName = SelectedName.Get(NAME_None);
		if (!CurrentName.IsNone())
		{
			RenamedName = CurrentName;
			BeginTextEntry(FText::FromName(CurrentName));
		}
	}

	void SSubsonicNameSelector::BeginTextEntry(const FText& SeedText)
	{
		NewNameSeed = SeedText;
		NewNameTextBox->SetText(SeedText);
		NewNameTextBox->SetError(FText::GetEmpty());
		bIsEnteringNewName = true;
		FocusNewNameTextBox();
	}

	bool SSubsonicNameSelector::IsRenaming() const
	{
		return bIsEnteringNewName && !RenamedName.IsNone();
	}

	void SSubsonicNameSelector::CancelNewName()
	{
		const bool bHasNameToReturnTo = !SelectedName.Get(NAME_None).IsNone()
			|| (OnGetNames.IsBound() && !OnGetNames.Execute().IsEmpty());
		if (bHasNameToReturnTo)
		{
			bIsEnteringNewName = false;
		}
	}

	EActiveTimerReturnType SSubsonicNameSelector::HandleOpenNameRequest(double CurrentTime, float DeltaTime)
	{
		if (!bIsRequestingName)
		{
			return EActiveTimerReturnType::Stop;
		}

		if (OnGetNames.IsBound() && !OnGetNames.Execute().IsEmpty())
		{
			// Not focused here: the list gives its search box keyboard focus itself.
			ComboButton->SetIsOpen(true, false /* bFocusMenu */);
		}
		else
		{
			BeginNewName(FText::GetEmpty());
		}

		return EActiveTimerReturnType::Stop;
	}

	void SSubsonicNameSelector::HandleMenuOpenChanged(bool bIsOpen)
	{
		if (!bIsOpen && bIsRequestingName)
		{
			RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SSubsonicNameSelector::HandleRequestMenuClosed));
		}
	}

	EActiveTimerReturnType SSubsonicNameSelector::HandleRequestMenuClosed(double CurrentTime, float DeltaTime)
	{
		if (bIsRequestingName && !bIsEnteringNewName)
		{
			DeclineNameRequest();
		}

		return EActiveTimerReturnType::Stop;
	}

	void SSubsonicNameSelector::DeclineNameRequest()
	{
		bIsRequestingName = false;
		OnNameRequestDeclined.ExecuteIfBound();
	}

	void SSubsonicNameSelector::HandleNamePicked(FName Name)
	{
		bIsRequestingName = false;
		OnNameCommitted.ExecuteIfBound(Name);
	}

	bool SSubsonicNameSelector::VerifyNewNameText(const FText& Text, FText& OutError) const
	{
		OutError = IsRenaming()
			? NameTypes::GetRenameError(Text.ToString(), RenamedName, OnGetNames.IsBound() ? OnGetNames.Execute() : TArray<FName>())
			: NameTypes::GetNameError(Text.ToString());
		return OutError.IsEmpty();
	}

	void SSubsonicNameSelector::HandleNewNameTextCommitted(const FText& Text, ETextCommit::Type CommitType)
	{
		// Hiding the text box moves focus off it, which commits a second time.
		if (!bIsEnteringNewName)
		{
			return;
		}

		// Escape gives no name, and neither does losing focus, by whatever cause, with the text the box came up with:
		// the seed alone is a suggestion, which Enter takes.
		const bool bIsUntouchedSeed = CommitType != ETextCommit::OnEnter && Text.EqualTo(NewNameSeed);
		const bool bGivesNoName = CommitType == ETextCommit::OnCleared || bIsUntouchedSeed;
		const FName NewName = bGivesNoName ? NAME_None : NameTypes::ParseName(Text.ToString());

		if (IsRenaming())
		{
			const FName OldName = RenamedName;
			RenamedName = NAME_None;
			bIsEnteringNewName = false;

			// The old name, spelled as it was, renames nothing; another spelling of it corrects every action's display.
			if (!NewName.IsNone() && !NewName.IsEqual(OldName, ENameCase::CaseSensitive))
			{
				OnNameRenamed.ExecuteIfBound(OldName, NewName);
			}
			return;
		}

		if (NewName.IsNone())
		{
			CancelNewName();
			if (bIsRequestingName)
			{
				DeclineNameRequest();
			}
			return;
		}

		bIsEnteringNewName = false;
		bIsRequestingName = false;
		OnNameCommitted.ExecuteIfBound(NewName);
	}

	FReply SSubsonicNameSelector::HandleNewNameKeyDown(const FGeometry& MyGeometry, const FKeyEvent& KeyEvent)
	{
		// The text box commits Escape only for text that can be a name, which would keep a name it refuses in the box.
		if (KeyEvent.GetKey() == EKeys::Escape && bIsEnteringNewName)
		{
			HandleNewNameTextCommitted(FText::GetEmpty(), ETextCommit::OnCleared);
			return FReply::Handled();
		}

		return FReply::Unhandled();
	}

	void SSubsonicNameSelector::FocusNewNameTextBox()
	{
		NumFocusAttempts = 0;
		RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SSubsonicNameSelector::HandleFocusNewNameTextBox));
	}

	EActiveTimerReturnType SSubsonicNameSelector::HandleFocusNewNameTextBox(double CurrentTime, float DeltaTime)
	{
		if (!bIsEnteringNewName || !NewNameTextBox.IsValid())
		{
			return EActiveTimerReturnType::Stop;
		}

		FSlateApplication::Get().SetKeyboardFocus(NewNameTextBox, EFocusCause::SetDirectly);
		if (NewNameTextBox->HasKeyboardFocus() || ++NumFocusAttempts >= NameSelectorPrivate::MaxFocusAttempts)
		{
			return EActiveTimerReturnType::Stop;
		}

		return EActiveTimerReturnType::Continue;
	}

	int32 SSubsonicNameSelector::GetActiveModeIndex() const
	{
		return bIsEnteringNewName ? 1 : 0;
	}

	FText SSubsonicNameSelector::GetSelectedNameText() const
	{
		const FName CurrentName = SelectedName.Get(NAME_None);
		return CurrentName.IsNone() ? LOCTEXT("NoName", "Select name...") : FText::FromName(CurrentName);
	}

	FSlateColor SSubsonicNameSelector::GetSelectedNameColor() const
	{
		return SelectedName.Get(NAME_None).IsNone() ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground();
	}

	FText SSubsonicNameSelector::GetNewNameHintText() const
	{
		if (IsRenaming())
		{
			return FText::Format(LOCTEXT("RenameHint", "New name for {0}"), FText::FromName(RenamedName));
		}

		return NameType.IsNone()
			? LOCTEXT("NewNameHint", "New name")
			: FText::Format(LOCTEXT("NewNameTypedHint", "New {0} name"), NameTypes::GetDisplayName(NameType));
	}

	FText SSubsonicNameSelector::GetToolTipText() const
	{
		if (IsRenaming())
		{
			return FText::Format(
				LOCTEXT("RenameTextToolTip", "Renames {0} on every action in this collection that uses it. Referenced collections keep it."),
				FText::FromName(RenamedName));
		}

		if (NameType.IsNone())
		{
			return LOCTEXT("NameToolTip", "The name of the data this action addresses. Actions that share a name share the data.");
		}

		return FText::Format(
			LOCTEXT("NameTypedToolTip", "The name of the {0} this action addresses. Actions that share a name share one {0}."),
			NameTypes::GetDisplayName(NameType));
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
