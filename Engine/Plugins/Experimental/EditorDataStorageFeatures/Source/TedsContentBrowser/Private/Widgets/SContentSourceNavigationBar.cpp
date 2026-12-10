// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SContentSourceNavigationBar.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Input/SSuggestionTextBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Navigation/SBreadcrumbTrail.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "ContentSourceNavigationBar"

// A copy of SNavigationBar of the Content Browser module, which keeps it private. The changes:
// - the names, the namespace, the LOCTEXT namespace and the delegate declarations
// - no second '/' on Tab after a path which ends with '/'
// - the history which cancels the pending suggestions, and the suggestion timer stopped on a commit, a pick and Up or Down
// - the path text box which shows when the user types in the history, and Escape which hides it
// - no suggestions for the path which the text box shows when an edit starts
// - HandleTextChanged reads EditTextVisibility, the list scrolls to the first and the last entry, and control characters
//   in the history are skipped
// - the invalidation traits
namespace TedsContentBrowser::Private
{
struct FNavigationCrumb
{
	FString Path;
	bool bHasChildren; // Whether to show the > button next to this location allowing navigation to children
};

// Category of list view item to choose an icon
enum class ELocationSource
{
	History,
	Suggestion
};

// Type for list view control
struct FLocationItem
{
	FText DisplayPath;
	FString Path;
	ELocationSource Source;
};

class SLocationListView : public SListView<TSharedPtr<FLocationItem>>
{
public:
	SLATE_BEGIN_ARGS(SLocationListView)
		{}
		SLATE_EVENT(FOnGenerateRow, OnGenerateRow)
		SLATE_EVENT(FOnSelectionChanged, OnSelectionChanged)
		SLATE_EVENT(FOnKeyDown, OnKeyDownHandler)
		SLATE_EVENT(FOnKeyChar, OnKeyCharHandler)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		OnKeyCharHandler = InArgs._OnKeyCharHandler;
		using SSuper = SListView<TSharedPtr<FLocationItem>>;
		SSuper::Construct(SSuper::FArguments()
			.ListItemsSource(&Items)
			.SelectionMode(ESelectionMode::Single)
			.OnGenerateRow(InArgs._OnGenerateRow)
			.OnSelectionChanged(InArgs._OnSelectionChanged)
			.OnKeyDownHandler(InArgs._OnKeyDownHandler)
		);
	}

	// Forward typing events to the navigation bar so that focus can be moved back to the editable text box 
	FReply OnKeyChar(const FGeometry& MyGeometry, const FCharacterEvent& InCharacterEvent) override
	{
		if (OnKeyCharHandler.IsBound())
		{
			return OnKeyCharHandler.Execute(MyGeometry, InCharacterEvent);
		}
		return FReply::Unhandled();
	}
	
	void SetItems(TArray<FNavigationBarComboOption> InItems, ELocationSource InSource)
	{
		RequestListRefresh();
		ClearSelection();
		Items.Reset(InItems.Num());
		for (FNavigationBarComboOption& Item : InItems)
		{
			Items.Emplace(MakeShared<FLocationItem>(FLocationItem{ MoveTemp(Item.DisplayPath), MoveTemp(Item.Path), InSource }));
		}
	}
	
	FReply NavigateToFirst()
	{
		if (Items.Num() > 0)
		{
			SetSelection(Items[0], ESelectInfo::OnNavigation);
			RequestScrollIntoView(Items[0]);
			return FReply::Handled().SetUserFocus(AsShared(), EFocusCause::SetDirectly);
		}
		return FReply::Handled();
	}
	FReply NavigateToLast()
	{
		if (Items.Num() > 0)
		{
			SetSelection(Items.Last(), ESelectInfo::OnNavigation);
			RequestScrollIntoView(Items.Last());
			return FReply::Handled().SetUserFocus(AsShared(), EFocusCause::SetDirectly);
		}
		return FReply::Handled();
	}
	
protected:
	FOnKeyChar OnKeyCharHandler;
	TArray<TSharedPtr<FLocationItem>> Items;
};
}

