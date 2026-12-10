// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SSubsonicAudioHandleSelector.h"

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
#include "SubsonicAudioHandleTypes.h"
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

#define LOCTEXT_NAMESPACE "SubsonicAudioHandleSelector"


namespace UE::Subsonic::Editor
{
	namespace AudioHandleSelectorPrivate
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
			using FOnGetHandleDescription = SSubsonicAudioHandleSelector::FOnGetHandleDescription;

			SLATE_BEGIN_ARGS(SNameMenu)
			{ }
				SLATE_ARGUMENT(TArray<FName>, Names)

				// The name to highlight while there is no search.
				SLATE_ARGUMENT(FName, SelectedName)

				// The name the Rename entry offers to rename. NAME_None leaves the entry out.
				SLATE_ARGUMENT(FName, RenamableName)

				// The handle type as the user reads it, such as "Sound", which words the menu's texts. Empty text
				// words them as audio objects.
				SLATE_ARGUMENT(FText, TypeName)

				SLATE_EVENT(FOnNamePicked, OnNamePicked)

				SLATE_EVENT(FOnNewNameRequested, OnNewNameRequested)

				SLATE_EVENT(FSimpleDelegate, OnRenameRequested)

				// The tooltip of each listed name.
				SLATE_EVENT(FOnGetHandleDescription, OnGetHandleDescription)
			SLATE_END_ARGS()

			void Construct(const FArguments& InArgs)
			{
				SelectedName = InArgs._SelectedName;
				TypeName = InArgs._TypeName;
				OnNamePicked = InArgs._OnNamePicked;
				OnNewNameRequested = InArgs._OnNewNameRequested;
				OnRenameRequested = InArgs._OnRenameRequested;
				OnGetHandleDescription = InArgs._OnGetHandleDescription;

				for (const FName Name : InArgs._Names)
				{
					AllItems.Add(MakeShared<FName>(Name));
				}

				// Filtered at each keystroke, so Enter never picks a name the list showed for an earlier search.
				SAssignNew(SearchBox, SSearchBox)
					.HintText(LOCTEXT("SearchHint", "Search"))
					.DelayChangeNotificationsWhileTyping(false)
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
											.Text(GetNewEntryText())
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
								.ToolTipText(GetRenameEntryToolTip())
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
										.Text(FText::Format(LOCTEXT("RenameHandle", "Rename \"{0}\"..."), FText::FromName(InArgs._RenamableName)))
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
				.ToolTipText(OnGetHandleDescription.IsBound() ? OnGetHandleDescription.Execute(*Item) : FText::GetEmpty())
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
				if (TypeName.IsEmpty())
				{
					return FilterText.IsEmptyOrWhitespace()
						? LOCTEXT("NoNames", "No audio objects yet")
						: LOCTEXT("NoMatchingNames", "No matching audio objects");
				}

				return FilterText.IsEmptyOrWhitespace()
					? FText::Format(LOCTEXT("NoNamesOfType", "No {0} in this collection yet"), TypeName)
					: FText::Format(LOCTEXT("NoMatchingNamesOfType", "No {0} matches"), TypeName);
			}

			FText GetNewEntryText() const
			{
				return TypeName.IsEmpty() ? LOCTEXT("NewName", "New Audio Object...") : FText::Format(LOCTEXT("NewNameOfType", "New {0}..."), TypeName);
			}

			FText GetRenameEntryToolTip() const
			{
				return TypeName.IsEmpty()
					? LOCTEXT("RenameToolTip", "Renames this audio object on every action in this collection that uses it (does not update referenced collection identifiers, only local ones).")
					: FText::Format(LOCTEXT("RenameToolTipOfType", "Renames this {0} on every action in this collection that uses it (does not update referenced collection identifiers, only local ones)."), TypeName);
			}

			FOnNamePicked OnNamePicked;
			FOnNewNameRequested OnNewNameRequested;
			FSimpleDelegate OnRenameRequested;
			FOnGetHandleDescription OnGetHandleDescription;
			FName SelectedName;
			FText FilterText;
			FText TypeName;

			// Every name offered, then those the search leaves.
			TArray<FNameItemPtr> AllItems;
			TArray<FNameItemPtr> ShownItems;