template <>
struct TWidgetTypeTraits<TedsContentBrowser::Private::SLocationListView>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

namespace TedsContentBrowser::Private
{
FNavigationBarComboOption::FNavigationBarComboOption(const FText& InDisplayPath, const FString& InPath)
	: DisplayPath(InDisplayPath)
	, Path(InPath)
{
}

void SContentSourceNavigationBar::Construct(const FArguments& InArgs)
{
	OnGetComboOptions = InArgs._GetComboOptions;
	OnCompletePrefix = InArgs._OnCompletePrefix;
	OnNavigateToPath = InArgs._OnNavigateToPath;
	OnGetEditPathAsText = InArgs._OnGetEditPathAsText;
	FSlateApplication::Get().OnFocusChanging().AddSP(this, &SContentSourceNavigationBar::HandleFocusChanging);
	OnPathClicked = InArgs._OnPathClicked;
	OnGetPathMenuContent = InArgs._GetPathMenuContent;

	ComboBoxStyle = InArgs._ComboBoxStyle;
	TextBoxStyle = InArgs._TextBoxStyle;
	TableRowStyle = InArgs._ItemStyle;
	bShowMenuBackground = false;
	
	const ISlateStyle& StyleSet = FAppStyle::Get();
	SuggestionIcon = StyleSet.GetBrush("Icons.Search");
	HistoryIcon = StyleSet.GetBrush("Icons.Recent");

	SComboButton::Construct(SComboButton::FArguments()
		.ComboButtonStyle(&ComboBoxStyle->ComboButtonStyle)
		.ButtonStyle(&ComboBoxStyle->ComboButtonStyle.ButtonStyle)
		.ContentPadding(ComboBoxStyle->ContentPadding)
		.ButtonContent()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Fill)
			[
				SNew(SOverlay)
				// Breadcrumb trail aligned to left in combo box
				+ SOverlay::Slot()
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				[
					// Invisible button under visible controls to handle clicking in blank space
					SNew(SButton)
					.OnClicked(this, &SContentSourceNavigationBar::HandleBlankSpaceClicked)	
					.ButtonStyle( FAppStyle::Get(), "NoBorder" )
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.HAlign(HAlign_Fill)
						.VAlign(VAlign_Fill)
						.FillWidth(1.0f)
						[
							SAssignNew(BreadcrumbBar, SBreadcrumbTrail<FNavigationCrumb>)
							.Visibility(this, &SContentSourceNavigationBar::GetNonEditVisibility)
							.TextStyle(InArgs._BreadcrumbTextStyle)
							.ButtonStyle(InArgs._BreadcrumbButtonStyle)
							.ButtonContentPadding(InArgs._BreadcrumbButtonContentPadding)
							.DelimiterImage(InArgs._BreadcrumbDelimiterImage)
							.OnCrumbClicked(this, &SContentSourceNavigationBar::HandleCrumbClicked)
							.HasCrumbMenuContent(this, &SContentSourceNavigationBar::HandleHasCrumbMenuContent)
							.GetCrumbMenuContent(this, &SContentSourceNavigationBar::HandleGetCrumbMenuContent)
						]
						// Spacer to allow some blank space to enter edit mode always
						+ SHorizontalBox::Slot()
						.HAlign(HAlign_Right)
						.VAlign(VAlign_Fill)
						.AutoWidth()
						[
							SNew(SImage)
							.Image(FAppStyle::GetNoBrush())
							.DesiredSizeOverride(FVector2D(10.0f, 1.0f))
						]
					]
				]
				// Editable text box taking up all space
				+ SOverlay::Slot()
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Center)
				[
					SAssignNew( EditableText, SEditableText )
					.Visibility(this, &SContentSourceNavigationBar::GetEditTextVisibility)
					.OnTextCommitted(this, &SContentSourceNavigationBar::HandleTextCommitted)
					.OnTextChanged(this, &SContentSourceNavigationBar::HandleTextChanged)
					.SelectAllTextWhenFocused(true) 
					.ClearKeyboardFocusOnCommit(true)
					.OnKeyDownHandler(this, &SContentSourceNavigationBar::HandleEditableTextKeyDown)
				]
			]
		]
		.MenuContent()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.Padding(StyleSet.GetMargin("Menu.Heading.Padding"))
			.AutoHeight()
			[
				// This matches multibox heading control, it could be refactored to use that (or a shared control)
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				.AutoWidth()
				[
					SNew(STextBlock)
					.Text(this, &SContentSourceNavigationBar::GetPopupHeading)
					.TextStyle(&StyleSet, "Menu.Heading")
				]
				+ SHorizontalBox::Slot()
				.Padding(FMargin(14.f, 0.f, 0.f, 0.f))
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Fill)
				[
					SNew(SSeparator)
					.Orientation(Orient_Horizontal)
					.Thickness(1.0f)
					.SeparatorImage(StyleSet.GetBrush("Menu.Separator"))
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.MaxHeight(300.0f)
			.Padding(2.0f,2.0f)
			[
				SAssignNew(ComboListView, SLocationListView)
				.OnGenerateRow(this, &SContentSourceNavigationBar::HandleGenerateComboRow)
				.OnSelectionChanged(this, &SContentSourceNavigationBar::HandleComboSelectionChanged)
				.OnKeyDownHandler(this, &SContentSourceNavigationBar::HandleComboKeyDown)
				.OnKeyCharHandler(this, &SContentSourceNavigationBar::HandleComboKeyChar)
			]
		]
	);

	BreadcrumbBar->ScrollToEnd();
	ComboListView->SetBackgroundBrush(FStyleDefaults::GetNoBrush());
	EditableText->SetTextBlockStyle(&TextBoxStyle->TextStyle);
	SetMenuContentWidgetToFocus(ComboListView);
}

void SContentSourceNavigationBar::ClearPaths()
{
	BreadcrumbBar->ClearCrumbs();
}

void SContentSourceNavigationBar::PushPath(const FText& ElementText, const FString& FullPath, bool bHasChildren)
{
	BreadcrumbBar->PushCrumb(ElementText, FNavigationCrumb{FullPath, bHasChildren});	
	BreadcrumbBar->ScrollToEnd();
}

void SContentSourceNavigationBar::HandleCrumbClicked(const FNavigationCrumb& Crumb)
{
	OnPathClicked.ExecuteIfBound(Crumb.Path);
}

bool SContentSourceNavigationBar::HandleHasCrumbMenuContent(const FNavigationCrumb& Crumb)
{
	return Crumb.bHasChildren;
}

TSharedRef<SWidget> SContentSourceNavigationBar::HandleGetCrumbMenuContent(const FNavigationCrumb& Crumb)
{
	if (OnGetPathMenuContent.IsBound())
	{
		return OnGetPathMenuContent.Execute(Crumb.Path);
	}
	return SNullWidget::NullWidget;
}

bool SContentSourceNavigationBar::SupportsKeyboardFocus() const 
{
	return bIsFocusable;
}

void SContentSourceNavigationBar::HandleFocusChanging(
	const FFocusEvent& FocusEvent,
	const FWeakWidgetPath& PreviousFocusPath,
	const TSharedPtr<SWidget>& PreviousFocusedWidget,
	const FWidgetPath& NewWidgetPath,
	const TSharedPtr<SWidget>& NewFocusedWidget)
{
	// The global event, as OnFocusChanging of the bar runs only for a focus path with the bar, which a move from the suggestions to
	// another widget does not have. A menu of the window of the bar keeps the editing, such as the suggestions and the context menu of
	// the text box, which take the focus. A menu of another widget of that window keeps it too, as the window of the context menu
	// of the text box holds no widget of the bar. The next click outside the bar or Escape ends the editing
	if (!EditTextVisibility.IsVisible() || NewWidgetPath.ContainsWidget(this))
	{
		return;
	}
	const TSharedPtr<SWindow> BarWindow = FSlateApplication::Get().FindWidgetWindow(AsShared());
	bool bIsInMenuOfBar = false;
	for (TSharedPtr<SWindow> Window = NewWidgetPath.IsValid() ? NewWidgetPath.GetWindow().ToSharedPtr() : nullptr;
		Window && !Window->IsRegularWindow() && !bIsInMenuOfBar;
		Window = Window->GetParentWindow())
	{
		bIsInMenuOfBar = Window->GetParentWindow() == BarWindow;
	}
	if (!bIsInMenuOfBar)
	{
		StopEditingPath();
	}
}