			TSharedPtr<SSearchBox> SearchBox;
			TSharedPtr<SListView<FNameItemPtr>> ListView;
		};
	} // namespace AudioHandleSelectorPrivate

	void SSubsonicAudioHandleSelector::Construct(const FArguments& InArgs)
	{
		using namespace AudioHandleSelectorPrivate;

		HandleType = InArgs._HandleType;
		SelectedName = InArgs._SelectedName;
		OnGetNames = InArgs._OnGetNames;
		OnNameCommitted = InArgs._OnNameCommitted;
		OnNameRequestDeclined = InArgs._OnNameRequestDeclined;
		OnNameRenamed = InArgs._OnNameRenamed;
		OnCanRenameName = InArgs._OnCanRenameName;
		OnGetNameError = InArgs._OnGetNameError;
		OnGetHandleDescription = InArgs._OnGetHandleDescription;
		bIsRequestingName = InArgs._bRequestName;

		// Styled as the combo box the Event Tree's action type picker uses.
		const FComboBoxStyle& ComboBoxStyle = FAppStyle::Get().GetWidgetStyle<FComboBoxStyle>("ComboBox");

		ChildSlot
		[
			SNew(SBox)
			.MinDesiredWidth(MinSelectorWidth)
			[
				SNew(SWidgetSwitcher)
				.WidgetIndex(this, &SSubsonicAudioHandleSelector::GetActiveModeIndex)
				+ SWidgetSwitcher::Slot()
				[
					SAssignNew(ComboButton, SComboButton)
					.ComboButtonStyle(&ComboBoxStyle.ComboButtonStyle)
					.ContentPadding(ComboBoxStyle.ContentPadding)
					.ToolTipText(this, &SSubsonicAudioHandleSelector::GetToolTipText)
					.OnGetMenuContent(this, &SSubsonicAudioHandleSelector::BuildMenuContent)
					.OnMenuOpenChanged(this, &SSubsonicAudioHandleSelector::HandleMenuOpenChanged)
					.ButtonContent()
					[
						SNew(STextBlock)
						.Text(this, &SSubsonicAudioHandleSelector::GetSelectedNameText)
						.ColorAndOpacity(this, &SSubsonicAudioHandleSelector::GetSelectedNameColor)
						.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					]
				]
				+ SWidgetSwitcher::Slot()
				[
					SAssignNew(NewNameTextBox, SEditableTextBox)
					.HintText(this, &SSubsonicAudioHandleSelector::GetNewNameHintText)
					.ToolTipText(this, &SSubsonicAudioHandleSelector::GetToolTipText)
					.SelectAllTextWhenFocused(this, &SSubsonicAudioHandleSelector::ShouldSelectAllText)
					.OnKeyDownHandler(this, &SSubsonicAudioHandleSelector::HandleNewNameKeyDown)
					.OnVerifyTextChanged(this, &SSubsonicAudioHandleSelector::VerifyNewNameText)
					.OnTextCommitted(this, &SSubsonicAudioHandleSelector::HandleNewNameTextCommitted)
				]
			]
		];

		if (bIsRequestingName)
		{
			RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SSubsonicAudioHandleSelector::HandleOpenNameRequest));
		}
	}

	TSharedRef<SWidget> SSubsonicAudioHandleSelector::BuildMenuContent()
	{
		TArray<FName> Names = OnGetNames.IsBound() ? OnGetNames.Execute() : TArray<FName>();

		// The selected name is always among the choices, even when its owner has not stored it where the list looks.
		const FName CurrentName = SelectedName.Get(NAME_None);
		if (!CurrentName.IsNone() && !Names.Contains(CurrentName))
		{
			Names.Insert(CurrentName, 0);
		}

		const bool bCanRename = OnNameRenamed.IsBound() && (!OnCanRenameName.IsBound() || OnCanRenameName.Execute(CurrentName));
		return SNew(AudioHandleSelectorPrivate::SNameMenu)
			.Names(MoveTemp(Names))
			.SelectedName(CurrentName)
			.RenamableName(bCanRename ? CurrentName : NAME_None)
			.TypeName(AudioHandleTypes::GetDisplayName(HandleType))
			.OnNamePicked(AudioHandleSelectorPrivate::SNameMenu::FOnNamePicked::CreateSP(this, &SSubsonicAudioHandleSelector::HandleNamePicked))
			.OnNewNameRequested(AudioHandleSelectorPrivate::SNameMenu::FOnNewNameRequested::CreateSP(this, &SSubsonicAudioHandleSelector::BeginNewName))
			.OnRenameRequested(FSimpleDelegate::CreateSP(this, &SSubsonicAudioHandleSelector::BeginRename))
			.OnGetHandleDescription(OnGetHandleDescription);
	}

	void SSubsonicAudioHandleSelector::BeginNewName(const FText& SeedText)
	{
		RenamedName = NAME_None;

		// With nothing typed and nothing to choose, the box suggests a name for the user to keep or type over.
		const FName DefaultName = SeedText.IsEmptyOrWhitespace() && !HasNamesToList() ? MakeDefaultName() : NAME_None;
		const bool bIsDefaultName = !DefaultName.IsNone();
		BeginTextEntry(bIsDefaultName ? FText::FromName(DefaultName) : SeedText, bIsDefaultName);
	}

	void SSubsonicAudioHandleSelector::BeginRename()
	{
		const FName CurrentName = SelectedName.Get(NAME_None);
		if (!CurrentName.IsNone())
		{
			RenamedName = CurrentName;
			BeginTextEntry(FText::FromName(CurrentName), false /* bIsDefaultName */);
		}
	}

	void SSubsonicAudioHandleSelector::BeginTextEntry(const FText& SeedText, bool bIsDefaultName)
	{
		NewNameSeed = SeedText;
		bIsSeedDefaultName = bIsDefaultName;
		NewNameTextBox->SetText(SeedText);
		NewNameTextBox->SetError(FText::GetEmpty());
		bIsEnteringNewName = true;
		FocusNewNameTextBox();
	}

	bool SSubsonicAudioHandleSelector::HasNamesToList() const
	{
		return !SelectedName.Get(NAME_None).IsNone() || (OnGetNames.IsBound() && !OnGetNames.Execute().IsEmpty());
	}

	FName SSubsonicAudioHandleSelector::MakeDefaultName() const
	{
		if (!HandleType)
		{
			return NAME_None;
		}

		return AudioHandleTypes::MakeDefaultName(*HandleType, [this](FName Candidate)
		{
			FText Error;
			return VerifyNewNameText(FText::FromName(Candidate), Error);
		});
	}

	bool SSubsonicAudioHandleSelector::IsRenaming() const
	{
		return bIsEnteringNewName && !RenamedName.IsNone();
	}

	bool SSubsonicAudioHandleSelector::ShouldSelectAllText() const
	{
		return IsRenaming() || (bIsEnteringNewName && bIsSeedDefaultName);
	}

	void SSubsonicAudioHandleSelector::CancelNewName()
	{
		if (HasNamesToList())
		{
			bIsEnteringNewName = false;
			return;
		}

		// The box stays up, emptied, so that losing focus later gives no name either.
		NewNameSeed = FText::GetEmpty();
		bIsSeedDefaultName = false;
		NewNameTextBox->SetText(FText::GetEmpty());
	}

	EActiveTimerReturnType SSubsonicAudioHandleSelector::HandleOpenNameRequest(double CurrentTime, float DeltaTime)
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

	void SSubsonicAudioHandleSelector::HandleMenuOpenChanged(bool bIsOpen)
	{
		if (!bIsOpen && bIsRequestingName)
		{
			RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SSubsonicAudioHandleSelector::HandleRequestMenuClosed));
		}
	}

	EActiveTimerReturnType SSubsonicAudioHandleSelector::HandleRequestMenuClosed(double CurrentTime, float DeltaTime)
	{
		if (bIsRequestingName && !bIsEnteringNewName)
		{
			DeclineNameRequest();
		}

		return EActiveTimerReturnType::Stop;
	}

	void SSubsonicAudioHandleSelector::DeclineNameRequest()
	{
		bIsRequestingName = false;
		OnNameRequestDeclined.ExecuteIfBound();
	}

	void SSubsonicAudioHandleSelector::HandleNamePicked(FName Name)
	{
		bIsRequestingName = false;
		OnNameCommitted.ExecuteIfBound(Name);
	}

	bool SSubsonicAudioHandleSelector::VerifyNewNameText(const FText& Text, FText& OutError) const
	{
		OutError = OnGetNameError.IsBound()
			? OnGetNameError.Execute(Text.ToString(), IsRenaming() ? RenamedName : NAME_None)
			: AudioHandleTypes::GetNameError(Text.ToString());
		return OutError.IsEmpty();
	}

	void SSubsonicAudioHandleSelector::HandleNewNameTextCommitted(const FText& Text, ETextCommit::Type CommitType)
	{
		// Hiding the text box moves focus off it, which commits a second time.
		if (!bIsEnteringNewName)
		{
			return;
		}

		// Escape gives no name, and neither does losing focus, by whatever cause, with the text the box came up with:
		// the seed alone is a suggestion, which Enter takes. A default name is the exception: the box shows it as the
		// name, so moving focus away keeps it.
		const bool bIsUntouchedSeed = CommitType != ETextCommit::OnEnter && !bIsSeedDefaultName && Text.EqualTo(NewNameSeed);
		const bool bGivesNoName = CommitType == ETextCommit::OnCleared || bIsUntouchedSeed;
		const FName NewName = bGivesNoName ? NAME_None : AudioHandleTypes::ParseName(Text.ToString());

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

	FReply SSubsonicAudioHandleSelector::HandleNewNameKeyDown(const FGeometry& MyGeometry, const FKeyEvent& KeyEvent)
	{
		// The text box commits Escape only for text that can be a name, which would keep a name it refuses in the box.
		if (KeyEvent.GetKey() == EKeys::Escape && bIsEnteringNewName)
		{
			HandleNewNameTextCommitted(FText::GetEmpty(), ETextCommit::OnCleared);
			return FReply::Handled();
		}

		return FReply::Unhandled();
	}

	void SSubsonicAudioHandleSelector::FocusNewNameTextBox()
	{
		NumFocusAttempts = 0;
		RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SSubsonicAudioHandleSelector::HandleFocusNewNameTextBox));
	}

	EActiveTimerReturnType SSubsonicAudioHandleSelector::HandleFocusNewNameTextBox(double CurrentTime, float DeltaTime)
	{
		if (!bIsEnteringNewName || !NewNameTextBox.IsValid())
		{
			return EActiveTimerReturnType::Stop;
		}

		FSlateApplication::Get().SetKeyboardFocus(NewNameTextBox, EFocusCause::SetDirectly);
		if (NewNameTextBox->HasKeyboardFocus() || ++NumFocusAttempts >= AudioHandleSelectorPrivate::MaxFocusAttempts)
		{
			return EActiveTimerReturnType::Stop;
		}

		return EActiveTimerReturnType::Continue;
	}

	int32 SSubsonicAudioHandleSelector::GetActiveModeIndex() const
	{
		return bIsEnteringNewName ? 1 : 0;
	}

	FText SSubsonicAudioHandleSelector::GetSelectedNameText() const
	{
		const FName CurrentName = SelectedName.Get(NAME_None);
		if (!CurrentName.IsNone())
		{
			return FText::FromName(CurrentName);
		}

		return HandleType
			? FText::Format(LOCTEXT("NoNameOfType", "Select {0}..."), AudioHandleTypes::GetDisplayName(HandleType))
			: LOCTEXT("NoName", "Select audio object...");
	}

	FSlateColor SSubsonicAudioHandleSelector::GetSelectedNameColor() const
	{
		return SelectedName.Get(NAME_None).IsNone() ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground();
	}

	FText SSubsonicAudioHandleSelector::GetNewNameHintText() const
	{
		if (IsRenaming())
		{
			return FText::Format(LOCTEXT("RenameHint", "New name for {0}"), FText::FromName(RenamedName));
		}

		return !HandleType
			? LOCTEXT("NewNameHint", "New name")
			: FText::Format(LOCTEXT("NewHandleTypedHint", "New {0} name"), AudioHandleTypes::GetDisplayName(HandleType));
	}

	FText SSubsonicAudioHandleSelector::GetToolTipText() const
	{
		if (IsRenaming())
		{
			return FText::Format(
				LOCTEXT("RenameTextToolTip", "Renames {0} for every action in this collection that uses it. Other collections keep the old name."),
				FText::FromName(RenamedName));
		}

		const FName CurrentName = SelectedName.Get(NAME_None);
		if (!bIsEnteringNewName && !CurrentName.IsNone() && OnGetHandleDescription.IsBound())
		{
			FText Description = OnGetHandleDescription.Execute(CurrentName);
			if (!Description.IsEmpty())
			{
				return Description;
			}
		}

		if (!HandleType)
		{
			return LOCTEXT("NameToolTip", "The audio object this action addresses. Actions that share an audio object share its data.");
		}

		return FText::Format(
			LOCTEXT("HandleTypedToolTip", "The {0} this action addresses. Actions that address the same {0} share it."),
			AudioHandleTypes::GetDisplayName(HandleType));
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