FReply SContentSourceNavigationBar::OnButtonClicked()
{
	GenerateHistoryOptions();
	return SComboButton::OnButtonClicked();
}

void SContentSourceNavigationBar::GenerateHistoryOptions()
{
	CancelCompletionTimer();
	PopupHeading = LOCTEXT("NavigationBar.HistoryHeader", "HISTORY");
	TArray<FNavigationBarComboOption> Options;
	if (OnGetComboOptions.IsBound())
	{
		Options = OnGetComboOptions.Execute();
	}
	ComboListView->SetItems(MoveTemp(Options), ELocationSource::History);
}

void SContentSourceNavigationBar::GenerateCompletionOptions(const FString& Prefix)
{
	PopupHeading = LOCTEXT("NavigationBar.SuggestionsHeader", "SUGGESTIONS"); 
	TArray<FNavigationBarComboOption> Options;
	if (OnCompletePrefix.IsBound())
	{
		Options = OnCompletePrefix.Execute(Prefix);
	}
	ComboListView->SetItems(MoveTemp(Options), ELocationSource::Suggestion);
}

FReply SContentSourceNavigationBar::HandleBlankSpaceClicked()
{
	StartEditingPath();
	return FReply::Handled();
}

FReply SContentSourceNavigationBar::HandleComboKeyChar(const FGeometry& MyGeometry, const FCharacterEvent& InCharEvent)
{
	// A control character, such as the Backspace key or a Ctrl shortcut, is no character of a path
	if (FChar::IsControl(InCharEvent.GetCharacter()))
	{
		return FReply::Unhandled();
	}
	// Add the typed character to the currently suggested suggestion and return focus to the editable text box
	TArray<TSharedPtr<FLocationItem>> SelectedItems = ComboListView->GetSelectedItems();
	if (SelectedItems.Num() != 0)
	{
		FString NewText = SelectedItems[0]->Path;
		NewText += InCharEvent.GetCharacter();
		EditTextVisibility = EVisibility::Visible;
		EditableText->SetText(FText::FromString(NewText));
		EditableText->SetSelectAllTextWhenFocused(false);

		return FReply::Handled().SetUserFocus(EditableText.ToSharedRef());
	}
	return FReply::Unhandled();	
}

FReply SContentSourceNavigationBar::HandleComboKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::Enter)
	{
		// Select (and navigate to) the first selected item on hitting enter
		TArray<TSharedPtr<FLocationItem>> SelectedItems = ComboListView->GetSelectedItems();
		if (SelectedItems.Num() > 0)
		{
			HandleComboSelectionChanged(SelectedItems[0], ESelectInfo::OnKeyPress);

			// Set focus back to navigation box 
			FSlateApplication::Get().ForEachUser([this](FSlateUser& User) 
			{
				TSharedRef<SWidget> ThisRef = this->AsShared();
				if (User.IsWidgetInFocusPath(this->ComboListView))
				{
					User.SetFocus(ThisRef);
				}
			});

			return FReply::Handled();
		}
	}
	else if (InKeyEvent.GetKey() == EKeys::Escape)
	{
		// Close text box and popup when pressing escape
		StopEditingPath();
		return FReply::Handled();
	}
	else if (InKeyEvent.GetKey() == EKeys::Tab)
	{
		// Put current selected item into editable text and move focus back there
		TArray<TSharedPtr<FLocationItem>> SelectedItems = ComboListView->GetSelectedItems();
		if (SelectedItems.Num() > 0)
		{
			const FString& Path = SelectedItems[0]->Path;
			FString NewText = Path.EndsWith(TEXT("/")) ? Path : Path + TEXT("/"); // TODO: Ideally only add slash if this prefix has children itself
			EditTextVisibility = EVisibility::Visible;
			EditableText->SetText(FText::FromString(NewText));
			EditableText->SetSelectAllTextWhenFocused(false);
			return FReply::Handled().SetUserFocus(EditableText.ToSharedRef(), EFocusCause::SetDirectly);
		}
		return FReply::Handled(); // Swallow event to avoid confusion with items being selected or not 
	}

	return FReply::Unhandled();
}

FReply SContentSourceNavigationBar::HandleEditableTextKeyDown(const FGeometry& MyGeometry, const FKeyEvent& KeyEvent)
{
	if (EditableText->HasKeyboardFocus() && KeyEvent.GetKey() == EKeys::Escape)
	{
		// Stop editing and discard when user presses escape 
		StopEditingPath();
		return FReply::Handled().SetUserFocus(AsShared(), EFocusCause::Cleared);
	}

	if (EditableText->HasKeyboardFocus() && KeyEvent.GetKey() == EKeys::Tab)
	{
		// Swallow tab key to prevent moving focus away because Tab is used by the popup if it's focused
		return FReply::Handled();
	}

	bool bUp = KeyEvent.GetKey() == EKeys::Up;
	bool bDown = KeyEvent.GetKey() == EKeys::Down;
	
	if (bUp || bDown)
	{
		// The suggestions are made now, so the timer of the typed text must not make them again and clear the selection. Open
		// suggestions are made again when the timer waited for a newer text
		const bool bHasNewerText = CompletionTimerHandle.IsValid();
		CancelCompletionTimer();
		if (IsOpen() && bHasNewerText)
		{
			GenerateCompletionOptions(EditableText->GetText().ToString());
		}
		if (!IsOpen())
		{
			// Open popup if completions haven't been generated from timer after text edit yet
			GenerateCompletionOptions(EditableText->GetText().ToString());
			SetIsOpen(true, /*bFocusMenu=*/ false);
			return FReply::Handled();
		}
		else 
		{
			// Switch focus from text box to first or last element of popup to start navigation
			if (bUp)
			{
				return ComboListView->NavigateToLast();
			}
			else 
			{
				return ComboListView->NavigateToFirst();
			}
		}
	}

	return FReply::Unhandled();
}

void SContentSourceNavigationBar::StartEditingPath()
{
	// The timer of an earlier edit would open the suggestions of the new text
	CancelCompletionTimer();
	EditTextVisibility = EVisibility::Visible;
	FText Text = FText::GetEmpty();
	if (BreadcrumbBar->HasCrumbs())
	{
		FNavigationCrumb Crumb = BreadcrumbBar->PeekCrumb();
		if (OnGetEditPathAsText.IsBound())
		{
			Text = OnGetEditPathAsText.Execute(Crumb.Path);
		}
	}
	EditableText->SetSelectAllTextWhenFocused(true);
	{
		// The path of the current folder is no typed text, so it opens no suggestions, as in SNavigationBar
		TGuardValue<bool> BlockSuggestions{bNoSuggestionsFromTextChange, true};
		EditableText->SetText(Text);
	}
	FSlateApplication::Get().SetKeyboardFocus(EditableText.ToSharedRef(), EFocusCause::SetDirectly);
}

void SContentSourceNavigationBar::StopEditingPath()
{
	CancelCompletionTimer();
	EditTextVisibility = EVisibility::Hidden;
	SetIsOpen(false, /*bFocusMenu=*/ false);
}

void SContentSourceNavigationBar::CancelCompletionTimer()
{
	if (CompletionTimerHandle.IsValid())
	{
		UnRegisterActiveTimer(CompletionTimerHandle.ToSharedRef());
		CompletionTimerHandle.Reset();
	}
}

void SContentSourceNavigationBar::HandleTextChanged(const FText& NewText)
{
	// EditTextVisibility, as the widget reads its bound visibility only in the next prepass, after a key in the history list shows it
	if (EditTextVisibility.IsVisible() && !bNoSuggestionsFromTextChange)
	{
		CancelCompletionTimer();
		// Generate completion suggestions shortly after user stops typing
		CompletionTimerHandle = RegisterActiveTimer(0.1f, FWidgetActiveTimerDelegate::CreateSP(this, &SContentSourceNavigationBar::HandleUpdateCompletionOptions));
	}
}
	
void SContentSourceNavigationBar::HandleTextCommitted(const FText& InText, ETextCommit::Type CommitType)
{
	switch (CommitType)
	{
		case ETextCommit::Default:
		case ETextCommit::OnCleared:
		case ETextCommit::OnUserMovedFocus:
			return; // Discard changes and don't navigate
	}

	// Stop editing and navigate to new path. The timer of the typed text must not open the suggestions after the navigation
	CancelCompletionTimer();
	EditableText->SetSelectAllTextWhenFocused(true);
	EditTextVisibility = EVisibility::Hidden;
	SetIsOpen(false, /*bFocusMenu=*/ false);
	OnNavigateToPath.ExecuteIfBound(InText.ToString(), /*bIsTypedPath=*/ true);
}

EActiveTimerReturnType SContentSourceNavigationBar::HandleUpdateCompletionOptions(double InCurrentTime, float InDeltaTime)
{
	GenerateCompletionOptions(EditableText->GetText().ToString());
	SetIsOpen(true, /*bFocusMenu=*/ false);
	CompletionTimerHandle = nullptr;
	return EActiveTimerReturnType::Stop; // Never run more than once unless text changes again 
}

TSharedRef<ITableRow> SContentSourceNavigationBar::HandleGenerateComboRow(TSharedPtr<FLocationItem> ForItem, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(STableRow<TSharedPtr<FLocationItem>>, OwnerTable)
		.Padding(ComboBoxStyle->MenuRowPadding)
		.Style(TableRowStyle)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
			.Padding(2.0f, 0.0f)
			.AutoWidth()
			[
				SNew(SImage)
				.Image(GetImageForItem(*ForItem))
			]
			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Left)
			.Padding(2.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(ForItem->DisplayPath)
			]
		];
}

void SContentSourceNavigationBar::HandleComboSelectionChanged(TSharedPtr<FLocationItem> SelectedItem, ESelectInfo::Type SelectInfo)
{
	if (!SelectedItem.IsValid())
	{
		return;
	}

	switch(SelectInfo)
	{
		case ESelectInfo::Direct:
		case ESelectInfo::OnKeyPress:
		case ESelectInfo::OnMouseClick:
			// Stop editing/hide popup and navigate to chosen path
			EditTextVisibility = EVisibility::Hidden;
			CancelCompletionTimer();
			SetIsOpen(false);
			OnNavigateToPath.ExecuteIfBound(SelectedItem->Path, /*bIsTypedPath=*/ false);
			break;
		case ESelectInfo::OnNavigation:
			// Mirror chosen item into text box without moving focus back or triggering new suggestions
			TGuardValue<bool> BlockSuggestions{bNoSuggestionsFromTextChange, true};
			EditableText->SetText(FText::FromString(SelectedItem->Path));
			break;
	}
}

FText SContentSourceNavigationBar::GetPopupHeading() const 
{
	return PopupHeading;
}

const FSlateBrush* SContentSourceNavigationBar::GetImageForItem(const FLocationItem& ForItem) const
{
	switch (ForItem.Source)
	{
		case ELocationSource::History:
			return HistoryIcon;
		case ELocationSource::Suggestion:
		default:
			return SuggestionIcon;
	}
}

EVisibility SContentSourceNavigationBar::GetEditTextVisibility() const
{
	return EditTextVisibility;
}

EVisibility SContentSourceNavigationBar::GetNonEditVisibility() const
{
	if (EditTextVisibility.IsVisible())
	{
		return EVisibility::Hidden;
	}
	else
	{
		return EVisibility::Visible;
	}
}

} // namespace TedsContentBrowser::Private

#undef LOCTEXT_NAMESPACE