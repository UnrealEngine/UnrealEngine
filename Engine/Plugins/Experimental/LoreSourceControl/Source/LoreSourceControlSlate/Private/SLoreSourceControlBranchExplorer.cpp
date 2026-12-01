// Copyright Epic Games, Inc. All Rights Reserved.

#include "SLoreSourceControlBranchExplorer.h"
#include "LoreSourceControlBranchExplorer.h"
#include "LoreSourceControlBranchExplorerHooks.h"
#include "LoreSourceControlModuleMenuBuilder.h"
#include "LoreSourceControlWeb.h"
#include "SLoreSourceControlBranchExplorerRevisionHistory.h"
#include "SLoreSourceControlBranchExplorerRevisionDetails.h"
#include "SLoreSourceControlBranchExplorerSidebar.h"
#include "SWebBrowser.h"
#include "Framework/Application/IMenu.h"
#include "Framework/Application/MenuStack.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Views/STreeView.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "SSearchToggleButton.h"
#include "Widgets/Navigation/SBreadcrumbTrail.h"
#include "Widgets/Notifications/SErrorText.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Dialog/SCustomDialog.h"
#include "Fonts/UnicodeBlockRange.h"
#include "Internationalization/Regex.h"
#include "Brushes/SlateColorBrush.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "RevisionControlStyle/RevisionControlStyle.h"
#include "WebBrowserModule.h"
#include "Misc/CommandLine.h"
#include "IWebBrowserWindow.h"
#include "HAL/IConsoleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogLoreBranchExplorerWindow, Log, All);

#define LOCTEXT_NAMESPACE "SLoreSourceControlBranchExplorer"

namespace BranchExplorerUtil
{

static const FName BranchesColId = "Branches";

/** Bounds of the branch tree panel, the minimum wins when the splitter is too narrow to honour both */
static constexpr float BranchTreeMinWidth = 225.f;
static constexpr float BranchTreeMaxWidthRatio = 1.f / 3.f;

/** Bounds of the revision details panel, the minimum wins when the splitter is too narrow to honour both */
static constexpr float RevisionDetailsMinWidth = 250.f;
static constexpr float RevisionDetailsMaxWidthRatio = 1.f / 2.f;

/** Unicode blocks the editor's font stack has real coverage for, beyond printable ASCII. */
static const EUnicodeBlockRange RenderableBranchNameBlocks[] =
{
	EUnicodeBlockRange::Latin1Supplement,
	EUnicodeBlockRange::LatinExtendedA,
	EUnicodeBlockRange::LatinExtendedB,
	EUnicodeBlockRange::LatinExtendedAdditional,
	EUnicodeBlockRange::GreekAndCoptic,
	EUnicodeBlockRange::Cyrillic,
	EUnicodeBlockRange::CyrillicSupplementary,
	EUnicodeBlockRange::Hiragana,
	EUnicodeBlockRange::Katakana,
	EUnicodeBlockRange::CJKUnifiedIdeographs,
	EUnicodeBlockRange::CJKUnifiedIdeographsExtensionA,
	EUnicodeBlockRange::HangulJamo,
	EUnicodeBlockRange::HangulCompatibilityJamo,
	EUnicodeBlockRange::HangulSyllables,
};

/** Returns whether every character is one the editor can actually draw. */
static bool IsRenderableBranchName(const FString& InString)
{
	for (const TCHAR Char : InString)
	{
		const int32 CharCode = Char;
		if (CharCode >= 0x20 && CharCode <= 0x7E)
		{
			continue;
		}

		bool bIsRenderable = false;
		for (const EUnicodeBlockRange Block : RenderableBranchNameBlocks)
		{
			if (FUnicodeBlockRange::GetUnicodeBlockRange(Block).GetRange().Contains(CharCode))
			{
				bIsRenderable = true;
				break;
			}
		}

		if (!bIsRenderable)
		{
			return false;
		}
	}

	return true;
}

/** Helper to determine the initial URL */
static FString GetInitialURL()
{
#if !UE_BUILD_SHIPPING
	FString InitialURL;
	if (FParse::Value(FCommandLine::Get(), TEXT("-BranchExplorerURL="), InitialURL))
	{
		return InitialURL;
	}
#endif

	return TEXT("lorefs://localhost/index.html");
}

} // namespace BranchExplorerUtil

/** Extra data for the branch crumb; nothing required yet */
struct FBranchCrumb
{
};

enum class EBranchNameValidity
{
	Valid, // The branch name may be used
	Empty, // The branch name is empty
	TooLong, // The branch name is too long
	Invalid // The branch name is using invalid characters
};

/** One of the actions a Branch Selector row's chevron opens */
struct FLoreBranchAction
{
	FText Label;
	/** The reason when disabled */
	FText ToolTip;
	const FSlateBrush* Icon = nullptr;
	bool bIsEnabled = false;
	FSimpleDelegate OnRun;
};

/** A Branch Selector row's actions, moved through with Up, Down, Home and End */
class SLoreBranchActionsMenu : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SLoreBranchActionsMenu) {}
		SLATE_ARGUMENT(TArray<FLoreBranchAction>, Actions)
		/** Left or Escape, going back to the row */
		SLATE_EVENT(FOnClicked, OnBack)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		OnBack = InArgs._OnBack;

		const FSlateColorBrush SelectBrush(FStyleColors::Select);
		ActionButtonStyle = FButtonStyle()
			.SetNormal(SelectBrush)
			.SetHovered(SelectBrush)
			.SetPressed(SelectBrush)
			.SetDisabled(FSlateNoResource())
			.SetNormalForeground(FStyleColors::ForegroundHover)
			.SetHoveredForeground(FStyleColors::ForegroundHover)
			.SetPressedForeground(FStyleColors::ForegroundHover)
			.SetDisabledForeground(FStyleColors::Hover2)
			.SetNormalPadding(FMargin(0.f))
			.SetPressedPadding(FMargin(0.f));

		TSharedRef<SVerticalBox> ActionList = SNew(SVerticalBox);
		for (const FLoreBranchAction& Action : InArgs._Actions)
		{
			const int32 ActionIndex = ActionButtons.Num();
			TSharedRef<SButton> ActionButton = SNew(SButton)
				.ButtonStyle(&ActionButtonStyle)
				.ContentPadding(FMargin(12.f, 0.f))
				.IsEnabled(Action.bIsEnabled)
				.ToolTipText(Action.ToolTip)
				// Focus is set directly, which draws no focus rectangle, so focus highlights the action as hovering does
				.ButtonColorAndOpacity_Lambda([this, ActionIndex]()
					{
						const TSharedRef<SButton>& Button = ActionButtons[ActionIndex];
						return FSlateColor(Button->IsEnabled() && (Button->IsHovered() || Button->HasKeyboardFocus()) ? FLinearColor::White : FLinearColor::Transparent);
					})
				.OnClicked_Lambda([OnRun = Action.OnRun]()
					{
						OnRun.ExecuteIfBound();
						return FReply::Handled();
					})
				[
					SNew(SBox)
					.HeightOverride(24.f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(0.f, 0.f, 8.f, 0.f)
						[
							SNew(SImage)
							.Image(Action.Icon)
							.DesiredSizeOverride(FVector2D(CoreStyleConstants::Icon16x16))
							.ColorAndOpacity(FSlateColor::UseForeground())
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text(Action.Label)
							.ColorAndOpacity(FSlateColor::UseForeground())
						]
					]
				];

			ActionButtons.Add(ActionButton);
			ActionList->AddSlot()
			.AutoHeight()
			[
				ActionButton
			];
		}

		ChildSlot
		[
			SNew(SBorder)
			.BorderImage(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("ComboButton").MenuBorderBrush)
			.Padding(0.f, 8.f)
			[
				SNew(SBox)
				.WidthOverride(280.f)
				[
					ActionList
				]
			]
		];
	}

	/** Focuses the first enabled action, as opening the menu from the keyboard does */
	FReply FocusFirstAction() const
	{
		return FocusEnabledAction(0, 1);
	}

	/** Previewed, as the focused action would otherwise turn the arrow keys into navigation */
	virtual FReply OnPreviewKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override
	{
		const FKey Key = InKeyEvent.GetKey();

		// Handled before the menu stack's own Escape, which would close the Branch Selector too
		if (Key == EKeys::Left || Key == EKeys::Escape)
		{
			return OnBack.IsBound() ? OnBack.Execute() : FReply::Handled();
		}

		if (Key == EKeys::Home)
		{
			return FocusEnabledAction(0, 1);
		}

		if (Key == EKeys::End)
		{
			return FocusEnabledAction(ActionButtons.Num() - 1, -1);
		}

		if (Key == EKeys::Up || Key == EKeys::Down)
		{
			const int32 Step = Key == EKeys::Down ? 1 : -1;
			const int32 FocusedIndex = ActionButtons.IndexOfByPredicate([](const TSharedRef<SButton>& Button) { return Button->HasKeyboardFocus(); });
			return FocusEnabledAction(FocusedIndex == INDEX_NONE ? 0 : FocusedIndex + Step, Step);
		}

		return FReply::Unhandled();
	}

private:
	/** Focuses the first enabled action from the given one in the given direction, wrapping around */
	FReply FocusEnabledAction(int32 InStartIndex, int32 InStep) const
	{
		const int32 NumActions = ActionButtons.Num();
		for (int32 Offset = 0; Offset < NumActions; ++Offset)
		{
			const int32 Index = ((InStartIndex + Offset * InStep) % NumActions + NumActions) % NumActions;
			if (ActionButtons[Index]->IsEnabled())
			{
				return FReply::Handled().SetUserFocus(ActionButtons[Index], EFocusCause::SetDirectly);
			}
		}
		return FReply::Handled();
	}

	TArray<TSharedRef<SButton>> ActionButtons;
	FButtonStyle ActionButtonStyle;
	FOnClicked OnBack;
};

/** Hands the characters typed in its content, and left unhandled there, to a delegate */
class SLoreKeyCharHandler : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SLoreKeyCharHandler) {}
		SLATE_DEFAULT_SLOT(FArguments, Content)
		SLATE_EVENT(FOnKeyChar, OnKeyChar)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		OnKeyCharHandler = InArgs._OnKeyChar;

		ChildSlot
		[
			InArgs._Content.Widget
		];
	}

	virtual FReply OnKeyChar(const FGeometry& MyGeometry, const FCharacterEvent& InCharacterEvent) override
	{
		return OnKeyCharHandler.IsBound() ? OnKeyCharHandler.Execute(MyGeometry, InCharacterEvent) : FReply::Unhandled();
	}

private:
	FOnKeyChar OnKeyCharHandler;
};

/** CreateBranchDialog */
class FLoreBranchExplorerCreateBranchDialog : public TSharedFromThis<FLoreBranchExplorerCreateBranchDialog>
{
public:
	void Initialize(TSharedPtr<ILoreSourceControlBranchExplorerController> InController)
	{
		Controller = InController;
		RepositoryRoots = Controller->GetRepositoryRoots();
		RepositoryRootAutoSelect = Controller->GetRepositoryRoot();

		const FText TextTitle = LOCTEXT("CreateBranch_Title", "Create Branch");
		const FText TextConfirm = LOCTEXT("CreateBranch_Confirm", "Create Branch");
		const FText TextCancel = LOCTEXT("CreateBranch_Cancel", "Cancel");

		// Create and config buttons
		TArray<SCustomDialog::FButton> DialogButtons = TArray<SCustomDialog::FButton>();
		DialogButtons.EmplaceAt(ConfirmButtonIndex,
			SCustomDialog::FButton(TextConfirm, FSimpleDelegate(), SCustomDialog::EButtonRole::Confirm)
			.SetPrimary(true)
			.SetIsEnabled(TAttribute<bool>::CreateSP(this, &FLoreBranchExplorerCreateBranchDialog::IsFormValid)));
		DialogButtons.EmplaceAt(CancelButtonIndex,
			SCustomDialog::FButton(TextCancel, FSimpleDelegate(), SCustomDialog::EButtonRole::Cancel));

		SAssignNew(Dialog, SCustomDialog)
		.Title(TextTitle)
		.Buttons(DialogButtons)
		.GetWidgetToFocusOnActivate(FGetFocusWidget::CreateSPLambda(this, [this]() { return EditBox; }))
		.Content()
		[
			SNew(SBox)
			.MinDesiredWidth(500.f)
			.MaxDesiredWidth(500.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.Padding(8.0f, 0.0f, 8.0f, 0.0f)
				.AutoHeight()
				[
					SNew(STextBlock)
					.Text(LOCTEXT("CreateBranch_Message", "Enter the name of the new branch you want to create."))
					.AutoWrapText(true)
				]
				+ SVerticalBox::Slot()
				.Padding(8.0f)
				.AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					[
						SAssignNew(EditBox, SEditableTextBox)
						.MaximumLength(MaxBranchNameLength)
						.HintText(LOCTEXT("CreateBranch_BranchName_Hint", "Branch name"))
						.OnTextChanged_Lambda([this](const FText& NewText)
							{
								NewBranchName = NewText.ToString();
								OnBranchNameChanged();
							}
						)
					]
				]
				+ SVerticalBox::Slot()
				.Padding(8.0f, 8.0f, 8.0f, 0.0f)
				.AutoHeight()
				[
					SNew(STextBlock)
					.Text(LOCTEXT("CreateBranch_OtherProjects_Heading", "Select one or more projects in which you want to create that branch."))
					.AutoWrapText(true)
				]
				+ SVerticalBox::Slot()
				.Padding(8.0f, 0.0f, 8.0f, 0.0f)
				.AutoHeight()
				[
					SNew(STextBlock)
					.Text(LOCTEXT("CreateBranch_OtherProjects_Subtitle", "Each selected project creates the branch from its current branch."))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.AutoWrapText(true)
				]
				+ SVerticalBox::Slot()
				.Padding(8.0f)
				.AutoHeight()
				[
					SNew(SComboButton)
					.ContentPadding(FMargin(6.0f, 2.0f))
					.IsEnabled_Lambda([this]() { return RepositoryRoots.Num() == RepositoryCanCreate.Num(); })
					.OnGetMenuContent(this, &FLoreBranchExplorerCreateBranchDialog::GenerateModuleListContextMenu)
					.ButtonContent()
					[
						SNew(STextBlock)
						.Text(this, &FLoreBranchExplorerCreateBranchDialog::GetModuleListText)
						.ColorAndOpacity(FSlateColor::UseForeground())
					]
				]
				+ SVerticalBox::Slot()
				.Padding(FMargin(8, 8, 8, 0))
				.AutoHeight()
				[
					SNew(SBorder)
					.Padding(5)
					[
						SAssignNew(Error, SErrorText)
					]
				]
			]
		];

		ValidateBranchName();
	}

public:
	void Show()
	{
		if (Dialog->ShowModal(CancelButtonIndex) == ConfirmButtonIndex)
		{
			OnCreateBranchClicked();
			Dialog.Reset();
		}
	}

private:
	void ValidateBranchName()
	{
		EBranchNameValidity NewValidity = EBranchNameValidity::Valid;
		FText NewValidityReason;

		if (NewBranchName.IsEmpty())
		{
			NewValidity = EBranchNameValidity::Empty;
			NewValidityReason = LOCTEXT("CreateBranchButton_EmptyName", "Enter a name for the new branch.");
		}
		else if (NewBranchName.Len() > MaxBranchNameLength)
		{
			NewValidity = EBranchNameValidity::TooLong;
			NewValidityReason = LOCTEXT("CreateBranchButton_NameTooLong", "Enter a shorter name for the new branch.");
		}
		else if (!BranchExplorerUtil::IsRenderableBranchName(NewBranchName))
		{
			NewValidity = EBranchNameValidity::Invalid;
			NewValidityReason = LOCTEXT("CreateBranchButton_NameNotRenderable", "This branch name contains characters that cannot be displayed. Use letters, numbers and basic punctuation.");
		}
		else
		{
			static const FString InvalidCharacters = TEXT("\t\r\n <>,?;:\"'\\|=*&^%$#@!~`");
			if (!FName::IsValidXName(NewBranchName, InvalidCharacters, &NewValidityReason))
			{
				NewValidity = EBranchNameValidity::Invalid;
			}
		}

		Validity = NewValidity;
		ValidityReason = NewValidityReason;

		OnErrorRefresh();
	}

	bool IsFormValid() const
	{
		return Validity == EBranchNameValidity::Valid
			&& RepositoryRoots.Num() == RepositoryCanCreate.Num()
			&& RepositoryRootsSelected.Num() > 0;
	}

	void OnErrorRefresh()
	{
		Error->SetError(GetErrorText());
	}

	void OnBranchNameChanged()
	{
		++CanCreateRequestId;

		RepositoryCanCreate.Empty();
		RepositoryCanCreateReason.Empty();

		if (CanCreateDelayTimer.IsValid())
		{
			Dialog->UnRegisterActiveTimer(CanCreateDelayTimer.ToSharedRef());
			CanCreateDelayTimer.Reset();
		}
		if (CanCreateProgressTimer.IsValid())
		{
			Dialog->UnRegisterActiveTimer(CanCreateProgressTimer.ToSharedRef());
			CanCreateProgressTimer.Reset();
		}

		ValidateBranchName();
		if (Validity != EBranchNameValidity::Valid)
		{
			return;
		}

		// When the user stops typing, call CanCreateBranchWithNameAsync for each repository root.
		CanCreateDelayTimer = Dialog->RegisterActiveTimer(0.4f,
			FWidgetActiveTimerDelegate::CreateSP(this, &FLoreBranchExplorerCreateBranchDialog::OnQueryBranchValidity)
		);
	}

	EActiveTimerReturnType OnQueryBranchValidity(double InCurrentTime, float InDeltaTime)
	{
		const uint32 RequestId = CanCreateRequestId;
		for (const FString& RepositoryRoot : RepositoryRoots)
		{
			Controller->CanCreateBranchWithNameAsync(RepositoryRoot, NewBranchName, FOnCanCreateBranch::CreateSPLambda(this,
				[this, RepositoryRoot, RequestId](bool bInCanCreateBranch, const FText& InErrorMessage)
				{
					OnQueryBranchValidityCompleted(RepositoryRoot, bInCanCreateBranch, InErrorMessage, RequestId);
				})
			);
		}

		// When the requests are in flight, we need to tick the controller so source control operations progress.
		CanCreateProgressTimer = Dialog->RegisterActiveTimer(0.0f,
			FWidgetActiveTimerDelegate::CreateSP(this, &FLoreBranchExplorerCreateBranchDialog::OnQueryBranchValidityProgress)
		);

		CanCreateDelayTimer.Reset();
		return EActiveTimerReturnType::Stop;
	}

	EActiveTimerReturnType OnQueryBranchValidityProgress(double InCurrentTime, float InDeltaTime)
	{
		if (RepositoryRoots.Num() == RepositoryCanCreate.Num())
		{
			CanCreateProgressTimer.Reset();
			return EActiveTimerReturnType::Stop;
		}
		else
		{
			Controller->TickSourceControl();
			return EActiveTimerReturnType::Continue;
		}
	}

	void OnQueryBranchValidityCompleted(const FString& InRepositoryRoot, bool bInCanCreateBranch, const FText& InErrorMessage, uint32 InRequestId)
	{
		if (InRequestId != CanCreateRequestId)
		{
			return;
		}

		if (!bInCanCreateBranch)
		{
			RepositoryRootsSelected.Remove(InRepositoryRoot);
		}
		else if (InRepositoryRoot == RepositoryRootAutoSelect)
		{
			RepositoryRootsSelected.Add(InRepositoryRoot);
		}

		RepositoryCanCreate.Add(InRepositoryRoot, bInCanCreateBranch);
		RepositoryCanCreateReason.Add(InRepositoryRoot, InErrorMessage);

		OnErrorRefresh();
	}

	void OnCreateBranchClicked()
	{
		for (const FString& RepositoryRoot : RepositoryRootsSelected)
		{
			Controller->CreateBranch(RepositoryRoot, NewBranchName, Controller->GetLocalBranchId(RepositoryRoot));
		}
	}

private:
	TSharedRef<SWidget> GenerateModuleListContextMenu()
	{
		FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/false, nullptr);

		MenuBuilder.AddSearchWidget();
		MenuBuilder.BeginSection(NAME_None, LOCTEXT("CreateBranch_OtherProjects_SectionHeader", "Projects"));
		for (const FString& RepositoryRoot : RepositoryRoots)
		{
			bool bCanCreate = false;
			if (const bool* Value = RepositoryCanCreate.Find(RepositoryRoot))
			{
				bCanCreate = *Value;
			}
			FText CanCreateReason;
			if (const FText* Value = RepositoryCanCreateReason.Find(RepositoryRoot))
			{
				CanCreateReason = *Value;
			}

			const FText ModuleName = FText::FromString(FPaths::GetCleanFilename(RepositoryRoot));
			const FText ModuleBranchName = GetModuleBranchName(RepositoryRoot);
			const FText ModuleFromBranchLabel = ModuleBranchName.IsEmpty()
				? FText::GetEmpty()
				: FText::Format(LOCTEXT("CreateBranch_OtherProjects_FromBranch", "from {0}"), ModuleBranchName);

			MenuBuilder.AddMenuEntry(
				ModuleName,
				bCanCreate ? FText::FromString(RepositoryRoot) : CanCreateReason,
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateSPLambda(this,
						[this, RepositoryRoot]()
						{
							if (RepositoryRootsSelected.Contains(RepositoryRoot))
							{
								RepositoryRootsSelected.Remove(RepositoryRoot);

								// Once deselected, no longer auto add it.
								if (RepositoryRootAutoSelect == RepositoryRoot)
								{
									RepositoryRootAutoSelect.Empty();
								}
							}
							else
							{
								RepositoryRootsSelected.Add(RepositoryRoot);
							}

							OnErrorRefresh();
						}),
					FCanExecuteAction::CreateSPLambda(this, [bCanCreate]() { return bCanCreate; }),
					FIsActionChecked::CreateSPLambda(this,
						[this, RepositoryRoot]()
						{
							return RepositoryRootsSelected.Contains(RepositoryRoot);
						})
				),
				NAME_None,
				EUserInterfaceActionType::ToggleButton,
				NAME_None,
				ModuleFromBranchLabel);
		}
		MenuBuilder.EndSection();

		return MenuBuilder.MakeWidget();
	}

	FText GetModuleBranchName(const FString& InRepositoryRoot) const
	{
		return Controller->GetBranchDisplayName(InRepositoryRoot, Controller->GetBranchId(InRepositoryRoot));
	}

	FText GetModuleListText() const
	{
		if (RepositoryRootsSelected.Num() == 0)
		{
			return LOCTEXT("CreateBranch_OtherProjects_NoneSelected", "Select projects");
		}
		if (RepositoryRootsSelected.Num() == 1)
		{
			return FText::FromString(FPaths::GetCleanFilename(*RepositoryRootsSelected.FindArbitraryElement()));
		}

		FFormatNamedArguments Args;
		Args.Add(TEXT("Count"), RepositoryRootsSelected.Num());
		return FText::Format(LOCTEXT("CreateBranch_OtherProjects_SelectedCount", "{Count} {Count}|plural(one=project,other=projects) selected"), Args);
	}

	FText GetErrorText() const
	{
		if (Validity != EBranchNameValidity::Valid)
		{
			return ValidityReason;
		}

		if (RepositoryRoots.Num() != RepositoryCanCreate.Num())
		{
			return FText::GetEmpty();
		}

		if (RepositoryRootsSelected.Num() == 0)
		{
			return LOCTEXT("CreateBranch_NoProjectSelected", "Select at least one project to create the branch in.");
		}

		return FText::GetEmpty();
	}

private:
	TSharedPtr<ILoreSourceControlBranchExplorerController> Controller;
	TSharedPtr<SCustomDialog> Dialog;
	TSharedPtr<SErrorText> Error;
	TSharedPtr<SEditableTextBox> EditBox;

	TArray<FString> RepositoryRoots;
	TSet<FString> RepositoryRootsSelected;

	TMap<FString, bool> RepositoryCanCreate;
	TMap<FString, FText> RepositoryCanCreateReason;

	TSharedPtr<FActiveTimerHandle> CanCreateDelayTimer;
	TSharedPtr<FActiveTimerHandle> CanCreateProgressTimer;
	uint32 CanCreateRequestId = 0;

	FString RepositoryRootAutoSelect;
	FString NewBranchName;

	EBranchNameValidity Validity = EBranchNameValidity::Valid;
	FText ValidityReason;

private:
	const int32 ConfirmButtonIndex = 0;
	const int32 CancelButtonIndex = 1;
	const int32 MaxBranchNameLength = 64;
};

/** MergeBranchDialog */
class FLoreBranchExplorerMergeBranchDialog : public TSharedFromThis<FLoreBranchExplorerMergeBranchDialog>
{
public:
	void Initialize(TSharedPtr<ILoreSourceControlBranchExplorerController> InController, TSharedPtr<FLoreBranchExplorerBranchData> InLocalBranch)
	{
		Controller = InController;
		LocalBranch = InLocalBranch;

		BuildSourceBranchLists();

		// Allow only our current branch as merge target
		AvailableTargetBranches = { LocalBranch };

		// Set parent branch as the default selected target
		SelectedSourceBranch = Controller->GetBranchData(LocalBranch->ParentId);

		// Create and config buttons
		TArray<SCustomDialog::FButton> DialogButtons = TArray<SCustomDialog::FButton>();
		DialogButtons.EmplaceAt(ConfirmButtonIndex,
			SCustomDialog::FButton(LOCTEXT("MergeBranch_Confirm", "Merge"), FSimpleDelegate(), SCustomDialog::EButtonRole::Confirm)
			.SetPrimary(true)
			.SetIsEnabled(TAttribute<bool>::CreateSP(this, &FLoreBranchExplorerMergeBranchDialog::IsFormValid)));
		DialogButtons.EmplaceAt(CancelButtonIndex,
			SCustomDialog::FButton(LOCTEXT("MergeBranch_Cancel", "Cancel"), FSimpleDelegate(), SCustomDialog::EButtonRole::Cancel));

		const FText TextTitle = LOCTEXT("MergeBranch_Title", "Merge Branch From");
		const FText TextMessage = FText::Format(LOCTEXT("MergeBranch_Message", "Select the branch to merge into '{0}'.\n\nMerged changes will land on a personal backup first, so you can test them before checking them into the destination branch."), FText::FromString(LocalBranch->Name));

		SAssignNew(Dialog, SCustomDialog)
		.Title(TextTitle)
		.Buttons(DialogButtons)
		.Content()
		[
			SNew(SBox)
			.MinDesiredWidth(500.f)
			.MaxDesiredWidth(500.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.Padding(8.0f)
				.AutoHeight()
				[
					SNew(STextBlock)
					.Text(TextMessage)
					.AutoWrapText(true)
				]
				+ SVerticalBox::Slot()
				.Padding(8.0f, 8.0f, 8.0f, 5.0f)
				.AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("MergeBranch_FromLabel", "Merge from:"))
					]
					+ SHorizontalBox::Slot()
					.FillWidth(2.0f)
					[
						SNew(SComboButton)
						.ButtonContent()
						[
							SNew(STextBlock)
							.Text_Lambda([this]()
								{
									const FString Name = SelectedSourceBranch.IsValid() ? SelectedSourceBranch->Name : "";
									return FText::FromString(Name);
								}
							)
						]
						.MenuContent()
						[
							GenerateDropdownMenu().ToSharedRef()
						]
					]
				]
				+ SVerticalBox::Slot()
				.Padding(8.0f, 0.0f, 8.0f, 8.0f)
				.AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("MergeBranch_ToLabel", "To:"))
					]
					+ SHorizontalBox::Slot()
					.FillWidth(2.0f)
					[
						SNew(SComboBox<TSharedPtr<FLoreBranchExplorerBranchData>>)
						.IsEnabled(false)
						.OptionsSource(&AvailableTargetBranches)
						.OnGenerateWidget_Lambda([](TSharedPtr<FLoreBranchExplorerBranchData> BranchData)
							{
								return SNew(STextBlock).Text(FText::FromString(*BranchData->Name));
							}
						)
						[
							SNew(STextBlock)
							.Text(FText::FromString(LocalBranch->Name))
						]
					]
				]
				+ SVerticalBox::Slot()
				.Padding(8.0f, 8.0f, 8.0f, 8.0f)
				.AutoHeight()
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([this]()
						{
							return (bArchiveSourceAfterMerge && CanArchiveSelectedSource())
								? ECheckBoxState::Checked
								: ECheckBoxState::Unchecked;
						})
					.OnCheckStateChanged_Lambda([this](ECheckBoxState NewState)
						{
							bArchiveSourceAfterMerge = (NewState == ECheckBoxState::Checked);
						})
					.IsEnabled_Lambda([this]() { return CanArchiveSelectedSource(); })
					.ToolTipText_Lambda([this]()
						{
							FText Reason;
							if (!CanArchiveSelectedSource(&Reason))
							{
								return Reason;
							}
							return FText::Format(
								LOCTEXT("MergeBranch_ArchiveSource_Tooltip", "Archive '{0}' once the merge completes."),
								FText::FromString(SelectedSourceBranch->Name));
						})
					[
						SNew(STextBlock)
						.Text(LOCTEXT("MergeBranch_ArchiveSource", "Archive source branch after merge"))
						.ColorAndOpacity(FStyleColors::Foreground)
					]
				]
			]
		];
	}

public:
	void Show()
	{
		if (Dialog->ShowModal(CancelButtonIndex) == ConfirmButtonIndex)
		{
			OnMergeBranchClicked();
			Dialog.Reset();
		}
	}

private:
	bool IsFormValid() const
	{
		return SelectedSourceBranch.IsValid();
	}

	void OnMergeBranchClicked()
	{
		if (SelectedSourceBranch.IsValid())
		{
			const bool bArchiveSource = bArchiveSourceAfterMerge && CanArchiveSelectedSource();
			Controller->MergeBranch(SelectedSourceBranch.ToSharedRef(), bArchiveSource);
		}
	}

	void OnTargetBranchSelected(TSharedPtr<FLoreBranchExplorerBranchData> SelectedBranch)
	{
		SelectedSourceBranch = SelectedBranch;
	}

	bool CanArchiveSelectedSource(FText* OutReason = nullptr) const
	{
		return SelectedSourceBranch.IsValid()
			&& Controller->CanArchiveBranch(SelectedSourceBranch.ToSharedRef(), OutReason);
	}

	void BuildSourceBranchLists()
	{
		ChildSourceBranches.Empty();
		OtherSourceBranches.Empty();

		const TArray<TSharedPtr<FLoreBranchExplorerBranchData>>& BranchList = Controller->GetBranches();
		for (const TSharedPtr<FLoreBranchExplorerBranchData>& Branch : BranchList)
		{
			// Exclude parent branch too, as it will have its own section in the dropdown
			if (!Branch.IsValid() || Branch->Id == LocalBranch->Id || Branch->Id == LocalBranch->ParentId)
			{
				continue;
			}

			const bool bIsPersonalBranch = Branch->IsPersonal();
			const bool bIsArchivedBranch = Branch->bDeletedRemote;
			if (bIsPersonalBranch || bIsArchivedBranch)
			{
				continue;
			}

			if (Branch->HasParent(LocalBranch->Id))
			{
				ChildSourceBranches.Add(Branch);
			}
			else
			{
				OtherSourceBranches.Add(Branch);
			}
		}
		Algo::SortBy(ChildSourceBranches, [](const TSharedPtr<FLoreBranchExplorerBranchData>& Branch) { return Branch->Name; });
		Algo::SortBy(OtherSourceBranches, [](const TSharedPtr<FLoreBranchExplorerBranchData>& Branch) { return Branch->Name; });
	}

	TSharedPtr<SWidget> GenerateDropdownMenu()
	{
		FMenuBuilder MenuBuilder(true, nullptr);

		MenuBuilder.BeginSection(NAME_None, LOCTEXT("MergeBranch_DropdownParentHeader", "Parent"));
		TSharedPtr<FLoreBranchExplorerBranchData> Parent = Controller->GetBranchData(LocalBranch->ParentId);
		if (Parent.IsValid())
		{
			MenuBuilder.AddMenuEntry(
				FText::FromString(Parent->Name),
				FText(),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateSPLambda(this, [this, Parent]() { OnTargetBranchSelected(Parent); }))
			);
		}
		MenuBuilder.EndSection();

		if (ChildSourceBranches.Num() > 0)
		{
			MenuBuilder.BeginSection(NAME_None, LOCTEXT("MergeBranch_DropdownChildrenHeader", "Children"));
			for (const TSharedPtr<FLoreBranchExplorerBranchData>& Child : ChildSourceBranches)
			{
				MenuBuilder.AddMenuEntry(
					FText::FromString(Child->Name),
					FText(),
					FSlateIcon(),
					FUIAction(FExecuteAction::CreateSPLambda(this, [this, Child]() { OnTargetBranchSelected(Child); }))
				);
			}
			MenuBuilder.EndSection();
		}

		if (OtherSourceBranches.Num() > 0)
		{
			MenuBuilder.BeginSection(NAME_None, LOCTEXT("MergeBranch_DropdownOtherHeader", "Other branches"));
			for (const TSharedPtr<FLoreBranchExplorerBranchData>& Other : OtherSourceBranches)
			{
				MenuBuilder.AddMenuEntry(
					FText::FromString(Other->Name),
					FText(),
					FSlateIcon(),
					FUIAction(FExecuteAction::CreateSPLambda(this, [this, Other]() { OnTargetBranchSelected(Other); }))
				);
			}
			MenuBuilder.EndSection();
		}

		return MenuBuilder.MakeWidget();
	}

private:
	TSharedPtr<ILoreSourceControlBranchExplorerController> Controller;
	TSharedPtr<FLoreBranchExplorerBranchData> LocalBranch;
	TArray<TSharedPtr<FLoreBranchExplorerBranchData>> ChildSourceBranches;
	TArray<TSharedPtr<FLoreBranchExplorerBranchData>> OtherSourceBranches;
	TArray<TSharedPtr<FLoreBranchExplorerBranchData>> AvailableTargetBranches;

	TSharedPtr<SCustomDialog> Dialog;

	TSharedPtr<FLoreBranchExplorerBranchData> SelectedSourceBranch;

	/** Whether to archive the selected source branch once the merge succeeds */
	bool bArchiveSourceAfterMerge = false;

private:
	const int32 ConfirmButtonIndex = 0;
	const int32 CancelButtonIndex = 1;
};

/** Widget: BranchExplorer */
class SLoreSourceControlBranchExplorerWidget
	: public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SLoreSourceControlBranchExplorerWidget) {}

		SLATE_ARGUMENT(TSharedPtr<ILoreSourceControlBranchExplorerController>, Controller);
		SLATE_ARGUMENT(bool, bIsDrawer);

	SLATE_END_ARGS()

public:
	/**
	 * Constructs the Branch Explorer View.
	 *
	 * @param InArgs - Construction arguments.
	 */
	void Construct(const FArguments& InArgs)
	{
		Controller = InArgs._Controller;
		// Decide the Revision Details expanded state based on current view
		bIsRevisionDetailsExpanded = Controller->GetCurrentView() == ELoreBranchExplorerView::RevisionHistory;
		Controller->OnProviderAvailable().AddSP(this, &SLoreSourceControlBranchExplorerWidget::OnSourceControlAvailable);
		Controller->OnProviderUnavailable().AddSP(this, &SLoreSourceControlBranchExplorerWidget::OnSourceControlUnavailable);
		Controller->OnModuleChanged().AddSP(this, &SLoreSourceControlBranchExplorerWidget::OnSourceControlModuleChanged);
		Controller->OnBranchListChanged().AddSP(this, &SLoreSourceControlBranchExplorerWidget::OnSourceControlBranchListChanged);
		Controller->OnBranchHighlighted().AddSP(this, &SLoreSourceControlBranchExplorerWidget::OnSourceControlBranchHighlighted);
		Controller->OnBranchSwitched().AddSP(this, &SLoreSourceControlBranchExplorerWidget::OnSourceControlBranchSwitched);
		Controller->OnBranchSynced().AddSP(this, &SLoreSourceControlBranchExplorerWidget::OnSourceControlBranchSynced);
		Controller->OnBranchCreated().AddSP(this, &SLoreSourceControlBranchExplorerWidget::OnSourceControlBranchCreated);
		Controller->OnBranchDeleted().AddSP(this, &SLoreSourceControlBranchExplorerWidget::OnSourceControlBranchDeleted);
		Controller->OnBranchCommitted().AddSP(this, &SLoreSourceControlBranchExplorerWidget::OnSourceControlBranchCommitted);
		Controller->OnBranchPushed().AddSP(this, &SLoreSourceControlBranchExplorerWidget::OnSourceControlBranchPushed);
		Controller->OnCultureChanged().AddSP(this, &SLoreSourceControlBranchExplorerWidget::OnSourceControlCultureChanged);
		Controller->OnRewoundStateChanged().AddSP(this, &SLoreSourceControlBranchExplorerWidget::OnSourceControlRewoundStateChanged);
		Controller->OnViewSwitched().AddSP(this, &SLoreSourceControlBranchExplorerWidget::OnViewSwitched);
		Controller->OnViewRevisionChanged().AddSP(this, &SLoreSourceControlBranchExplorerWidget::OnViewRevisionChanged);
		Controller->OnSelectedInGraph().AddSP(this, &SLoreSourceControlBranchExplorerWidget::OnSelectedInGraph);

		bIsDrawer = InArgs._bIsDrawer;

		// One selection color, with or without keyboard focus
		BranchRowStyle = FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.Row");
		BranchRowStyle.SetActiveBrush(FSlateColorBrush(FStyleColors::SelectParent));
		BranchRowStyle.SetActiveHoveredBrush(FSlateColorBrush(FStyleColors::SelectParent));
		BranchRowStyle.SetInactiveBrush(FSlateColorBrush(FStyleColors::SelectParent));
		BranchRowStyle.SetInactiveHoveredBrush(FSlateColorBrush(FStyleColors::SelectParent));

		// Like a menu, hovering a row highlights it as the selection does
		const FSlateColorBrush SelectBrush(FStyleColors::Select);
		BranchSelectorRowStyle = FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.Row");
		BranchSelectorRowStyle.SetActiveBrush(SelectBrush);
		BranchSelectorRowStyle.SetActiveHoveredBrush(SelectBrush);
		BranchSelectorRowStyle.SetInactiveBrush(SelectBrush);
		BranchSelectorRowStyle.SetInactiveHoveredBrush(SelectBrush);
		// Rows are otherwise recessed, darker than the popup
		BranchSelectorRowStyle.SetEvenRowBackgroundBrush(FSlateNoResource());
		BranchSelectorRowStyle.SetOddRowBackgroundBrush(FSlateNoResource());
		BranchSelectorRowStyle.SetEvenRowBackgroundHoveredBrush(SelectBrush);
		BranchSelectorRowStyle.SetOddRowBackgroundHoveredBrush(SelectBrush);
		BranchSelectorRowStyle.SetTextColor(FStyleColors::ForegroundHover);
		BranchSelectorRowStyle.SetSelectedTextColor(FStyleColors::ForegroundHover);

		SyncedRevisionLinkStyle = FAppStyle::Get().GetWidgetStyle<FHyperlinkStyle>("HoverOnlyHyperlink");
		SyncedRevisionLinkStyle.TextStyle.SetColorAndOpacity(FStyleColors::AccentBlue);
		SyncedRevisionLinkStyle.UnderlineStyle.Hovered.TintColor = FStyleColors::AccentBlue;

		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.Padding(0.f)
			[
				MakeBranchExplorerView()
			]
			+ SVerticalBox::Slot()
			.Padding(0.f)
			[
				MakeNoRevisionControlView()
			]
		];

		RefreshBranchTree();
	}

	/** Destructor */
	virtual ~SLoreSourceControlBranchExplorerWidget()
	{
		if (!IsEngineExitRequested())
		{
			DestroyWebBrowser();

			Controller->OnProviderAvailable().RemoveAll(this);
			Controller->OnProviderUnavailable().RemoveAll(this);
			Controller->OnModuleChanged().RemoveAll(this);
			Controller->OnBranchListChanged().RemoveAll(this);
			Controller->OnBranchHighlighted().RemoveAll(this);
			Controller->OnBranchSwitched().RemoveAll(this);
			Controller->OnBranchSynced().RemoveAll(this);
			Controller->OnBranchCreated().RemoveAll(this);
			Controller->OnBranchDeleted().RemoveAll(this);
			Controller->OnBranchCommitted().RemoveAll(this);
			Controller->OnBranchPushed().RemoveAll(this);
			Controller->OnCultureChanged().RemoveAll(this);
			Controller->OnRewoundStateChanged().RemoveAll(this);
			Controller->OnViewSwitched().RemoveAll(this);
			Controller->OnViewRevisionChanged().RemoveAll(this);
			Controller->OnSelectedInGraph().RemoveAll(this);
		}
	}

	/** SWidget overrides */
	virtual FReply OnKeyUp(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override
	{
		FReply Reply = SCompoundWidget::OnKeyUp(MyGeometry, InKeyEvent);

		// F will focus on current revision
		if (IsAvailableLoreSourceControl() && !IsRevisionHistoryShown() && (InKeyEvent.GetKey() == EKeys::F))
		{
			OnFocusRequested();
			Reply = FReply::Handled();
		}

		return Reply;
	}

private:
	void CreateWebBrowser()
	{
		IWebBrowserModule& WebBrowserModule = IWebBrowserModule::Get();
		if (!IWebBrowserModule::IsAvailable() || !WebBrowserModule.IsWebModuleAvailable())
		{
			UE_LOGF(LogLoreBranchExplorerWindow, Error, "WebBrowserModule is unavailable.");
			return;
		}

		if (!LoreSourceControlWeb::RegisterUrcFileSystemCustomScheme())
		{
			UE_LOGF(LogLoreBranchExplorerWindow, Error, "Failed to register file system scheme.");
			return;
		}

		TSharedPtr<IWebBrowserWindow> WebBrowserWindow = WebBrowserModule.GetSingleton()->CreateBrowserWindow(FCreateBrowserWindowSettings());
		if (!WebBrowserWindow.IsValid())
		{
			UE_LOGF(LogLoreBranchExplorerWindow, Error, "Failed to create WebBrowser window.");
			return;
		}

		WebBrowser = SNew(SWebBrowser, WebBrowserWindow)
			.OnConsoleMessage_Raw(this, &SLoreSourceControlBranchExplorerWidget::HandleConsoleMessage)
			.ShowControls(false);

		Hooks = NewObject<ULoreSourceControlBranchExplorerHooks>();
		Hooks->AddToRoot();
		WebBrowser->BindUObject("ucs", Hooks, true);
		Hooks->Controller = Controller;
		Hooks->WebBrowser = WebBrowser;
		Hooks->WebBrowser->LoadURL(BranchExplorerUtil::GetInitialURL());

		WebBrowserContainer->SetContent(WebBrowser.ToSharedRef());
	}

	void DestroyWebBrowser()
	{
		if (Hooks != nullptr)
		{
			Hooks->WebBrowser = nullptr;
			Hooks->Controller = nullptr;
		}

		if (WebBrowser.IsValid() && Hooks != nullptr)
		{
			WebBrowser->UnbindUObject("ucs", Hooks, true);
		}

		if (WebBrowser.IsValid())
		{
			WebBrowser.Reset();
		}

		if (Hooks != nullptr)
		{
			Hooks->RemoveFromRoot();
			Hooks = nullptr;
		}

		WebBrowserContainer->SetContent(SNullWidget::NullWidget);
	}

	/** Keeps the tree between its minimum width and its share of the splitter */
	float ClampBranchTreeWidth(float InWidth) const
	{
		const float SplitterWidth = Splitter.IsValid() ? Splitter->GetCachedGeometry().GetLocalSize().X : 0.f;
		const float MaxWidth = FMath::Max(SplitterWidth * BranchExplorerUtil::BranchTreeMaxWidthRatio, BranchExplorerUtil::BranchTreeMinWidth);

		return FMath::Clamp(InWidth, BranchExplorerUtil::BranchTreeMinWidth, MaxWidth);
	}

	FOptionalSize GetBranchTreeWidth() const
	{
		return FOptionalSize(ClampBranchTreeWidth(BranchTreeWidth));
	}

	void OnBranchTreeResized(float NewWidth)
	{
		BranchTreeWidth = ClampBranchTreeWidth(NewWidth);
	}

	/** Keeps the revision details between their minimum width and their share of the splitter */
	float ClampRevisionDetailsWidth(float InWidth) const
	{
		const float SplitterWidth = Splitter.IsValid() ? Splitter->GetCachedGeometry().GetLocalSize().X : 0.f;
		const float MaxWidth = FMath::Max(SplitterWidth * BranchExplorerUtil::RevisionDetailsMaxWidthRatio, BranchExplorerUtil::RevisionDetailsMinWidth);

		return FMath::Clamp(InWidth, BranchExplorerUtil::RevisionDetailsMinWidth, MaxWidth);
	}

	/** The consolidated view lets the revision details collapse behind a sidebar */
	bool AreSidebarsShown() const
	{
		return Controller->IsConsolidatedView();
	}

	/** The consolidated view only shows the tree in the open Branch Selector */
	bool IsBranchTreeShown() const
	{
		return !Controller->IsConsolidatedView() || IsBranchSelectorOpen();
	}

	bool IsBranchSelectorOpen() const
	{
		return BranchSelector.IsValid() && BranchSelector->IsOpen();
	}

	bool IsRevisionHistoryShown() const
	{
		return Controller->IsConsolidatedView()
			&& Controller->GetCurrentView() == ELoreBranchExplorerView::RevisionHistory;
	}

	bool IsRevisionDetailsShown() const
	{
		return AreSidebarsShown() && bIsRevisionDetailsExpanded;
	}

	FReply OnRevisionDetailsSidebarClicked()
	{
		bIsRevisionDetailsExpanded = !bIsRevisionDetailsExpanded;
		if (bIsRevisionDetailsExpanded)
		{
			// Along the history its list owns the selection
			if (Controller->GetCurrentView() == ELoreBranchExplorerView::BranchGraph && Controller->GetSelectedRevisionId().IsEmpty())
			{
				const FString RepositoryRoot = Controller->GetRepositoryRoot();
				Controller->SelectRevision(Controller->GetLocalBranchId(RepositoryRoot), Controller->GetCurrentLocalRevisionId(RepositoryRoot));
			}
			RevisionDetails->RefreshDetails();
		}
		return FReply::Handled();
	}

	/** Viewport width of the tree, so short content still fills the panel instead of the scroll box shrinking it */
	FOptionalSize GetBranchTreeViewportWidth() const
	{
		if (!BranchTreeScrollBox.IsValid())
		{
			return FOptionalSize(0.f);
		}

		// The scroll box insets its content, so matching its full width would leave the scrollbar permanently active
		const FScrollBoxStyle& ScrollBoxStyle = FAppStyle::Get().GetWidgetStyle<FScrollBoxStyle>("ScrollBox");
		const float ContentInset = ScrollBoxStyle.HorizontalScrolledContentPadding.GetTotalSpaceAlong<Orient_Horizontal>();

		return FOptionalSize(FMath::Max(BranchTreeScrollBox->GetCachedGeometry().GetLocalSize().X - ContentInset, 0.f));
	}

	/** The tree cannot scroll itself here, so keyboard navigation has to move the scroll box instead */
	void OnBranchTreeSelectionChanged(TSharedPtr<FLoreBranchExplorerBranchData> InBranchData, ESelectInfo::Type InSelectInfo)
	{
		if (!InBranchData.IsValid() || !BranchTreeVerticalScrollBox.IsValid())
		{
			return;
		}

		if (const TSharedPtr<ITableRow> BranchRow = BranchTreeView->WidgetFromItem(InBranchData))
		{
			BranchTreeVerticalScrollBox->ScrollDescendantIntoView(BranchRow->AsWidget(), false);
		}
	}

	/** Widgets */
	TSharedRef<SWidget> MakeBranchTree()
	{
		TSharedRef<SScrollBar> HorizontalScrollBar = SNew(SScrollBar)
			.Orientation(Orient_Horizontal);

		TSharedRef<SScrollBar> VerticalScrollBar = SNew(SScrollBar)
			.Orientation(Orient_Vertical);

		// The Branch Selector's popup draws the menu background and its rows span its full width
		const bool bIsInBranchSelector = Controller->IsConsolidatedView();

		// Typing does nothing on its own, the branch is only switched to on Enter or through the switch button
		SAssignNew(BranchSearchBox, SSearchBox)
			.HintText(LOCTEXT("BranchSearch_Hint", "Branch name"))
			.OnTextCommitted(this, &SLoreSourceControlBranchExplorerWidget::OnBranchSearchTextCommitted);

		// Only offered while just local branches are listed, as other branches can't be picked from the tree then
		SAssignNew(BranchSearchToggleButton, SSearchToggleButton, BranchSearchBox.ToSharedRef())
			.Visibility_Lambda([]() { return IsBranchListLocalOnly() ? EVisibility::Visible : EVisibility::Collapsed; });

		TSharedRef<SWidget> Result = SNew(SBorder)
		.Padding(bIsInBranchSelector ? 0.f : 2.f)
		.BorderImage(bIsInBranchSelector ? FAppStyle::GetNoBrush() : FAppStyle::GetBrush("WhiteBrush"))
		.BorderBackgroundColor(FStyleColors::Panel)
		[
			SNew(SGridPanel)
			.FillColumn(0, 1.f)
			.FillRow(2, 1.f)
			+ SGridPanel::Slot(0, 0)
			[
				// Kept out of the tree so it stays put while the rows scroll
				SNew(SHeaderRow)
				.Visibility(bIsInBranchSelector ? EVisibility::Collapsed : EVisibility::Visible)
				+ SHeaderRow::Column(BranchExplorerUtil::BranchesColId)
				.HeaderContent()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("BranchList_Header", "Branches"))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						BranchSearchToggleButton.ToSharedRef()
					]
				]
			]
			+ SGridPanel::Slot(0, 1)
			[
				// Revealed by the header's search toggle, styled like the Content Browser's search area
				SNew(SBox)
				.Visibility_Lambda([this]()
					{
						return IsBranchListLocalOnly() && BranchSearchToggleButton.IsValid() && BranchSearchToggleButton->IsExpanded() ? EVisibility::Visible : EVisibility::Collapsed;
					})
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::Get().GetBrush("Brushes.Header"))
					.Padding(FMargin(10.f, 2.f))
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.FillWidth(1.f)
						.VAlign(VAlign_Center)
						[
							BranchSearchBox.ToSharedRef()
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(4.f, 0.f, 0.f, 0.f)
						[
							SNew(SButton)
							.Text(LOCTEXT("SwitchToBranchByName", "Switch"))
							.IsEnabled(this, &SLoreSourceControlBranchExplorerWidget::HasBranchSearchText)
							.ToolTipText(LOCTEXT("SwitchToBranchByName_ToolTip", "Switch to the branch with this name"))
							.OnClicked(this, &SLoreSourceControlBranchExplorerWidget::OnSwitchToBranchByNameClicked)
						]
					]
				]
			]
			+ SGridPanel::Slot(0, 2)
			[
				SAssignNew(BranchTreeScrollBox, SScrollBox)
				.Orientation(Orient_Horizontal)
				.ExternalScrollbar(HorizontalScrollBar)
				.ConsumeMouseWheel(EConsumeMouseWheel::Never)
				+ SScrollBox::Slot()
				.AutoSize()
				[
					// Scrolling the tree through this box measures every row, keeping the horizontal extent steady
					SAssignNew(BranchTreeVerticalScrollBox, SScrollBox)
					.Orientation(Orient_Vertical)
					.ExternalScrollbar(VerticalScrollBar)
					// Open row actions would no longer be level with their row
					.OnUserScrolled_Lambda([this](float InScrollOffset) { CloseBranchActions(); })
					+ SScrollBox::Slot()
					.AutoSize()
					[
						SNew(SBox)
						.MinDesiredWidth(this, &SLoreSourceControlBranchExplorerWidget::GetBranchTreeViewportWidth)
						[
							SAssignNew(BranchTreeView, STreeView<TSharedPtr<FLoreBranchExplorerBranchData>>)
							// The default style recesses the tree, darker than the popup
							.TreeViewStyle(&FAppStyle::Get().GetWidgetStyle<FTableViewStyle>(bIsInBranchSelector ? "SimpleListView" : "TreeView"))
							.TreeItemsSource(&ParentBranchListItems)
							.OnGenerateRow(this, &SLoreSourceControlBranchExplorerWidget::GenerateBranchListRow)
							.OnGetChildren(this, &SLoreSourceControlBranchExplorerWidget::GenerateChildItems)
							.OnMouseButtonClick(this, &SLoreSourceControlBranchExplorerWidget::OnBranchTreeClick)
							.OnMouseButtonDoubleClick(this, &SLoreSourceControlBranchExplorerWidget::OnBranchTreeDoubleClick)
							.OnContextMenuOpening(this, &SLoreSourceControlBranchExplorerWidget::GenerateBranchListContextMenu)
							.OnExpansionChanged(this, &SLoreSourceControlBranchExplorerWidget::OnBranchTreeExpansionChanged)
							.OnSelectionChanged(this, &SLoreSourceControlBranchExplorerWidget::OnBranchTreeSelectionChanged)
							.OnKeyDownHandler(this, &SLoreSourceControlBranchExplorerWidget::OnBranchTreeKeyDown)
							.SelectionMode(ESelectionMode::Single)
							.AllowInvisibleItemSelection(false)
							.ClearSelectionOnClick(false)
						]
					]
				]
			]
			+ SGridPanel::Slot(1, 2)
			[
				VerticalScrollBar
			]
			+ SGridPanel::Slot(0, 3)
			[
				HorizontalScrollBar
			]
		];

		RestoreExpandedBranches();

		return Result;
	}

	TSharedRef<SWidget> MakeTopPanel()
	{
		const auto AddSeparator = [](TSharedRef<SHorizontalBox> HorizontalBox)
			{
				HorizontalBox->AddSlot()
				.AutoWidth()
				[
					SNew(SSeparator)
					.SeparatorImage(FAppStyle::Get().GetBrush("Brushes.Background"))
					.Thickness(1.f)
					.Orientation(EOrientation::Orient_Vertical)
				];
			};

		// Buttons pad their content by 6, so a 2 slot padding keeps their content 8 away from the separators
		TSharedRef<SHorizontalBox> HorizontalBox = SNew(SHorizontalBox);
		HorizontalBox->AddSlot().AutoWidth().Padding(2.f, 0.f).VAlign(VAlign_Center)[MakeModuleSwitcher()];
		if (Controller->IsConsolidatedView())
		{
			AddSeparator(HorizontalBox);
			HorizontalBox->AddSlot().AutoWidth().Padding(8.f, 0.f, 0.f, 0.f).VAlign(VAlign_Center)[MakeBranchSelector()];
			HorizontalBox->AddSlot().FillWidth(1.f).Padding(8.f, 0.f).HAlign(HAlign_Left).VAlign(VAlign_Center)[MakeSyncedBranchIndicator()];
		}
		else
		{
			HorizontalBox->AddSlot().FillWidth(1.f).VAlign(VAlign_Center)[MakeBreadcrumbs()];
		}
		HorizontalBox->AddSlot().AutoWidth().Padding(8.f, 0.f).VAlign(VAlign_Center)[MakeViewSwitcher()];
		HorizontalBox->AddSlot().AutoWidth().Padding(2.f, 0.f).VAlign(VAlign_Center)[MakeFilterDropDown()];
		AddSeparator(HorizontalBox);
		HorizontalBox->AddSlot().AutoWidth().Padding(2.f, 0.f).VAlign(VAlign_Center)[MakeNewBranchButton()];
		AddSeparator(HorizontalBox);
		HorizontalBox->AddSlot().AutoWidth().Padding(2.f, 0.f).VAlign(VAlign_Center)[MakeMergeBranchButton()];
		AddSeparator(HorizontalBox);
		HorizontalBox->AddSlot().AutoWidth().Padding(2.f, 0.f).VAlign(VAlign_Center)[MakeRefreshViewButton()];
		AddSeparator(HorizontalBox);

		// Not included for now
		//AddSeparator(HorizontalBox);
		//HorizontalBox->AddSlot()[MakeSearchField()];
		if (bIsDrawer)
		{
			HorizontalBox->AddSlot().AutoWidth().Padding(2.f, 0.f).VAlign(VAlign_Center)[MakeDockInLayoutButton()];
		}

		return SNew(SBorder)
			.BorderImage(FAppStyle::Get().GetBrush("Brushes.Panel"))
			.Padding(0.f)
			[
				SNew(SBox)
				.HeightOverride(40.f)
				[
					HorizontalBox
				]
			];
	}

	TSharedRef<SWidget> MakeModuleSwitcher()
	{
		TSharedRef<SHorizontalBox> Result = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SComboButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				// Padded like the breadcrumb buttons
				.ContentPadding(FMargin(4.f, 2.f))
				.HasDownArrow(false)
				.OnGetMenuContent(this, &SLoreSourceControlBranchExplorerWidget::GenerateModuleListDropdownMenu)
				.ButtonContent()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.HAlign(HAlign_Center)
					[
						SNew(SImage)
						.Image(FRevisionControlStyleManager::Get().GetBrush("RevisionControl.BranchExplorer.Main"))
						.Visibility(this, &SLoreSourceControlBranchExplorerWidget::GetModuleSwitcherIconVisibility)
						.ColorAndOpacity(FStyleColors::AccentBlue)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(FMargin(5, 0, 0, 0))
					[
						SNew(STextBlock)
						.TextStyle(&FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText"))
						.Text(this, &SLoreSourceControlBranchExplorerWidget::GetModuleSwitcherText)
						.ToolTipText(this, &SLoreSourceControlBranchExplorerWidget::GetModuleSwitcherToolTip)
						.ColorAndOpacity(FStyleColors::AccentBlue)
					]
				]
			];

		if (!Controller->IsConsolidatedView())
		{
			Result->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			// Spaced like the breadcrumb delimiters
			.Padding(5.f, 0.f)
			[
				SNew(SImage)
				.Image(FAppStyle::Get().GetBrush("Icons.ChevronRight"))
				.ColorAndOpacity(FSlateColor::UseForeground())
			];
		}

		return Result;
	}

	/** "Viewing: <branch>", opening the branch tree to pick the branch to view */
	TSharedRef<SWidget> MakeBranchSelector()
	{
		const FComboButtonStyle& ComboButtonStyle = FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("ComboButton");

		return SAssignNew(BranchSelector, SMenuAnchor)
			.Placement(MenuPlacement_ComboBox)
			.OnMenuOpenChanged(this, &SLoreSourceControlBranchExplorerWidget::OnBranchSelectorOpenChanged)
			.MenuContent(
				SNew(SLoreKeyCharHandler)
				.OnKeyChar(this, &SLoreSourceControlBranchExplorerWidget::OnBranchSelectorKeyChar)
				[
					SAssignNew(BranchSelectorPopup, SBorder)
					.BorderImage(&ComboButtonStyle.MenuBorderBrush)
					.Padding(0.f, 8.f)
					[
						SNew(SBox)
						.WidthOverride(280.f)
						.MaxDesiredHeight(448.f)
						[
							SNew(SVerticalBox)
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(8.f, 0.f)
							[
								SAssignNew(BranchSelectorSearchBox, SSearchBox)
								.HintText(LOCTEXT("BranchSelector_SearchHint", "Start typing to search"))
								// Typing on a row hands its character over, which a selection would have the next one replace
								.SelectAllTextWhenFocused(false)
								.DelayChangeNotificationsWhileTyping(false)
								.OnTextChanged(this, &SLoreSourceControlBranchExplorerWidget::OnBranchSearchTextChanged)
								.OnTextCommitted(this, &SLoreSourceControlBranchExplorerWidget::OnBranchSearchTextCommittedInSelector)
								.OnKeyDownHandler(this, &SLoreSourceControlBranchExplorerWidget::OnBranchSearchKeyDown)
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(12.f)
							[
								SNew(SSeparator)
								.SeparatorImage(FAppStyle::Get().GetBrush("Brushes.Hover"))
								.Thickness(1.f)
								.Orientation(EOrientation::Orient_Horizontal)
							]
							+ SVerticalBox::Slot()
							.FillHeight(1.f)
							[
								MakeBranchTree()
							]
							+ SVerticalBox::Slot()
							.AutoHeight()
							.Padding(12.f, 16.f)
							[
								SNew(STextBlock)
								.Text(LOCTEXT("BranchSelector_NoBranches", "No branches found"))
								.Justification(ETextJustify::Center)
								.ColorAndOpacity(FStyleColors::Foreground)
								.Visibility_Lambda([this]() { return ParentBranchListItems.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
							]
						]
					]
				])
			[
				SNew(SBox)
				.WidthOverride(200.f)
				.HeightOverride(22.f)
				[
					SAssignNew(BranchSelectorButton, SButton)
					.ButtonStyle(&ComboButtonStyle.ButtonStyle)
					.ContentPadding(0.f)
					.VAlign(VAlign_Center)
					.ToolTipText_Lambda([this]() { return GetViewedBranchLabel(); })
					// On mouse-down the click lands in the same tick as the popup's dismissal, so it doesn't reopen it
					.ClickMethod(EButtonClickMethod::MouseDown)
					.OnClicked(this, &SLoreSourceControlBranchExplorerWidget::OnBranchSelectorClicked)
					[
						SNew(SHorizontalBox)
						// A fill sibling would take the name's space before it is sized, so the content gets its own box
						+ SHorizontalBox::Slot()
						.FillWidth(1.f)
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							.Padding(0.f, 0.f, 4.f, 0.f)
							[
								SNew(STextBlock)
								.Text(LOCTEXT("BranchSelector_Label", "Viewing:"))
								.ColorAndOpacity(FStyleColors::Foreground)
							]
							// Shrinks rather than grows, so a long name ends in an ellipsis and the backup dot stays next to it
							+ SHorizontalBox::Slot()
							.FillContentWidth(0.f, 1.f)
							.VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Text_Lambda([this]() { return GetViewedBranchLabel(); })
								.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
							]
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							[
								MakeBackupDot(TAttribute<TSharedPtr<FLoreBranchExplorerBranchData>>::CreateSP(this, &SLoreSourceControlBranchExplorerWidget::GetViewedBranch))
							]
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							.Padding(4.f, 0.f, 0.f, 0.f)
							[
								SNew(SImage)
								.Image(FAppStyle::Get().GetBrush("Icons.Check"))
								.DesiredSizeOverride(FVector2D(CoreStyleConstants::Icon12x12))
								.ColorAndOpacity(FSlateColor::UseForeground())
								.Visibility_Lambda([this]() { return IsCurrentLocalBranch(GetViewedBranch()) ? EVisibility::Visible : EVisibility::Collapsed; })
							]
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(4.f, 0.f, 0.f, 0.f)
						[
							SNew(SImage)
							.Image(&ComboButtonStyle.DownArrowImage)
							.ColorAndOpacity(FSlateColor::UseForeground())
						]
					]
				]
			];
	}

	/** Green on the personal branch in use, orange on a branch holding the user's personal backups */
	TSharedRef<SWidget> MakeBackupDot(const TAttribute<TSharedPtr<FLoreBranchExplorerBranchData>>& InBranch)
	{
		return SNew(SImage)
			.Image(FAppStyle::Get().GetBrush("Icons.BulletPoint16"))
			.DesiredSizeOverride(FVector2D(CoreStyleConstants::Icon12x12))
			.ColorAndOpacity_Lambda([this, InBranch]() { return IsCurrentPersonalBranch(InBranch.Get()) ? FStyleColors::AccentGreen : FStyleColors::AccentOrange; })
			.ToolTipText_Lambda([this, InBranch]()
				{
					return IsCurrentPersonalBranch(InBranch.Get())
						? LOCTEXT("BranchSelector_CurrentBackup", "You are currently working on the changes in this personal backup.")
						: LOCTEXT("BranchSelector_PendingBackup", "You have changes on personal backups here that are not yet committed.");
				})
			.Visibility_Lambda([this, InBranch]()
				{
					const TSharedPtr<FLoreBranchExplorerBranchData> Branch = InBranch.Get();
					return IsCurrentPersonalBranch(Branch) || HasPersonalBranch(Branch) ? EVisibility::Visible : EVisibility::Collapsed;
				});
	}

	TSharedPtr<FLoreBranchExplorerBranchData> GetViewedBranch() const
	{
		return Controller->GetBranchData(Controller->GetSelectedBranchId());
	}

	FText GetViewedBranchLabel()
	{
		const TSharedPtr<FLoreBranchExplorerBranchData> ViewedBranch = GetViewedBranch();
		return ViewedBranch.IsValid() ? GetBranchLabel(ViewedBranch) : FText::GetEmpty();
	}

	FReply OnBranchSelectorClicked()
	{
		// A click on the field while open has already dismissed the popup
		return BranchSelector->ShouldOpenDueToClick() ? OpenBranchSelector() : FReply::Handled();
	}

	FReply OpenBranchSelector()
	{
		// Focused through the reply, as the popup's widgets only join the UI once it opens. Navigation focus would frame the whole tree
		BranchSelector->SetIsOpen(true, false);
		return FReply::Handled().SetUserFocus(BranchTreeView.ToSharedRef(), EFocusCause::SetDirectly);
	}

	void OnBranchSelectorOpenChanged(bool bInIsOpen)
	{
		if (bInIsOpen)
		{
			if (const TSharedPtr<FLoreBranchExplorerBranchData> ViewedBranch = GetViewedBranch())
			{
				SelectBranchInTree(ViewedBranch.ToSharedRef());
			}
			// The popup lays its rows out on the next frame
			RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSP(this, &SLoreSourceControlBranchExplorerWidget::ScrollSelectedBranchIntoView));
			return;
		}

		// Each opening starts without a search
		BranchSelectorSearchBox->SetText(FText::GetEmpty());
		OnBranchSearchTextChanged(FText::GetEmpty());

		FSlateApplication::Get().SetKeyboardFocus(BranchSelectorButton, EFocusCause::SetDirectly);
	}

	bool IsSearchingBranches() const
	{
		return !BranchSearchText.IsEmpty();
	}

	FText GetBranchSearchHighlightText() const
	{
		return FText::FromString(BranchSearchText);
	}

	void OnBranchSearchTextChanged(const FText& InText)
	{
		const FString SearchText = InText.ToString().TrimStartAndEnd();
		if (SearchText == BranchSearchText)
		{
			return;
		}

		BranchSearchText = SearchText;
		CloseBranchActions();
		RefreshBranchTree();
	}

	/** While only local branches are listed, Enter switches to the typed branch, reaching ones the list doesn't hold */
	void OnBranchSearchTextCommittedInSelector(const FText& InText, ETextCommit::Type InCommitType)
	{
		if (InCommitType != ETextCommit::OnEnter || !IsBranchListLocalOnly() || !IsSearchingBranches())
		{
			return;
		}

		// Closing the popup clears the search, so the name is taken first
		const FString TypedBranch = BranchSearchText;
		BranchSelector->SetIsOpen(false);
		SwitchToTypedBranch(TypedBranch);
	}

	FReply OnBranchSearchKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
	{
		const FKey Key = InKeyEvent.GetKey();

		// Handled before the menu stack's own Escape, which would drop the focus the closing popup returns to the field
		if (Key == EKeys::Escape)
		{
			BranchSelector->SetIsOpen(false);
			return FReply::Handled();
		}

		if (Key == EKeys::Down && !ParentBranchListItems.IsEmpty())
		{
			BranchTreeView->SetSelection(ParentBranchListItems[0], ESelectInfo::OnNavigation);
			return FReply::Handled().SetUserFocus(BranchTreeView.ToSharedRef(), EFocusCause::SetDirectly);
		}

		return FReply::Unhandled();
	}

	/** Typing on a row starts a new search with that character */
	FReply OnBranchSelectorKeyChar(const FGeometry& InGeometry, const FCharacterEvent& InCharacterEvent)
	{
		const TCHAR Character = InCharacterEvent.GetCharacter();
		// Chevrons ignore typing, and a search can't start with whitespace or a control character, the same ones the search box rejects
		if (!BranchTreeView->HasKeyboardFocus() || InCharacterEvent.IsControlDown() || InCharacterEvent.IsAltDown() || InCharacterEvent.IsCommandDown()
			|| Character < 0x20 || FChar::IsWhitespace(Character))
		{
			return FReply::Unhandled();
		}

		const FText SearchText = FText::FromString(FString::Chr(Character));
		BranchSelectorSearchBox->SetText(SearchText);
		OnBranchSearchTextChanged(SearchText);
		return FReply::Handled().SetUserFocus(BranchSelectorSearchBox.ToSharedRef(), EFocusCause::SetDirectly);
	}

	TSharedRef<SWidget> MakeBreadcrumbs()
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.FillWidth(1.0f)
			[
				SAssignNew(BreadcrumbsWidget, SBreadcrumbTrail<FBranchCrumb>)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.DelimiterImage(FAppStyle::Get().GetBrush("Icons.ChevronRight"))
				.TextStyle(FAppStyle::Get(), "NormalText")
				.Visibility(EVisibility::HitTestInvisible)
			];
	}

	/** "Synced to: <branch>@<rev>", a link back to that revision while another branch is viewed */
	TSharedRef<SWidget> MakeSyncedBranchIndicator()
	{
		return SNew(SHorizontalBox)
			.Visibility(this, &SLoreSourceControlBranchExplorerWidget::GetSyncedBranchIndicatorVisibility)
			.ToolTipText(this, &SLoreSourceControlBranchExplorerWidget::GetSyncedBranchIndicatorToolTip)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 4.f, 0.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("SyncedBranchIndicator_Label", "Synced to:"))
			]
			// Shrinks rather than grows, so a long name ends in an ellipsis and the link stays as wide as its text
			+ SHorizontalBox::Slot()
			.FillContentWidth(0.f, 1.f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(this, &SLoreSourceControlBranchExplorerWidget::GetSyncedRevisionText)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Visibility_Lambda([this]() { return IsShowingSyncedRevision() ? EVisibility::Visible : EVisibility::Collapsed; })
			]
			+ SHorizontalBox::Slot()
			.FillContentWidth(0.f, 1.f)
			.VAlign(VAlign_Center)
			[
				SNew(SHyperlink)
				.Style(&SyncedRevisionLinkStyle)
				.Text(this, &SLoreSourceControlBranchExplorerWidget::GetSyncedRevisionText)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.OnNavigate(this, &SLoreSourceControlBranchExplorerWidget::GoToSyncedRevision)
				.Visibility_Lambda([this]() { return IsShowingSyncedRevision() ? EVisibility::Collapsed : EVisibility::Visible; })
			];
	}

	TSharedRef<SWidget> MakeViewSwitcher()
	{
		return SNew(SBox)
			.VAlign(VAlign_Center)
			.Visibility_Lambda(
				[this]()
				{
					return Controller->IsConsolidatedView() ? EVisibility::Visible : EVisibility::Collapsed;
				})
			[
				SNew(SSegmentedControl<ELoreBranchExplorerView>)
				.Value_Lambda(
					[this]()
					{
						return Controller->GetCurrentView();
					})
				.OnValueChanged_Lambda(
					[this](ELoreBranchExplorerView InView)
					{
						// The graph opens with Revision Details on the synced revision, whatever the history had selected
						if (InView == ELoreBranchExplorerView::BranchGraph && Controller->GetCurrentView() != ELoreBranchExplorerView::BranchGraph)
						{
							const FString RepositoryRoot = Controller->GetRepositoryRoot();
							Controller->SelectRevision(Controller->GetLocalBranchId(RepositoryRoot), Controller->GetCurrentLocalRevisionId(RepositoryRoot));
						}
						Controller->SwitchView(InView);
					})
				+ SSegmentedControl<ELoreBranchExplorerView>::Slot(ELoreBranchExplorerView::RevisionHistory)
				.Text(LOCTEXT("RevisionHistoryView", "Revision History"))
				+ SSegmentedControl<ELoreBranchExplorerView>::Slot(ELoreBranchExplorerView::BranchGraph)
				.Text(LOCTEXT("BranchGraphView", "Branch Graph"))
			];
	}

	void OnShowRevisionInOtherView(const FString& InBranchId, const FString& InRevisionId)
	{
		const ELoreBranchExplorerView OtherView = Controller->GetCurrentView() == ELoreBranchExplorerView::BranchGraph
			? ELoreBranchExplorerView::RevisionHistory
			: ELoreBranchExplorerView::BranchGraph;
		Controller->ShowRevisionInView(OtherView, InBranchId, InRevisionId);
	}

	TSharedRef<SWidget> MakeNewBranchButton()
	{
		return SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.IsEnabled_Lambda(
				[this]()
				{
					for (const FString& RepositoryRoot : Controller->GetRepositoryRoots())
					{
						if (Controller->CanCreateBranch(RepositoryRoot))
						{
							return true;
						}
					}
					return false;
				})
			.ToolTipText_Lambda(
				[this]()
				{
					FText DisabledReason;
					for (const FString& RepositoryRoot : Controller->GetRepositoryRoots())
					{
						if (Controller->CanCreateBranch(RepositoryRoot, &DisabledReason))
						{
							return LOCTEXT("NewBranchButton_Tooltip", "Create a new branch.");
						}
					}
					return DisabledReason;
					
				})
			.OnClicked(this, &SLoreSourceControlBranchExplorerWidget::OnCreateBranchClicked)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Center)
				[
					SNew(SImage)
					.Image(FRevisionControlStyleManager::Get().GetBrush("RevisionControl.BranchExplorer.NewBranch"))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(FMargin(5, 0, 0, 0))
				[
					SNew(STextBlock)
					.TextStyle(&FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText"))
					.Text(LOCTEXT("NewBranchButton", "New Branch"))
				]
			];
	}

	TSharedRef<SWidget> MakeMergeBranchButton()
	{
		return SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.OnClicked(this, &SLoreSourceControlBranchExplorerWidget::OnMergeBranchClicked)
			.IsEnabled_Lambda([this]() { return Controller->CanMergeBranch(nullptr); })
			.ToolTipText_Lambda([this]() 
				{
					FText NewTooltip;
					if (Controller->CanMergeBranch(nullptr, &NewTooltip))
					{
						NewTooltip = LOCTEXT("MergeBranchButton_Tooltip", "Merge changes from another branch into current branch.");
					}
					return NewTooltip;
				})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Center)
				[
					SNew(SImage)
					.Image(FRevisionControlStyleManager::Get().GetBrush("RevisionControl.BranchExplorer.Merge"))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(FMargin(5, 0, 0, 0))
				[
					SNew(STextBlock)
					.TextStyle(&FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText"))
					.Text(LOCTEXT("MergeBranchButton", "Merge From"))
				]
			];
	}

	TSharedRef<SWidget> MakeRefreshViewButton()
	{
		return SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.OnClicked(this, &SLoreSourceControlBranchExplorerWidget::OnRefreshViewClicked)
			// Disabled rather than hidden, so the toolbar doesn't shift when switching views
			.IsEnabled_Lambda([this]() { return !IsRevisionHistoryShown(); })
			.ToolTipText_Lambda([this]()
				{
					return IsRevisionHistoryShown()
						? LOCTEXT("RefreshViewButton_DisabledTooltip", "Only the Branch Graph can be refreshed.")
						: LOCTEXT("RefreshViewButton_Tooltip", "Refresh the graph view.");
				})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Center)
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Icons.Refresh"))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(FMargin(5, 0, 0, 0))
				[
					SNew(STextBlock)
					.TextStyle(&FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText"))
					.Text(LOCTEXT("RefreshViewButton", "Refresh View"))
				]
			];
	}

	TSharedRef<SWidget> MakeFilterDropDown()
	{
		return SNew(SComboButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ButtonContent()
			[
				SNew(SImage)
				.Image(FAppStyle::Get().GetBrush("Icons.filter"))
			]
			.MenuContent()
			[
				GenerateFilterMenuContent()
			];
	}

	TSharedRef<SWidget> MakeSearchField()
	{
		return SNew(SSearchBox);
	}

	TSharedRef<SWidget> MakeDockInLayoutButton()
	{
		return SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ToolTipText(LOCTEXT("DockButton_Tooltip", "Docks this branch explorer in the current layout."))
			.ContentPadding(FMargin(1.f, 0.f))
			.OnClicked(this, &SLoreSourceControlBranchExplorerWidget::OnDockInLayoutButtonClicked)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(4.0f, 0.0f)
				[
					SNew(SImage)
					.ColorAndOpacity(FSlateColor::UseForeground())
					.Image(FAppStyle::Get().GetBrush("Icons.Layout"))
				]
				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				.Padding(4.0f, 0.0f)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("DockButton", "Dock in Layout"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			];
	}

	TSharedRef<SWidget> MakeBranchExplorerView()
	{
		constexpr float SplitterHandleSize = 1.0f;
		constexpr float SplitterGrabSize = 8.0f;

		const FSlateBrush* DividerBrush = FAppStyle::Get().GetBrush("Brushes.Background");
		const TAttribute<EVisibility> SidebarVisibility = TAttribute<EVisibility>::CreateLambda([this]() { return AreSidebarsShown() ? EVisibility::Visible : EVisibility::Collapsed; });

		TSharedRef<SWidget> Result = SNew(SVerticalBox)
			.Visibility(this, &SLoreSourceControlBranchExplorerWidget::GetBranchExplorerViewVisibility)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				MakeTopPanel()
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.SeparatorImage(DividerBrush)
				.Thickness(1.f)
				.Orientation(EOrientation::Orient_Horizontal)
			]
			+ SVerticalBox::Slot()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				[
					SAssignNew(Splitter, SSplitter)
					.Orientation(EOrientation::Orient_Horizontal)
					.PhysicalSplitterHandleSize(SplitterHandleSize)
					.HitDetectionSplitterHandleSize(SplitterGrabSize)
					+ SSplitter::Slot()
					[
						// The graph stays laid out under the history, so the CEF loads and fits at its real size
						SNew(SOverlay)
						+ SOverlay::Slot()
						[
							SAssignNew(WebBrowserContainer, SBox)
							.Visibility_Lambda([this]() { return IsRevisionHistoryShown() ? EVisibility::HitTestInvisible : EVisibility::Visible; })
						]
						+ SOverlay::Slot()
						[
							SAssignNew(RevisionHistory, SLoreSourceControlBranchExplorerRevisionHistory)
							.Controller(Controller)
							.Visibility_Lambda([this]() { return IsRevisionHistoryShown() ? EVisibility::Visible : EVisibility::Collapsed; })
						]
					]
					+ SSplitter::Slot()
					.SizeRule(SSplitter::ESizeRule::SizeToContent)
					.MinSize(BranchExplorerUtil::RevisionDetailsMinWidth)
					.Resizable(true)
					.OnSlotResized_Lambda([this](float InWidth) { RevisionDetailsWidth = ClampRevisionDetailsWidth(InWidth); })
					[
						SNew(SBox)
						.Visibility_Lambda([this]() { return IsRevisionDetailsShown() ? EVisibility::Visible : EVisibility::Collapsed; })
						.WidthOverride_Lambda([this]() { return FOptionalSize(ClampRevisionDetailsWidth(RevisionDetailsWidth)); })
						[
							SAssignNew(RevisionDetails, SLoreSourceControlBranchExplorerRevisionDetails)
							.Controller(Controller)
							.OnShowRevisionInOtherView(this, &SLoreSourceControlBranchExplorerWidget::OnShowRevisionInOtherView)
						]
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SSeparator)
					.Visibility(SidebarVisibility)
					.SeparatorImage(DividerBrush)
					.Thickness(1.f)
					.Orientation(EOrientation::Orient_Vertical)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SLoreSourceControlBranchExplorerSidebar)
					.Visibility(SidebarVisibility)
					.Label(LOCTEXT("RevisionDetailsSidebar", "Revision Details"))
					.IsPanelExpanded_Lambda([this]() { return bIsRevisionDetailsExpanded; })
					.OnClicked(this, &SLoreSourceControlBranchExplorerWidget::OnRevisionDetailsSidebarClicked)
				]
			];

		// The consolidated view keeps the tree in the Branch Selector instead
		if (!Controller->IsConsolidatedView())
		{
			Splitter->AddSlot(0)
			.SizeRule(SSplitter::ESizeRule::SizeToContent)
			.MinSize(BranchExplorerUtil::BranchTreeMinWidth)
			.Resizable(true)
			.OnSlotResized(this, &SLoreSourceControlBranchExplorerWidget::OnBranchTreeResized)
			[
				SNew(SBox)
				.WidthOverride(this, &SLoreSourceControlBranchExplorerWidget::GetBranchTreeWidth)
				[
					MakeBranchTree()
				]
			];
		}

		if (IsAvailableLoreSourceControl())
		{
			CreateWebBrowser();
		}

		return Result;
	}

	/** Constructs the empty view, visible when there is no revision control */
	TSharedRef<SWidget> MakeNoRevisionControlView()
	{
		return SNew(SVerticalBox)
			.Visibility(this, &SLoreSourceControlBranchExplorerWidget::GetNoRevisionControlViewVisibility)
			+ SVerticalBox::Slot()
			.FillHeight(1.f)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.f)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("NoRevisionControl", "Connect to Lore."))
				]
			];
	}

	/** While only local branches are listed, personal branch owners are only partially known, so the filters are disabled */
	static bool IsBranchListLocalOnly()
	{
		// Owned by the Lore module, which this module cannot reference
		const IConsoleVariable* RemoteBranchesEnabled = IConsoleManager::Get().FindConsoleVariable(TEXT("Lore.BranchExplorer.RemoteBranchesEnabled"));
		return RemoteBranchesEnabled != nullptr && !RemoteBranchesEnabled->GetBool();
	}

	TSharedRef<SWidget> GenerateFilterMenuContent()
	{
		FMenuBuilder MenuBuilder(true, nullptr);
		TSharedRef<FLoreBranchExplorerFilter> ViewFilter = Controller->GetViewFilter();
		const TArray<FLoreBranchExplorerUserData> PersonalBranchOwners = Controller->GetPersonalBranchOwners();

		MenuBuilder.BeginSection(NAME_None, LOCTEXT("FilterBranches_SectionHeader", "Automatic personal branches"));

		MenuBuilder.AddMenuEntry(
			LOCTEXT("ResetFilters_Label", "Reset filters"),
			IsBranchListLocalOnly()
				? LOCTEXT("ResetFilters_LocalOnly_Tooltip", "Unavailable")
				: LOCTEXT("ResetFilters_Tooltip", "Reset filters to default values"),
			FSlateIcon(FRevisionControlStyleManager::Get().GetStyleSetName(), "RevisionControl.Filter.ResetToDefault"),
			FUIAction(
				FExecuteAction::CreateSPLambda(this, [this, ViewFilter]()
					{
						ViewFilter->bShowAllPersonalBranches = false;
						ViewFilter->ShownPersonalBranchOwners.Empty();
						OnViewFilterChanged();
					}
				),
				FCanExecuteAction::CreateSPLambda(this, []() { return !IsBranchListLocalOnly(); })
			),
			NAME_None,
			EUserInterfaceActionType::CollapsedButton);

		MenuBuilder.AddSubMenu(
			LOCTEXT("PersonalBranchShowAll_Label", "Show Personal Branches"),
			IsBranchListLocalOnly()
				? LOCTEXT("PersonalBranchShowAll_LocalOnly_Tooltip", "Unavailable")
				: LOCTEXT("PersonalBranchShowAll_Tooltip", "Show other team member's personal branches"),
			FNewMenuDelegate::CreateSP(this, &SLoreSourceControlBranchExplorerWidget::GenerateUsersFilterSubmenu),
			FUIAction(
				FExecuteAction::CreateSPLambda(this, [this, ViewFilter, PersonalBranchOwners]()
					{
						ViewFilter->bShowAllPersonalBranches = !ViewFilter->bShowAllPersonalBranches;
						ViewFilter->ShownPersonalBranchOwners.Empty();
						OnViewFilterChanged();
					}),
				FCanExecuteAction::CreateSPLambda(this, []() { return !IsBranchListLocalOnly(); }),
				FGetActionCheckState::CreateSPLambda(this, [ViewFilter, PersonalBranchOwners]()
					{ 
						if (ViewFilter->bShowAllPersonalBranches)
						{
							return ECheckBoxState::Checked;
						}
						else if (ViewFilter->ShownPersonalBranchOwners.Num() > 0)
						{
							return ECheckBoxState::Undetermined;
						}
						return ECheckBoxState::Unchecked;
					})
			),
			NAME_None,
			EUserInterfaceActionType::ToggleButton);

		MenuBuilder.EndSection();

		return MenuBuilder.MakeWidget();
	}

	void GenerateUsersFilterSubmenu(FMenuBuilder& MenuBuilder)
	{
		TSharedRef<FLoreBranchExplorerFilter> ViewFilter = Controller->GetViewFilter();
		const TArray<FLoreBranchExplorerUserData> PersonalBranchOwners = Controller->GetPersonalBranchOwners();

		MenuBuilder.BeginSection(TEXT("PersonalBranchFilterByUser"), LOCTEXT("PersonalBranchFilterByUser_Section", "Personal branches"));
		MenuBuilder.AddSearchWidget();

		if (PersonalBranchOwners.Num() > 0)
		{
			for (const FLoreBranchExplorerUserData& Owner : PersonalBranchOwners)
			{
				MenuBuilder.AddMenuEntry(
					FText::FromString(Owner.DisplayName),
					FText::FromString(Owner.Id),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateSPLambda(this, [this, PersonalBranchOwners, Owner, ViewFilter]()
							{
								if (ViewFilter->bShowAllPersonalBranches)
								{
									// "Show All" option was enabled and now a single user has been disabled.
									// Set "Show All" to false and build the detailed list.
									ViewFilter->ShownPersonalBranchOwners = PersonalBranchOwners;
									ViewFilter->bShowAllPersonalBranches = false;
								}

								if (ViewFilter->ShownPersonalBranchOwners.Contains(Owner))
								{
									ViewFilter->ShownPersonalBranchOwners.Remove(Owner);
								}
								else
								{
									ViewFilter->ShownPersonalBranchOwners.Add(Owner);

									// In case we just enabled the last missing element to enable all, set "Show All" to true
									if (ViewFilter->ShownPersonalBranchOwners.Num() == PersonalBranchOwners.Num())
									{
										ViewFilter->bShowAllPersonalBranches = true;
										ViewFilter->ShownPersonalBranchOwners.Empty();
									}
								}
								OnViewFilterChanged();
							}),
						FCanExecuteAction::CreateSPLambda(this, []() { return !IsBranchListLocalOnly(); }),
						FIsActionChecked::CreateSPLambda(this, [Owner, ViewFilter]()
							{
								return ViewFilter->bShowAllPersonalBranches || ViewFilter->ShownPersonalBranchOwners.Contains(Owner);
							})
					),
					NAME_None,
					EUserInterfaceActionType::ToggleButton);
			}
		}
		else
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("PersonalBranchFilterByUser_Empty", "No user available"),
				FText(),
				FSlateIcon(),
				FUIAction(
					FExecuteAction(),
					FCanExecuteAction::CreateLambda([]() { return false; })
				),
				NAME_None,
				EUserInterfaceActionType::CollapsedButton);
		}

		MenuBuilder.EndSection();
	}

	TSharedRef<SWidget> GenerateModuleListDropdownMenu()
	{
		const TArray<FString> RepositoryRoots = Controller->GetRepositoryRoots();

		FLoreModuleMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/true, nullptr);
		for (const FString& RepositoryRoot : RepositoryRoots)
		{
			MenuBuilder.AddModuleEntry(
				RepositoryRoot,
				GetModuleInspectionStatusIcon(RepositoryRoot),
				FUIAction(
					FExecuteAction::CreateSPLambda(this, [this, RepositoryRoot]() { Controller->SwitchRepository(RepositoryRoot); }),
					FCanExecuteAction::CreateSPLambda(this, [this, RepositoryRoot]() { return Controller->CanSwitchRepository(RepositoryRoot); })
				),
				TAttribute<bool>::CreateSPLambda(this, [this, RepositoryRoot]() { return Controller->IsRepositoryModified(RepositoryRoot); }),
				TAttribute<bool>::CreateSPLambda(this, [this, RepositoryRoot]() { return Controller->IsRepositoryRewound(RepositoryRoot); })
			);
		}
		return MenuBuilder.MakeWidget();
	}

	TSharedPtr<SWidget> GenerateBranchListContextMenu()
	{
		// Branch Selector rows open their actions from their chevron instead
		if (Controller->IsConsolidatedView())
		{
			return nullptr;
		}

		if (BranchTreeView->GetNumItemsSelected() > 0)
		{
			if (TSharedPtr<FLoreBranchExplorerBranchData> TargetBranch = BranchTreeView->GetSelectedItems()[0])
			{
				FMenuBuilder MenuBuilder(true, nullptr);

				// Switch to branch
				{
					FText ErrorMessage;
					const bool bCanSwitchBranch = Controller->CanSwitchBranch(TargetBranch.ToSharedRef(), &ErrorMessage);

					const FText Tooltip = bCanSwitchBranch ? LOCTEXT("ContextMenuBranchSwitchToolTip", "Switch to Branch") : ErrorMessage;

					MenuBuilder.AddMenuEntry(
						LOCTEXT("ContextMenuBranchSwitch", "Switch to Branch"),
						Tooltip,
						FSlateIcon(FRevisionControlStyleManager::GetStyleSetName(), "RevisionControl.BranchExplorer.BranchList.Branch"),
						FUIAction(
							FExecuteAction::CreateSPLambda(this, [this, TargetBranch]()
								{
									SwitchToBranch(TargetBranch);
								}
							),
							FCanExecuteAction::CreateSPLambda(this, [bCanSwitchBranch]()
								{
									return bCanSwitchBranch;
								}
							)
						)
					);
				}

				// Merge from branch
				{
					FText ErrorMessage;
					const bool bCanMergeFromBranch = Controller->CanMergeFromBranch(TargetBranch.ToSharedRef(), &ErrorMessage);
					const FText Tooltip = bCanMergeFromBranch ? LOCTEXT("ContextMenuBranchMergeFromToolTip", "Merge from Branch") : ErrorMessage;
					
					MenuBuilder.AddMenuEntry(
						LOCTEXT("ContextMenuBranchMergeFrom", "Merge from Branch"),
						Tooltip,
						FSlateIcon(FRevisionControlStyleManager::GetStyleSetName(), "RevisionControl.BranchExplorer.Merge"),
						FUIAction(
							FExecuteAction::CreateSPLambda(this, [this, TargetBranch]()
								{
									MergeFromBranch(TargetBranch);
								}
							),
							FCanExecuteAction::CreateSPLambda(this, [bCanMergeFromBranch]()
								{
									return bCanMergeFromBranch;
								}
							)
						)
					);
				}

				// Archive or Unarchive branch, mutually exclusive based on archived state
				if (TargetBranch->bDeletedRemote)
				{
					// Unarchive branch
					FText ErrorMessage;
					const bool bCanUnarchiveBranch = Controller->CanUnarchiveBranch(TargetBranch.ToSharedRef(), &ErrorMessage);

					const FText Tooltip = bCanUnarchiveBranch ? LOCTEXT("ContextMenuBranchUnarchiveToolTip", "Unarchive Branch") : ErrorMessage;

					MenuBuilder.AddMenuEntry(
						LOCTEXT("ContextMenuBranchUnarchive", "Unarchive Branch"),
						Tooltip,
						FSlateIcon(FRevisionControlStyleManager::GetStyleSetName(), "RevisionControl.BranchExplorer.Archive"),
						FUIAction(
							FExecuteAction::CreateSPLambda(this, [this, TargetBranch]()
								{
									UnarchiveBranch(TargetBranch);
								}
							),
							FCanExecuteAction::CreateSPLambda(this, [bCanUnarchiveBranch]()
								{
									return bCanUnarchiveBranch;
								}
							)
						)
					);
				}
				else
				{
					// Archive branch
					FText ErrorMessage;
					const bool bCanArchiveBranch = Controller->CanArchiveBranch(TargetBranch.ToSharedRef(), &ErrorMessage);
					const FText Tooltip = bCanArchiveBranch ? LOCTEXT("ContextMenuBranchArchiveToolTip", "Archives the selected branch, hiding it from the active view without deleting it. You can unarchive it later.") : ErrorMessage;

					MenuBuilder.AddMenuEntry(
						LOCTEXT("ContextMenuBranchArchive", "Archive Branch"),
						Tooltip,
						FSlateIcon(FRevisionControlStyleManager::GetStyleSetName(), "RevisionControl.BranchExplorer.Archive"),
						FUIAction(
							FExecuteAction::CreateSPLambda(this, [this, TargetBranch]()
								{
									ArchiveBranch(TargetBranch);
								}
							),
							FCanExecuteAction::CreateSPLambda(this, [bCanArchiveBranch]()
								{
									return bCanArchiveBranch;
								}
							)
						)
					);
				}

				return MenuBuilder.MakeWidget();
			}
		}

		return nullptr;
	}

private:
	/** Other users' personal branches are read-only in the tree */
	bool IsBranchRowEnabled(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranchData) const
	{
		return InBranchData.IsValid() && (InBranchData->WasCreatedBy(Controller->GetUserId()) || !InBranchData->IsPersonal());
	}

	TSharedRef<ITableRow> GenerateBranchListRow(TSharedPtr<FLoreBranchExplorerBranchData> BranchData, const TSharedRef<STableViewBase>& OwningWidget)
	{
		if (Controller->IsConsolidatedView())
		{
			return GenerateBranchSelectorRow(BranchData, OwningWidget);
		}

		return SNew(STableRow<TSharedPtr<FLoreBranchExplorerBranchData>>, OwningWidget)
		.Style(&BranchRowStyle)
		.IsEnabled(IsBranchRowEnabled(BranchData))
		.ToolTipText_Lambda([this, BranchData]() { return GetBranchRowToolTip(BranchData); })
		[
			SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.0f, 0.0f)
				[
					GetBranchIcon(BranchData)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(STextBlock)
					.Text(GetBranchLabel(BranchData))
					.ColorAndOpacity_Lambda([this, BranchData]() { return GetBranchNameColor(BranchData); })
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(2.0f, 0.0f)
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.Check"))
					.DesiredSizeOverride(FVector2D(CoreStyleConstants::Icon16x16))
					.Visibility_Lambda([this, BranchData]()
						{
							if (IsCurrentLocalBranch(BranchData))
							{
								return EVisibility::Visible;
							}
							else
							{
								return EVisibility::Collapsed;
							}
						}
					)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(1.0f, 0.0f)
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.BulletPoint16"))
					.DesiredSizeOverride(FVector2D(CoreStyleConstants::Icon16x16))
					.ColorAndOpacity(FStyleColors::AccentOrange)
					.ToolTipText(LOCTEXT("BranchPending", "You have changes on personal backups here that are not yet committed."))
					.Visibility_Lambda([this, BranchData]()
						{
							if (HasPersonalBranch(BranchData))
							{
								return EVisibility::Visible;
							}
							else
							{
								return EVisibility::Collapsed;
							}
						}
					)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(1.0f, 0.0f)
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.BulletPoint16"))
					.DesiredSizeOverride(FVector2D(CoreStyleConstants::Icon16x16))
					.ColorAndOpacity(FStyleColors::AccentGreen)
					.ToolTipText_Lambda([this, BranchData]()
						{
							if (IsCurrentPersonalBranch(BranchData))
							{
								return LOCTEXT("BranchCurrentBackup", "You are currently working on the changes in this personal backup.");
							}
							if (IsCurrentLocalBranch(BranchData) && !HasPersonalBranch(BranchData))
							{
								return LOCTEXT("BranchCurrent", "You are currently working on this branch.");
							}
							return FText::GetEmpty();
						})
					.Visibility_Lambda([this, BranchData]()
						{
							if (IsCurrentPersonalBranch(BranchData) || (IsCurrentLocalBranch(BranchData) && !HasPersonalBranch(BranchData)))
							{
								return EVisibility::Visible;
							}
							else
							{
								return EVisibility::Collapsed;
							}
						}
					)
				]
		];
	}

	/** Name with an archived suffix, backup dot, the viewed or synced icon, then the chevron opening the branch's actions */
	TSharedRef<ITableRow> GenerateBranchSelectorRow(TSharedPtr<FLoreBranchExplorerBranchData> BranchData, const TSharedRef<STableViewBase>& OwningWidget)
	{
		using FBranchRow = STableRow<TSharedPtr<FLoreBranchExplorerBranchData>>;

		TSharedRef<FBranchRow> Row = SNew(FBranchRow, OwningWidget)
			.Style(&BranchSelectorRowStyle)
			.IsEnabled(IsBranchRowEnabled(BranchData))
			.ToolTipText_Lambda([this, BranchData]() { return GetBranchRowToolTip(BranchData); });

		const bool bIsArchived = BranchData.IsValid() && BranchData->bDeletedRemote;
		const TWeakPtr<FBranchRow> WeakRow = Row;

		TSharedRef<SButton> ActionsButton = SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "NoBorder")
			.ContentPadding(0.f)
			// Out of the Tab order, the keyboard opens the actions with Right on the row
			.IsFocusable(false)
			.OnHovered(this, &SLoreSourceControlBranchExplorerWidget::OnBranchActionsButtonHovered, BranchData)
			.OnClicked(this, &SLoreSourceControlBranchExplorerWidget::OnBranchActionsButtonClicked, BranchData);
		const TWeakPtr<SButton> WeakActionsButton = ActionsButton;
		ActionsButton->SetContent(
			SNew(SBox)
			.WidthOverride(16.f)
			.HeightOverride(24.f)
			// Centered, as filling the box would stretch the icon to the row's height
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.Image(FAppStyle::Get().GetBrush("Icons.ChevronRight"))
				.DesiredSizeOverride(FVector2D(CoreStyleConstants::Icon16x16))
				.ColorAndOpacity_Lambda([WeakActionsButton]()
					{
						const TSharedPtr<SButton> Button = WeakActionsButton.Pin();
						const bool bIsHighlighted = Button.IsValid() && Button->IsHovered();
						return FSlateColor(FStyleColors::ForegroundHover.GetSpecifiedColor().CopyWithNewOpacity(bIsHighlighted ? 1.f : 0.7f));
					})
			]);

		Row->SetContent(
			SNew(SBorder)
			.BorderImage(FAppStyle::GetNoBrush())
			.Padding(0.f)
			// As in a menu, moving onto another row closes the open row's actions
			.OnMouseMove(this, &SLoreSourceControlBranchExplorerWidget::OnBranchSelectorRowMouseMove, BranchData)
			[
				SNew(SBox)
				.HeightOverride(24.f)
				.Padding(0.f, 0.f, 12.f, 0.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(bIsArchived
							? FText::Format(LOCTEXT("ArchivedBranchRowLabel", "{0} [Archived]"), GetBranchDisplayName(BranchData))
							: GetBranchDisplayName(BranchData))
						.HighlightText(this, &SLoreSourceControlBranchExplorerWidget::GetBranchSearchHighlightText)
						.ColorAndOpacity_Lambda([this, BranchData, bIsArchived, WeakRow]()
							{
								if (!bIsArchived)
								{
									return GetBranchNameColor(BranchData);
								}
								// Muted unless highlighted, where it would be hard to read
								const TSharedPtr<FBranchRow> PinnedRow = WeakRow.Pin();
								const bool bIsHighlighted = PinnedRow.IsValid() && (PinnedRow->IsHovered() || PinnedRow->IsSelected());
								return bIsHighlighted ? FSlateColor::UseForeground() : FStyleColors::Hover2;
							})
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.f, 0.f, 0.f, 0.f)
					[
						MakeBackupDot(BranchData)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(8.f, 0.f, 0.f, 0.f)
					[
						SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("Icons.Visible"))
						.DesiredSizeOverride(FVector2D(CoreStyleConstants::Icon12x12))
						.ColorAndOpacity(FSlateColor::UseForeground())
						.ToolTipText(LOCTEXT("BranchSelector_Viewing", "Currently viewing"))
						.Visibility_Lambda([this, BranchData]()
							{
								return BranchData.IsValid() && BranchData->Id == Controller->GetSelectedBranchId() && !IsCurrentLocalBranch(BranchData)
									? EVisibility::Visible
									: EVisibility::Collapsed;
							})
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(8.f, 0.f, 0.f, 0.f)
					[
						SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("Icons.Check"))
						.DesiredSizeOverride(FVector2D(CoreStyleConstants::Icon12x12))
						.ColorAndOpacity(FSlateColor::UseForeground())
						.ToolTipText(LOCTEXT("BranchSelector_Synced", "Currently synced"))
						.Visibility_Lambda([this, BranchData]() { return IsCurrentLocalBranch(BranchData) ? EVisibility::Visible : EVisibility::Collapsed; })
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.HAlign(HAlign_Right)
					.VAlign(VAlign_Center)
					.Padding(8.f, 0.f, 0.f, 0.f)
					[
						ActionsButton
					]
				]
			]);

		return Row;
	}

	FText GetBranchRowToolTip(const TSharedPtr<FLoreBranchExplorerBranchData>& BranchData) const
	{
		if (!BranchData.IsValid())
		{
			return FText::GetEmpty();
		}
		return BranchData->IsPersonal()
			? FText::Format(LOCTEXT("BranchBackup", "{0}\nA personal backup containing changes that have not been committed."), FText::FromString(BranchData->Name))
			: FText::FromString(BranchData->Name);
	}

	bool HasPersonalBranch(const TSharedPtr<FLoreBranchExplorerBranchData>& BranchData)
	{
		if (BranchData.IsValid())
		{
			const FString& UserId = Controller->GetUserId();
			if (TArray<TSharedPtr<FLoreBranchExplorerBranchData>>* FoundChildren = BranchParentToChildrenMap.Find(BranchData->Id))
			{
				for (const TSharedPtr<FLoreBranchExplorerBranchData>& CurrentBranch : *FoundChildren)
				{
					if (CurrentBranch.IsValid() && CurrentBranch->IsPersonal() && CurrentBranch->WasCreatedBy(UserId))
					{
						return true;
					}
				}
			}
		}
		return false;
	}

	bool HasNonPersonalBranch(const TSharedPtr<FLoreBranchExplorerBranchData>& BranchData)
	{
		if (BranchData.IsValid())
		{
			if (TArray<TSharedPtr<FLoreBranchExplorerBranchData>>* FoundChildren = BranchParentToChildrenMap.Find(BranchData->Id))
			{
				for (const TSharedPtr<FLoreBranchExplorerBranchData>& CurrentBranch : *FoundChildren)
				{
					if (CurrentBranch.IsValid() && !CurrentBranch->IsPersonal())
					{
						return true;
					}
				}
			}
		}
		return false;
	}

	bool IsCurrentLocalBranch(const TSharedPtr<FLoreBranchExplorerBranchData>& BranchData)
	{
		if (BranchData.IsValid() && BranchData->Id == Controller->GetLocalBranchId(Controller->GetRepositoryRoot()))
		{
			return true;
		}
		return false;
	}

	bool IsCurrentPersonalBranch(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranchData)
	{
		if (InBranchData.IsValid() && InBranchData->IsPersonal())
		{
			return InBranchData->Id == Controller->GetBranchId(Controller->GetRepositoryRoot());
		}
		return false;
	}

	bool ShouldShowPersonalBranch(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranchData) const
	{
		if (!InBranchData.IsValid())
		{
			return false;
		}
		if (!InBranchData->IsPersonal())
		{
			return false;
		}

		const TSharedRef<FLoreBranchExplorerFilter> ViewFilter = Controller->GetViewFilter();
		return InBranchData->CreatedBy.Id == Controller->GetUserId()
			|| ViewFilter->bShowAllPersonalBranches
			|| ViewFilter->ShownPersonalBranchOwners.Contains(InBranchData->CreatedBy);
	}

	bool ShouldShowBranch(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranchData) const
	{
		if (!InBranchData.IsValid())
		{
			return false;
		}

		// If a branch is archived, it should not be shown, unless there is an unarchived child branch in its hierarchy that should be shown.
		if (InBranchData->bDeletedRemote)
		{
			const FString& CurrentBranchId = Controller->GetBranchId(Controller->GetRepositoryRoot());
			const FString& CurrentLocalBranchId = Controller->GetLocalBranchId(Controller->GetRepositoryRoot());
			const TSharedPtr<FLoreBranchExplorerBranchData> CurrentBranchData = Controller->GetBranchData(CurrentBranchId);
			const bool bIsInCurrentStack = CurrentBranchData.IsValid() && CurrentBranchData->HasParentRecursive(InBranchData->Id);
			const TArray<FString> VisibleArchivedBranchIds = Controller->GetVisibleArchivedBranchIds();
			const FString SelectedBranchId = Controller->GetSelectedBranchId();
			const bool bIsExplicitlyVisible = VisibleArchivedBranchIds.Contains(InBranchData->Id) || InBranchData->Id == SelectedBranchId;
			if (InBranchData->Id != CurrentBranchId && InBranchData->Id != CurrentLocalBranchId && !bIsInCurrentStack && !bIsExplicitlyVisible)
			{
				bool bFoundVisibleChildBranch = false;
				for (const TSharedPtr<FLoreBranchExplorerBranchData>& BranchData : Branches)
				{
					const bool bIsHidden = BranchData->IsPersonal() ? !ShouldShowPersonalBranch(BranchData) : false;
					// An explicitly visible archived descendant is shown, so its ancestors must be too
					const bool bIsArchived = BranchData->bDeletedRemote
						&& !VisibleArchivedBranchIds.Contains(BranchData->Id) && BranchData->Id != SelectedBranchId;
					const bool bIsChildInHierarchy = BranchData->HasParentRecursive(InBranchData->Id);
					if (!bIsHidden && !bIsArchived && bIsChildInHierarchy)
					{
						bFoundVisibleChildBranch = true;
						break;
					}
				}

				if (!bFoundVisibleChildBranch)
				{
					return false;
				}
			}
		}

		if (InBranchData->IsPersonal())
		{
			if (!ShouldShowPersonalBranch(InBranchData))
			{
				return false;
			}
		}

		return true;
	}

	void GenerateChildItems(TSharedPtr<FLoreBranchExplorerBranchData> BranchData, TArray<TSharedPtr<FLoreBranchExplorerBranchData>>& BranchChildren)
	{
		if (!BranchData.IsValid())
		{
			return;
		}

		TArray<TSharedPtr<FLoreBranchExplorerBranchData>>* FoundChildren = BranchParentToChildrenMap.Find(BranchData->Id);
		if (!FoundChildren)
		{
			return;
		}

		if (IsSearchingBranches())
		{
			BranchChildren = FoundChildren->FilterByPredicate([this](const TSharedPtr<FLoreBranchExplorerBranchData>& Child) { return BranchSearchShownIds.Contains(Child->Id); });
			return;
		}

		BranchChildren = *FoundChildren;
	}

	/** Adds the branch to the search's shown branches when it or a branch under it matches, returning whether it did */
	bool CollectBranchSearchMatches(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranch)
	{
		// Personal branches are labeled by owner, so their real name is matched too
		bool bIsShown = GetBranchDisplayName(InBranch).ToString().Contains(BranchSearchText) || InBranch->Name.Contains(BranchSearchText);
		if (const TArray<TSharedPtr<FLoreBranchExplorerBranchData>>* Children = BranchParentToChildrenMap.Find(InBranch->Id))
		{
			for (const TSharedPtr<FLoreBranchExplorerBranchData>& Child : *Children)
			{
				bIsShown |= CollectBranchSearchMatches(Child);
			}
		}

		if (bIsShown)
		{
			BranchSearchShownIds.Add(InBranch->Id);
		}
		return bIsShown;
	}

	void SortChildItems(TArray<TSharedPtr<FLoreBranchExplorerBranchData>>& UnorderedChildren)
	{
		// Sort children:
		// My personal branches > Other personal branches > Other non-personal branch
		auto Priority = [UserId = Controller->GetUserId()](const TSharedPtr<FLoreBranchExplorerBranchData> BranchData) -> int32
			{
				// My personal branches
				if (BranchData->IsPersonal() && BranchData->WasCreatedBy(UserId)) return 0;
				// Others personal branches
				if (BranchData->IsPersonal()) return 1;
				// Non personal branches
				return 2;
			};
		Algo::Sort(UnorderedChildren, 
			[this, Priority](TSharedPtr<FLoreBranchExplorerBranchData> A, TSharedPtr<FLoreBranchExplorerBranchData> B)
			{
				const int32 PriorityA = Priority(A);
				const int32 PriorityB = Priority(B);

				if (PriorityA != PriorityB)
				{
					return PriorityA < PriorityB;
				}

				// Ultimately, sort by display name
				return GetBranchDisplayName(A).ToString() < GetBranchDisplayName(B).ToString();
			});
	}

	FReply OnCreateBranchClicked()
	{
		TSharedRef<FLoreBranchExplorerCreateBranchDialog> Dialog = MakeShared<FLoreBranchExplorerCreateBranchDialog>();
		Dialog->Initialize(Controller);
		Dialog->Show();
		return FReply::Handled();
	}

	FReply OnMergeBranchClicked()
	{
		if (TSharedPtr<FLoreBranchExplorerBranchData> LocalBranch = Controller->GetBranchData(Controller->GetLocalBranchId(Controller->GetRepositoryRoot())))
		{
			TSharedRef<FLoreBranchExplorerMergeBranchDialog> Dialog = MakeShared<FLoreBranchExplorerMergeBranchDialog>();
			Dialog->Initialize(Controller, LocalBranch);
			Dialog->Show();
		}
		return FReply::Handled();
	}

	FReply OnRefreshViewClicked()
	{
		RefreshGraphView();
		return FReply::Handled();
	}

	void OnFocusRequested()
	{
		const FString RepositoryRoot = Controller->GetRepositoryRoot();
		FocusRevisionInGraph(Controller->GetBranchId(RepositoryRoot), Controller->GetRevisionId(RepositoryRoot));
	}

	/** Focuses the graph on the given revision, selected for Revision Details without opening them, or highlights the whole branch when empty */
	void FocusRevisionInGraph(const FString& InBranchId, const FString& InRevisionId)
	{
		if (Hooks != nullptr)
		{
			// Whatever asked for the focus usually selected the revision already
			if (Controller->IsConsolidatedView() && !InRevisionId.IsEmpty() && InRevisionId != Controller->GetSelectedRevisionId())
			{
				Controller->SelectRevision(InBranchId, InRevisionId);
			}

			FBranchExplorerFocusRevisionEventData EventData = {
				InBranchId,
				InRevisionId
			};
			Hooks->SendEvent(TEXT(""), TEXT("editor:event"), TEXT("focusRevision"), EventData);
		}
	}

	void OnBranchTreeClick(TSharedPtr<FLoreBranchExplorerBranchData> SelectedBranch)
	{
		if (SelectedBranch.IsValid())
		{
			Controller->HighlightBranch(SelectedBranch.ToSharedRef());
		}
	}

	void OnBranchTreeExpansionChanged(TSharedPtr<FLoreBranchExplorerBranchData> InItem, bool bInExpanded)
	{
		if (!bIsUpdatingTreeView)
		{
			SaveExpandedBranches();
		}
	}

	void OnBranchTreeDoubleClick(TSharedPtr<FLoreBranchExplorerBranchData> SelectedBranch)
	{
		// Branch Selector rows switch from their chevron's actions instead
		if (!Controller->IsConsolidatedView())
		{
			SwitchToBranch(SelectedBranch);
		}
	}

	FReply OnBranchTreeKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
	{
		if (!IsBranchSelectorOpen())
		{
			return FReply::Unhandled();
		}

		const FKey Key = InKeyEvent.GetKey();

		// Handled before the menu stack's own Escape, which would drop the focus the closing popup returns to the field
		if (Key == EKeys::Escape)
		{
			if (BranchActionsMenu.IsValid())
			{
				CloseBranchActions();
			}
			else
			{
				BranchSelector->SetIsOpen(false);
			}
			return FReply::Handled();
		}

		// Actions opened by hovering leave the focus on the row, where Left closes them too
		if (Key == EKeys::Left && BranchActionsMenu.IsValid())
		{
			CloseBranchActions();
			return FReply::Handled();
		}

		const TArray<TSharedPtr<FLoreBranchExplorerBranchData>> SelectedItems = BranchTreeView->GetSelectedItems();
		const TSharedPtr<FLoreBranchExplorerBranchData> SelectedBranch = SelectedItems.IsEmpty() ? nullptr : SelectedItems[0];

		if (Key == EKeys::Enter)
		{
			// Keyboard navigation still reaches disabled rows
			if (IsBranchRowEnabled(SelectedBranch))
			{
				OnBranchTreeClick(SelectedBranch);
			}
			return FReply::Handled();
		}

		if (Key == EKeys::Up && !ParentBranchListItems.IsEmpty() && SelectedBranch == ParentBranchListItems[0])
		{
			return FReply::Handled().SetUserFocus(BranchSelectorSearchBox.ToSharedRef(), EFocusCause::SetDirectly);
		}

		// Right expands a collapsed row first, then opens its actions
		if (Key == EKeys::Right && SelectedBranch.IsValid() && (!HasChildBranches(SelectedBranch) || BranchTreeView->IsItemExpanded(SelectedBranch)))
		{
			return FocusFirstBranchAction(OpenBranchActions(SelectedBranch));
		}

		// Rather than collapse a search's rows, Left goes to the parent
		if (Key == EKeys::Left && SelectedBranch.IsValid() && IsSearchingBranches())
		{
			if (const TSharedPtr<FLoreBranchExplorerBranchData> ParentBranch = Controller->GetBranchData(SelectedBranch->ParentId))
			{
				BranchTreeView->SetSelection(ParentBranch, ESelectInfo::OnNavigation);
			}
			return FReply::Handled();
		}

		return FReply::Unhandled();
	}

	void OnBranchActionsButtonHovered(TSharedPtr<FLoreBranchExplorerBranchData> InBranch)
	{
		OpenBranchActions(InBranch);
	}

	FReply OnBranchActionsButtonClicked(TSharedPtr<FLoreBranchExplorerBranchData> InBranch)
	{
		OpenBranchActions(InBranch);
		return FReply::Handled();
	}

	FReply OnBranchSelectorRowMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent, TSharedPtr<FLoreBranchExplorerBranchData> InBranch)
	{
		if (InBranch.IsValid() && InBranch->Id != BranchActionsBranchId)
		{
			CloseBranchActions();
		}
		return FReply::Unhandled();
	}

	/** Opens the branch's actions beside the Branch Selector, closing another row's, and returns them */
	TSharedPtr<SLoreBranchActionsMenu> OpenBranchActions(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranch)
	{
		if (!InBranch.IsValid() || !IsBranchSelectorOpen() || !IsBranchRowEnabled(InBranch))
		{
			return nullptr;
		}

		if (InBranch->Id == BranchActionsBranchId && BranchActionsMenu.IsValid())
		{
			return BranchActionsMenuContent.Pin();
		}
		CloseBranchActions();

		const TSharedPtr<ITableRow> Row = BranchTreeView->WidgetFromItem(InBranch);
		if (!Row.IsValid())
		{
			return nullptr;
		}

		const TSharedRef<SWidget> RowWidget = Row->AsWidget();
		FWidgetPath RowPath;
		if (!FSlateApplication::Get().FindPathToWidget(RowWidget, RowPath))
		{
			return nullptr;
		}

		// Highlights the row acted on, which is also where Left and Escape return to
		BranchTreeView->SetSelection(InBranch, ESelectInfo::Direct);

		const TSharedRef<SLoreBranchActionsMenu> Content = SNew(SLoreBranchActionsMenu)
			.Actions(MakeBranchActions(InBranch.ToSharedRef()))
			.OnBack(this, &SLoreSourceControlBranchExplorerWidget::OnBranchActionsBack);

		// A submenu opens past the anchor's right edge, or flips to end before its left one, so the anchor spans the popup plus the gap
		const FGeometry& PopupGeometry = BranchSelectorPopup->GetTickSpaceGeometry();
		const FSlateRect PopupRect = PopupGeometry.GetLayoutBoundingRect();
		const FSlateRect RowRect = RowWidget->GetTickSpaceGeometry().GetLayoutBoundingRect();
		const float Gap = 3.f * PopupGeometry.Scale;
		const FVector2f AnchorPosition(PopupRect.Left - Gap, RowRect.Top);
		const FVector2f AnchorSize(PopupRect.Right - PopupRect.Left + 2.f * Gap, RowRect.Bottom - RowRect.Top);

		const TSharedPtr<IMenu> Menu = FSlateApplication::Get().PushMenu(RowWidget, RowPath, Content, AnchorPosition,
			FPopupTransitionEffect(FPopupTransitionEffect::SubMenu), /*bFocusImmediately*/ false, AnchorSize);
		if (!Menu.IsValid())
		{
			return nullptr;
		}

		Menu->GetOnMenuDismissed().AddSP(this, &SLoreSourceControlBranchExplorerWidget::OnBranchActionsDismissed);
		BranchActionsMenu = Menu;
		BranchActionsMenuContent = Content;
		BranchActionsBranchId = InBranch->Id;
		return Content;
	}

	void CloseBranchActions()
	{
		if (const TSharedPtr<IMenu> Menu = BranchActionsMenu.Pin())
		{
			Menu->Dismiss();
		}
		BranchActionsMenu.Reset();
		BranchActionsMenuContent.Reset();
		BranchActionsBranchId.Reset();
	}

	void OnBranchActionsDismissed(TSharedRef<IMenu> InMenu)
	{
		if (BranchActionsMenu.Pin().Get() == &InMenu.Get())
		{
			BranchActionsMenu.Reset();
			BranchActionsMenuContent.Reset();
			BranchActionsBranchId.Reset();
		}
	}

	FReply OnBranchActionsBack()
	{
		// Focus moves first, so the menu stack sees it stay in the Branch Selector rather than leave the menus
		FSlateApplication::Get().SetKeyboardFocus(BranchTreeView, EFocusCause::SetDirectly);
		CloseBranchActions();
		return FReply::Handled();
	}

	static FReply FocusFirstBranchAction(const TSharedPtr<SLoreBranchActionsMenu>& InMenu)
	{
		return InMenu.IsValid() ? InMenu->FocusFirstAction() : FReply::Handled();
	}

	/** Switch, Preview, Archive or Unarchive, and Merge from; the owner can archive a personal branch they are not on */
	TArray<FLoreBranchAction> MakeBranchActions(const TSharedRef<FLoreBranchExplorerBranchData>& InBranch)
	{
		TArray<FLoreBranchAction> Actions;
		const TSharedPtr<FLoreBranchExplorerBranchData> Branch = InBranch;
		const auto AddAction = [this, &Actions](const FText& InLabel, const FSlateBrush* InIcon, bool bInIsEnabled, const FText& InToolTip, TFunction<void()>&& InRun)
		{
			Actions.Add({ InLabel, InToolTip, InIcon, bInIsEnabled, FSimpleDelegate::CreateSPLambda(this, [this, Run = MoveTemp(InRun)]()
				{
					BranchSelector->SetIsOpen(false);
					Run();
				}) });
		};

		{
			FText ErrorMessage;
			const bool bCanSwitchBranch = Controller->CanSwitchBranch(InBranch, &ErrorMessage);
			AddAction(
				LOCTEXT("ContextMenuBranchSwitch", "Switch to Branch"),
				FAppStyle::Get().GetBrush("GraphEditor.Switch_16x"),
				bCanSwitchBranch,
				bCanSwitchBranch ? LOCTEXT("ContextMenuBranchSwitchToolTip", "Switch to Branch") : ErrorMessage,
				[this, Branch]() { SwitchToBranch(Branch); });
		}

		{
			const bool bCanPreviewBranch = InBranch->Id != Controller->GetSelectedBranchId();
			AddAction(
				LOCTEXT("BranchActionPreview", "Preview Branch"),
				FAppStyle::Get().GetBrush("Icons.Visible"),
				bCanPreviewBranch,
				bCanPreviewBranch
					? LOCTEXT("BranchActionPreviewToolTip", "View this branch without switching to it")
					: LOCTEXT("BranchActionPreviewViewed", "You are already viewing this branch."),
				[this, Branch]() { OnBranchTreeClick(Branch); });
		}

		const FSlateBrush* ArchiveIcon = FRevisionControlStyleManager::Get().GetBrush("RevisionControl.BranchExplorer.Archive");
		if (InBranch->bDeletedRemote)
		{
			FText ErrorMessage;
			bool bCanUnarchiveBranch = false;
			if (InBranch->IsPersonal())
			{
				ErrorMessage = LOCTEXT("BranchActionUnarchivePersonal", "Can't unarchive this branch because it's a personal backup branch.");
			}
			else
			{
				bCanUnarchiveBranch = Controller->CanUnarchiveBranch(InBranch, &ErrorMessage);
			}
			AddAction(
				LOCTEXT("ContextMenuBranchUnarchive", "Unarchive Branch"),
				ArchiveIcon,
				bCanUnarchiveBranch,
				bCanUnarchiveBranch ? LOCTEXT("ContextMenuBranchUnarchiveToolTip", "Unarchive Branch") : ErrorMessage,
				[this, Branch]() { UnarchiveBranch(Branch); });
		}
		else
		{
			FText ErrorMessage;
			const bool bCanArchiveBranch = Controller->CanArchiveBranch(InBranch, &ErrorMessage);
			const FText ArchiveToolTip = InBranch->IsPersonal()
				? LOCTEXT("BranchActionArchivePersonalToolTip", "Archives your personal backup branch, discarding the changes saved on it. It can't be unarchived.")
				: LOCTEXT("ContextMenuBranchArchiveToolTip", "Archives the selected branch, hiding it from the active view without deleting it. You can unarchive it later.");
			AddAction(
				LOCTEXT("ContextMenuBranchArchive", "Archive Branch"),
				ArchiveIcon,
				bCanArchiveBranch,
				bCanArchiveBranch ? ArchiveToolTip : ErrorMessage,
				[this, Branch]() { ArchiveBranch(Branch); });
		}

		{
			FText ErrorMessage;
			const bool bCanMergeFromBranch = Controller->CanMergeFromBranch(InBranch, &ErrorMessage);
			AddAction(
				LOCTEXT("ContextMenuBranchMergeFrom", "Merge from Branch"),
				FRevisionControlStyleManager::Get().GetBrush("RevisionControl.BranchExplorer.Merge"),
				bCanMergeFromBranch,
				bCanMergeFromBranch ? LOCTEXT("ContextMenuBranchMergeFromToolTip", "Merge from Branch") : ErrorMessage,
				[this, Branch]() { MergeFromBranch(Branch); });
		}

		return Actions;
	}

	bool HasChildBranches(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranch) const
	{
		const TArray<TSharedPtr<FLoreBranchExplorerBranchData>>* Children = BranchParentToChildrenMap.Find(InBranch->Id);
		return Children != nullptr && !Children->IsEmpty();
	}

	void OnViewFilterChanged()
	{
		SaveExpandedBranches();
		RefreshBranchTree();

		if (Hooks != nullptr)
		{
			const TSharedRef<FLoreBranchExplorerFilter> ViewFilter = Controller->GetViewFilter();
			TArray<FString> FilteredUserIds;
			FilteredUserIds.Reserve(ViewFilter->ShownPersonalBranchOwners.Num());

			Algo::Transform(ViewFilter->ShownPersonalBranchOwners, FilteredUserIds, 
				[](const FLoreBranchExplorerUserData& User) { return User.Id; }
			);

			FBranchExplorerFilterEventData EventData = {
				ViewFilter->bShowAllPersonalBranches,
				FilteredUserIds
			};
			Hooks->SendEvent(TEXT(""), TEXT("editor:event"), TEXT("filter"), EventData);
		}

	}

	/** Returns whether the switch succeeded */
	bool SwitchToBranch(TSharedPtr<FLoreBranchExplorerBranchData> InBranch)
	{
		if (InBranch.IsValid())
		{
			return Controller->SwitchBranch(InBranch.ToSharedRef());
		}
		return false;
	}

	/** The switch button is enabled as soon as the branch name field has text */
	bool HasBranchSearchText() const
	{
		return BranchSearchBox.IsValid() && !BranchSearchBox->GetText().IsEmpty();
	}

	/** Switches to the typed branch through the same path as double-clicking it in the tree, the text is passed as typed */
	void SwitchToBranchByName()
	{
		if (!IsBranchListLocalOnly() || !HasBranchSearchText())
		{
			return;
		}

		switch (SwitchToTypedBranch(BranchSearchBox->GetText().ToString()))
		{
		case ELoreSwitchBranchByNameResult::Switched:
			BranchSearchBox->SetText(FText::GetEmpty());
			break;
		case ELoreSwitchBranchByNameResult::NotFound:
		case ELoreSwitchBranchByNameResult::Failed:
			// The switch shows its own error, or the user cancelled the backup; the typed name stays so they can retry
			break;
		}
	}

	/** Switches to the branch with this id or name, telling the user when there is none */
	ELoreSwitchBranchByNameResult SwitchToTypedBranch(const FString& InTypedBranch)
	{
		// Requests the branch info when it isn't cached yet, and takes it back out of the list if the switch doesn't happen
		const ELoreSwitchBranchByNameResult Result = Controller->SwitchBranchByName(InTypedBranch);
		if (Result == ELoreSwitchBranchByNameResult::NotFound)
		{
			FNotificationInfo NotificationInfo(FText::Format(LOCTEXT("SwitchToBranchByName_NotFound", "Could not find branch '{0}'."), FText::FromString(InTypedBranch)));
			NotificationInfo.ExpireDuration = 10.0f;
			FSlateNotificationManager::Get().AddNotification(NotificationInfo)->SetCompletionState(SNotificationItem::CS_Fail);
		}
		return Result;
	}

	FReply OnSwitchToBranchByNameClicked()
	{
		SwitchToBranchByName();
		return FReply::Handled();
	}

	void OnBranchSearchTextCommitted(const FText& InText, ETextCommit::Type InCommitType)
	{
		if (InCommitType == ETextCommit::OnEnter)
		{
			SwitchToBranchByName();
		}
	}

	void MergeFromBranch(TSharedPtr<FLoreBranchExplorerBranchData> InBranch)
	{
		if (InBranch.IsValid())
		{
			Controller->MergeBranch(InBranch.ToSharedRef());
		}
	}

	void ArchiveBranch(TSharedPtr<FLoreBranchExplorerBranchData> InBranch)
	{
		if (InBranch.IsValid())
		{
			Controller->ArchiveBranch(InBranch.ToSharedRef());
		}
	}

	void UnarchiveBranch(TSharedPtr<FLoreBranchExplorerBranchData> InBranch)
	{
		if (InBranch.IsValid())
		{
			Controller->UnarchiveBranch(InBranch.ToSharedRef());
		}
	}

	FReply OnDockInLayoutButtonClicked()
	{
		Controller->DockTabInLayout();
		return FReply::Handled();
	}

	void RefreshBranchItems()
	{
		const FString RepositoryRoot = Controller->GetRepositoryRoot();

		Branches.Empty();
		Branches = Controller.Get()->GetBranches();
		// Get only first level branches, should be only main
		ParentBranchListItems.Empty(Branches.Num());
		ParentBranchListItems.Append(
			Branches.FilterByPredicate([](const TSharedPtr<FLoreBranchExplorerBranchData>& BranchData)
				{
					return BranchData.IsValid() && !BranchData->HasParent();
				}
			)
		);

		// Refresh parent-to-children map
		BranchParentToChildrenMap.Empty();
		for (const TSharedPtr<FLoreBranchExplorerBranchData>& Branch : Branches)
		{
			if (Branch.IsValid() && Branch->HasParent() && ShouldShowBranch(Branch))
			{
				TArray<TSharedPtr<FLoreBranchExplorerBranchData>>& Children = BranchParentToChildrenMap.FindOrAdd(Branch->ParentId);
				Children.Add(Branch);
			}
		}
		for (TPair<FString, TArray<TSharedPtr<FLoreBranchExplorerBranchData>>>& Pair : BranchParentToChildrenMap)
		{
			SortChildItems(Pair.Value);
		}

		// The map stays whole, as the rows' backup dots look at every child
		BranchSearchShownIds.Reset();
		if (IsSearchingBranches())
		{
			for (const TSharedPtr<FLoreBranchExplorerBranchData>& ParentBranch : ParentBranchListItems)
			{
				CollectBranchSearchMatches(ParentBranch);
			}
			ParentBranchListItems.RemoveAll([this](const TSharedPtr<FLoreBranchExplorerBranchData>& ParentBranch) { return !BranchSearchShownIds.Contains(ParentBranch->Id); });
		}

		// Refresh breadcrumbs pointing to current branch
		RefreshBreadcrumbsWidget(Controller->GetBranchData(Controller->GetLocalBranchId(RepositoryRoot)));
	}

	void RefreshBreadcrumbsWidget(TSharedPtr<FLoreBranchExplorerBranchData> DeepestBranch)
	{
		TArray<TSharedPtr<FLoreBranchExplorerBranchData>> BranchChain;
		TSharedPtr<FLoreBranchExplorerBranchData> WorkingBranchData = DeepestBranch;
		TOptional<FString> NextBranchId;

		if (!BreadcrumbsWidget.IsValid())
		{
			return;
		}

		BreadcrumbsWidget->ClearCrumbs();

		if (WorkingBranchData.IsValid())
		{
			if (WorkingBranchData->HasParent())
			{
				NextBranchId = WorkingBranchData->Id;
			}
			else
			{
				// We have no parent, working branch is the root
				NextBranchId.Reset();
				BranchChain.Add(WorkingBranchData);
			}
		}

		// Build a chain of inheritance from current branch to the root
		while (NextBranchId.IsSet())
		{
			TSharedPtr<FLoreBranchExplorerBranchData> CurrentBranchData = Controller->GetBranchData(NextBranchId.GetValue());
			NextBranchId.Reset();
			if (CurrentBranchData.IsValid())
			{
				BranchChain.Add(CurrentBranchData);
				if (CurrentBranchData->HasParent())
				{
					NextBranchId = CurrentBranchData->ParentId;
				}
			}
		}

		// We collected all elements, now let's show them in reverse order
		for (int32 Index = BranchChain.Num() - 1; Index >= 0; Index--)
		{
			TSharedPtr<FLoreBranchExplorerBranchData> BranchData = BranchChain[Index];
			BreadcrumbsWidget->PushCrumb(GetBranchDisplayName(BranchData), FBranchCrumb());
		}
	}

	void CollapseAllBranches()
	{
		TGuardValue<bool> Guard(bIsUpdatingTreeView, true);

		const TArray<TSharedPtr<FLoreBranchExplorerBranchData>>& BranchList = Controller->GetBranches();
		for (const TSharedPtr<FLoreBranchExplorerBranchData>& Branch : BranchList)
		{
			BranchTreeView->SetItemExpansion(Branch, false);
		}
	}

	/** Expands the ancestors of the given branch, returns whether any was collapsed */
	bool ExpandBranch(const FString& InBranchId)
	{
		TGuardValue<bool> Guard(bIsUpdatingTreeView, true);

		bool bExpandedAny = false;
		TSharedPtr<FLoreBranchExplorerBranchData> Item = Controller->GetBranchData(InBranchId);
		if (Item.IsValid())
		{
			Item = Controller->GetBranchData(Item->ParentId);
			while (Item.IsValid())
			{
				bExpandedAny |= !BranchTreeView->IsItemExpanded(Item);
				BranchTreeView->SetItemExpansion(Item, true);
				Item = Controller->GetBranchData(Item->ParentId);
			}
		}
		return bExpandedAny;
	}

	TArray<FString> GetExpandedBranchIds() const
	{
		TSet<TSharedPtr<FLoreBranchExplorerBranchData>> ExpandedItems;
		BranchTreeView->GetExpandedItems(ExpandedItems);

		TArray<FString> ExpandedBranches;
		for (TSharedPtr<FLoreBranchExplorerBranchData> ExpandedItem : ExpandedItems)
		{
			ExpandedBranches.Add(ExpandedItem->Id);
		}
		return ExpandedBranches;
	}

	void ExpandBranches(const TArray<FString>& BranchIds)
	{
		TGuardValue<bool> Guard(bIsUpdatingTreeView, true);

		for (const FString& BranchId : BranchIds)
		{
			TSharedPtr<FLoreBranchExplorerBranchData> Item = Controller->GetBranchData(BranchId);
			if (Item.IsValid())
			{
				BranchTreeView->SetItemExpansion(Item, true);
			}
		}
	}

	void SaveExpandedBranches()
	{
		// A search expands everything it shows, which is not the user's choice
		if (IsSearchingBranches())
		{
			return;
		}

		const TArray<FString> ExpandedBranchIds = GetExpandedBranchIds();
		Controller->SetPersistentExpandedBranchIds(ExpandedBranchIds);
	}

	void RestoreExpandedBranches()
	{
		CollapseAllBranches();

		if (IsSearchingBranches())
		{
			ExpandBranches(BranchSearchShownIds.Array());
			return;
		}

		TArray<FString> BranchIds;
		if (Controller->GetPersistentExpandedBranchIds(BranchIds))
		{
			ExpandBranches(BranchIds);
		}

		const FString& BranchId = Controller->GetBranchId(Controller->GetRepositoryRoot());
		if (!BranchId.IsEmpty())
		{
			ExpandBranch(BranchId);
		}
	}

private:

	void HandleConsoleMessage(const FString& InMessage, const FString& InSource, int32 InLine, EWebBrowserConsoleLogSeverity InSeverity)
	{
		switch (InSeverity)
		{
			case EWebBrowserConsoleLogSeverity::Error:
			case EWebBrowserConsoleLogSeverity::Fatal:
			{
				UE_LOGF(LogLoreBranchExplorerWindow, Error, "ConsoleMessage: %ls, %ls, %d, %d", *InMessage, *InSource, InLine, EnumToUnderlyingType(InSeverity));
			}
			break;
			case EWebBrowserConsoleLogSeverity::Warning:
			{
				UE_LOGF(LogLoreBranchExplorerWindow, Warning, "ConsoleMessage: %ls, %ls, %d, %d", *InMessage, *InSource, InLine, EnumToUnderlyingType(InSeverity));
			}
			break;
			default:
			{
				UE_LOGF(LogLoreBranchExplorerWindow, Verbose, "ConsoleMessage: %ls, %ls, %d, %d", *InMessage, *InSource, InLine, EnumToUnderlyingType(InSeverity));
			}
			break;
		}
	}

private:
	/** Event handlers */
	void OnSourceControlAvailable()
	{
		CreateWebBrowser();
		RestoreExpandedBranches();
	}

	void OnSourceControlUnavailable()
	{
		DestroyWebBrowser();
		SaveExpandedBranches();
	}

	void OnSourceControlModuleChanged()
	{
		RefreshBranchTree();
		RefreshGraphView();
	}

	/** Rebuild the branch tree, preserving the expansion state. Also driven by local UI changes that have no source control event behind them. */
	void RefreshBranchTree()
	{
		check(IsInGameThread());

		RefreshBranchItems();
		BranchTreeView->RequestTreeRefresh();
		RestoreExpandedBranches();

		// The items are new on each refresh, so the tree would drop its selection otherwise
		if (Controller->IsConsolidatedView())
		{
			if (const TSharedPtr<FLoreBranchExplorerBranchData> SelectedBranch = Controller->GetBranchData(Controller->GetSelectedBranchId()))
			{
				BranchTreeView->SetSelection(SelectedBranch, ESelectInfo::Direct);
			}
		}
	}

	void RefreshGraphView()
	{
		if (WebBrowser.IsValid())
		{
			DestroyWebBrowser();
			CreateWebBrowser();
		}
	}

	void OnSourceControlBranchListChanged(const FString& InRepositoryRoot)
	{
		RefreshBranchTree();
	}

	void OnSourceControlBranchHighlighted(const FString& InRepositoryRoot, const FString& InBranchId)
	{
		// The consolidated view highlights the whole branch, the legacy one focuses its head
		FString RevisionId;
		if (!Controller->IsConsolidatedView())
		{
			TSharedPtr<FLoreBranchExplorerBranchData> BranchData = Controller->GetBranchData(InBranchId);
			if (BranchData.IsValid())
			{
				RevisionId = BranchData->HeadLocal.IsEmpty()
					? BranchData->HeadRemote
					: BranchData->HeadLocal;
			}
		}

		FocusRevisionInGraph(InBranchId, RevisionId);
	}

	void OnSourceControlBranchSwitched(const FString& InRepositoryRoot, const FString& NewBranchId, const FString& InRevisionId)
	{
		RefreshBranchTree();

		if (Hooks != nullptr)
		{
			FBranchExplorerBranchSwitchedEventData EventData = {
				NewBranchId,
				InRevisionId
			};
			Hooks->SendEvent(TEXT(""), TEXT("editor:event"), TEXT("branchSwitched"), EventData);
		}
	}

	void OnSourceControlBranchSynced(const FString& InRepositoryRoot, const FString& InRevisionId)
	{
		if (Hooks != nullptr)
		{
			FBranchExplorerBranchSyncedEventData EventData = {
				InRevisionId,
			};
			Hooks->SendEvent(TEXT(""), TEXT("editor:event"), TEXT("branchSynced"), EventData);
		}
	}

	void OnSourceControlBranchCreated(const FString& InRepositoryRoot, const FString& InBranchId)
	{
		RefreshBranchTree();

		if (Hooks != nullptr)
		{
			FBranchExplorerBranchCreatedEventData EventData = {
				InBranchId
			};
			Hooks->SendEvent(TEXT(""), TEXT("editor:event"), TEXT("branchCreated"), EventData);
		}

		// Expand the newly created item in the branch tree.
		ExpandBranch(InBranchId);

		// Save the expansion in the state.
		SaveExpandedBranches();
	}

	void OnSourceControlBranchDeleted(const FString& InRepositoryRoot, const FString& InBranchId)
	{
		RefreshBranchTree();

		if (Hooks != nullptr)
		{
			FBranchExplorerBranchDeletedEventData EventData = {
				InBranchId
			};
			Hooks->SendEvent(TEXT(""), TEXT("editor:event"), TEXT("branchDeleted"), EventData);
		}
	}

	void OnSourceControlBranchCommitted(const FString& InRepositoryRoot, const FString& InBranchId, const FString& InRevisionId)
	{
		if (Hooks != nullptr)
		{
			FBranchExplorerRevisionCommittedEventData EventData = {
				InBranchId,
				InRevisionId
			};
			Hooks->SendEvent(TEXT(""), TEXT("editor:event"), TEXT("branchCommitted"), EventData);
		}
	}

	void OnSourceControlBranchPushed(const FString& InRepositoryRoot, const FString& InBranchId, const FString& InRevisionId, const FString& InUserId)
	{
		RefreshBranchTree();

		if (Hooks != nullptr)
		{
			FBranchExplorerBranchPushedEventData EventData = {
				InBranchId,
				InRevisionId,
				InUserId
			};
			Hooks->SendEvent(TEXT(""), TEXT("editor:event"), TEXT("branchPushed"), EventData);
		}
	}

	void OnSourceControlCultureChanged(const FString& InLanguage, const FString& InLocale)
	{
		if (Hooks != nullptr)
		{
			FBranchExplorerCultureEventData EventData = {
				InLanguage,
				InLocale
			};
			Hooks->SendEvent(TEXT(""), TEXT("editor:event"), TEXT("culture"), EventData);
		}
	}

	void OnSourceControlRewoundStateChanged(const FString& InRepositoryRoot, bool bNewIsRewound)
	{
		if (Hooks != nullptr)
		{
			FBranchExplorerRewoundStateChangedEventData EventData = { bNewIsRewound };
			Hooks->SendEvent(TEXT(""), TEXT("editor:event"), TEXT("rewoundStateChanged"), EventData);
		}
	}

	void OnViewSwitched(ELoreBranchExplorerView InView)
	{
		// Each view opens the revision details its own way, expanded only along the history
		bIsRevisionDetailsExpanded = InView == ELoreBranchExplorerView::RevisionHistory;
		UE_LOGF(LogLoreBranchExplorerWindow, Verbose, "View switched to %ls.", InView == ELoreBranchExplorerView::BranchGraph ? TEXT("Branch Graph") : TEXT("Revision History"));
		if (InView == ELoreBranchExplorerView::RevisionHistory)
		{
			RevisionHistory->OnShown();
		}
	}

	void OnViewRevisionChanged(ELoreBranchExplorerView InView, const FString& InBranchId, const FString& InRevisionId)
	{
		// Unlike a plain view switch, the revision details stay open
		bIsRevisionDetailsExpanded = true;

		if (InView == ELoreBranchExplorerView::RevisionHistory)
		{
			if (const TSharedPtr<FLoreBranchExplorerBranchData> Branch = Controller->GetBranchData(InBranchId))
			{
				BranchTreeView->SetSelection(Branch, ESelectInfo::Direct);
			}
			RevisionHistory->ShowRevision(InBranchId, InRevisionId);
			return;
		}

		FocusRevisionInGraph(InBranchId, InRevisionId);
	}

	/** Leaves the graph where it is; a revision opens Revision Details, a branch leaves them as they are */
	void OnSelectedInGraph(const FString& InBranchId, const FString& InRevisionId)
	{
		// The graph cleared its selection
		if (InBranchId.IsEmpty())
		{
			bIsRevisionDetailsExpanded = false;
			return;
		}

		if (!InRevisionId.IsEmpty() && !bIsRevisionDetailsExpanded)
		{
			bIsRevisionDetailsExpanded = true;
			RevisionDetails->RefreshDetails();
		}

		if (const TSharedPtr<FLoreBranchExplorerBranchData> Branch = Controller->GetBranchData(InBranchId))
		{
			SelectBranchInTree(Branch.ToSharedRef());
		}

		// The history would otherwise show another revision than the details once switched to
		if (!InRevisionId.IsEmpty())
		{
			RevisionHistory->ShowRevision(InBranchId, InRevisionId);
		}
	}

	/** Selects the given branch's row, expanding its ancestors and scrolling it into view */
	void SelectBranchInTree(const TSharedRef<FLoreBranchExplorerBranchData>& InBranch)
	{
		// A row under a collapsed parent can't be selected
		if (ExpandBranch(InBranch->Id))
		{
			SaveExpandedBranches();
		}
		BranchTreeView->SetSelection(InBranch, ESelectInfo::Direct);
		if (IsBranchTreeShown() && !BranchTreeView->WidgetFromItem(InBranch).IsValid())
		{
			RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSP(this, &SLoreSourceControlBranchExplorerWidget::ScrollSelectedBranchIntoView));
		}
	}

	/** Rows of newly expanded branches only exist once the tree refreshes */
	EActiveTimerReturnType ScrollSelectedBranchIntoView(double InCurrentTime, float InDeltaTime)
	{
		const TArray<TSharedPtr<FLoreBranchExplorerBranchData>> SelectedItems = BranchTreeView->GetSelectedItems();
		if (SelectedItems.IsEmpty() || !IsBranchTreeShown())
		{
			return EActiveTimerReturnType::Stop;
		}

		const TSharedPtr<ITableRow> BranchRow = BranchTreeView->WidgetFromItem(SelectedItems[0]);
		if (!BranchRow.IsValid())
		{
			// The tree lays out at full height in its scroll box, so every row comes before scrolling; one still missing then is filtered out
			const bool bRowsPending = BranchTreeView->IsPendingRefresh()
				|| BranchTreeView->GetNumGeneratedChildren() < BranchTreeView->GetNumItemsBeingObserved();
			return bRowsPending ? EActiveTimerReturnType::Continue : EActiveTimerReturnType::Stop;
		}

		BranchTreeVerticalScrollBox->ScrollDescendantIntoView(BranchRow->AsWidget(), false);
		return EActiveTimerReturnType::Stop;
	}

	FSlateIcon GetModuleInspectionStatusIcon(const FString& InRepositoryRoot)
	{
		if (InRepositoryRoot == Controller->GetLocalRepositoryRoot())
		{
			return FSlateIcon(FRevisionControlStyleManager::GetStyleSetName(), "RevisionControl.BranchHistory.Main");
		}

		return FSlateIcon(FAppStyle::GetAppStyleSetName(), "Level.EmptyIcon16x");
	}

	FText GetModuleSwitcherText() const
	{
		return FText::FromString(FPaths::GetCleanFilename(Controller->GetRepositoryRoot()));
	}

	FText GetModuleSwitcherToolTip() const
	{
		return FText::FromString(Controller->GetRepositoryRoot());
	}

	EVisibility GetModuleSwitcherIconVisibility() const
	{
		return (Controller->GetLocalRepositoryRoot() == Controller->GetRepositoryRoot())
			? EVisibility::Visible
			: EVisibility::Collapsed;
	}

	EVisibility GetSyncedBranchIndicatorVisibility() const
	{
		return !Controller->GetLocalBranchId(Controller->GetRepositoryRoot()).IsEmpty()
			? EVisibility::Visible
			: EVisibility::Collapsed;
	}

	/** The synced branch is viewed, and in the graph Revision Details have its synced revision selected */
	bool IsShowingSyncedRevision() const
	{
		const FString RepositoryRoot = Controller->GetRepositoryRoot();
		if (Controller->GetSelectedBranchId() != Controller->GetLocalBranchId(RepositoryRoot))
		{
			return false;
		}
		return Controller->GetCurrentView() != ELoreBranchExplorerView::BranchGraph
			|| Controller->GetSelectedRevisionId() == Controller->GetCurrentLocalRevisionId(RepositoryRoot);
	}

	/** The local branch and its synced revision, which on a personal branch is its sync point */
	FText GetSyncedRevisionText() const
	{
		const FString RepositoryRoot = Controller->GetRepositoryRoot();
		return FText::Format(LOCTEXT("SyncedBranchIndicator_Revision", "{0}@{1}"),
			Controller->GetBranchDisplayName(RepositoryRoot, Controller->GetLocalBranchId(RepositoryRoot)),
			FText::AsNumber(Controller->GetRevisionNumber(Controller->GetCurrentLocalRevisionId(RepositoryRoot)), &FNumberFormattingOptions::DefaultNoGrouping()));
	}

	FText GetSyncedBranchIndicatorToolTip() const
	{
		return IsShowingSyncedRevision()
			? FText::Format(LOCTEXT("SyncedBranchIndicator_SyncedTooltip", "Your local files are synced to {0}."), GetSyncedRevisionText())
			: FText::Format(LOCTEXT("SyncedBranchIndicator_LinkTooltip", "Go to synced revision {0}."), GetSyncedRevisionText());
	}

	/** Views the local branch with its synced revision selected, brought into sight by the current view */
	void GoToSyncedRevision()
	{
		const FString RepositoryRoot = Controller->GetRepositoryRoot();
		const FString LocalBranchId = Controller->GetLocalBranchId(RepositoryRoot);
		const FString LocalRevisionId = Controller->GetCurrentLocalRevisionId(RepositoryRoot);

		// As a click on the revision in the graph, which is then focused on it
		if (Controller->GetCurrentView() == ELoreBranchExplorerView::BranchGraph)
		{
			Controller->SelectInGraph(LocalBranchId, LocalRevisionId);
			FocusRevisionInGraph(LocalBranchId, LocalRevisionId);
			return;
		}

		Controller->ShowRevisionInView(ELoreBranchExplorerView::RevisionHistory, LocalBranchId, LocalRevisionId);
		if (const TSharedPtr<FLoreBranchExplorerBranchData> LocalBranch = Controller->GetBranchData(LocalBranchId))
		{
			SelectBranchInTree(LocalBranch.ToSharedRef());
		}
	}

	EVisibility GetBranchExplorerViewVisibility() const
	{
		return IsAvailableLoreSourceControl()
			? EVisibility::Visible
			: EVisibility::Collapsed;
	}

	EVisibility GetNoRevisionControlViewVisibility() const
	{
		return IsAvailableLoreSourceControl()
			? EVisibility::Collapsed
			: EVisibility::Visible;
	}

	/** Availability */

	bool IsAvailableLoreSourceControl() const
	{
#if WITH_EDITOR
		return Controller->IsAvailableLore();
#else
		return true;
#endif
	}

	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& KeyEvent) override
	{
		// Like a combo box, Up and Down open the Branch Selector
		if ((KeyEvent.GetKey() == EKeys::Up || KeyEvent.GetKey() == EKeys::Down)
			&& BranchSelectorButton.IsValid() && BranchSelectorButton->HasKeyboardFocus() && !IsBranchSelectorOpen())
		{
			return OpenBranchSelector();
		}

		if (KeyEvent.GetKey() == EKeys::F5)
		{
			// Like the Refresh View button, which only refreshes the graph
			if (WebBrowser.IsValid() && !IsRevisionHistoryShown())
			{
				DestroyWebBrowser();
				CreateWebBrowser();
			}
			return FReply::Handled();
		}
		else
		{
			return SCompoundWidget::OnKeyDown(MyGeometry, KeyEvent);
		}
	}

	/** Style and icons */
	TSharedRef<SImage> GetBranchIcon(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranchData)
	{
		if (InBranchData.IsValid())
		{
			if (InBranchData->bDeletedRemote)
			{
				return SNew(SImage)
					.Image(FRevisionControlStyleManager::Get().GetBrush("RevisionControl.BranchExplorer.Archive"))
					.ColorAndOpacity_Lambda([this, InBranchData]() { return GetArchivedBranchColor(InBranchData); })
					.DesiredSizeOverride(FVector2D(CoreStyleConstants::Icon16x16))
					.ToolTipText(LOCTEXT("BranchArchived", "This branch has been archived on the server."));
			}
			if (InBranchData->IsPersonal())
			{
				return SNew(SImage)
					.Image(FRevisionControlStyleManager::Get().GetBrush("RevisionControl.BranchExplorer.BranchList.PersonalBranch"))
					.ColorAndOpacity(FStyleColors::Foreground);
			}
			else if (HasNonPersonalBranch(InBranchData))
			{
				return SNew(SImage)
					.Image(FRevisionControlStyleManager::Get().GetBrush("RevisionControl.BranchExplorer.BranchList.Branch"))
					.ColorAndOpacity(FStyleColors::AccentBlue);
			}
		}
		
		return SNew(SImage)
			.Image(FRevisionControlStyleManager::Get().GetBrush("RevisionControl.BranchExplorer.BranchList.Branch"))
			.ColorAndOpacity(FStyleColors::Foreground);
	}

	FText GetBranchDisplayName(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranchData)
	{
		if (InBranchData.IsValid())
		{
			return Controller->GetBranchDisplayName(Controller->GetRepositoryRoot(), InBranchData->Id);
		}
		else
		{
			return LOCTEXT("UnknownBranchName", "[Unknown]");
		}
	}

	FText GetBranchLabel(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranchData)
	{
		return InBranchData.IsValid() && InBranchData->bDeletedRemote
			? FText::Format(LOCTEXT("ArchivedBranchLabel", "[Archived] {0}"), GetBranchDisplayName(InBranchData))
			: GetBranchDisplayName(InBranchData);
	}

	FSlateColor GetBranchNameColor(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranchData)
	{
		if (InBranchData.IsValid())
		{
			if (InBranchData->bDeletedRemote)
			{
				return GetArchivedBranchColor(InBranchData);
			}
			// Dim personal branches unless they are mine
			const FString& CurrentUserId = Controller->GetUserId();
			if (InBranchData->WasCreatedBy(CurrentUserId) || !InBranchData->IsPersonal())
			{
				return FSlateColor::UseForeground();
			}
		}
		return FSlateColor::UseSubduedForeground();
	}

	/** Archived branches are muted unless selected */
	FSlateColor GetArchivedBranchColor(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranchData) const
	{
		return (BranchTreeView.IsValid() && BranchTreeView->IsItemSelected(InBranchData)) ? FSlateColor::UseForeground() : FStyleColors::Hover;
	}

private:

	/** The input/output controller */
	TSharedPtr<ILoreSourceControlBranchExplorerController> Controller;
	/** If true it will draw the Dock In Layout button */
	bool bIsDrawer = false;
	/** If true it is currently updating the tree view */
	bool bIsUpdatingTreeView = false;

	/** We hold the STreeView reference to update it when refresh is needed */
	TSharedPtr<STreeView<TSharedPtr<FLoreBranchExplorerBranchData>>> BranchTreeView;
	/** The consolidated view's "Viewing: <branch>" dropdown, holding the tree */
	TSharedPtr<SMenuAnchor> BranchSelector;
	TSharedPtr<SButton> BranchSelectorButton;
	/** The Branch Selector's popup, beside which a row's actions open */
	TSharedPtr<SBorder> BranchSelectorPopup;
	TSharedPtr<SSearchBox> BranchSelectorSearchBox;
	/** Trimmed, empty when not searching */
	FString BranchSearchText;
	/** Branches whose name holds the search, and their ancestors */
	TSet<FString> BranchSearchShownIds;
	/** The open row actions, and the branch they act on */
	TWeakPtr<IMenu> BranchActionsMenu;
	TWeakPtr<SLoreBranchActionsMenu> BranchActionsMenuContent;
	FString BranchActionsBranchId;
	FTableRowStyle BranchRowStyle;
	FTableRowStyle BranchSelectorRowStyle;
	FHyperlinkStyle SyncedRevisionLinkStyle;
	/** Scrolls the tree horizontally when a deep hierarchy grows wider than the panel */
	TSharedPtr<SScrollBox> BranchTreeScrollBox;
	/** Scrolls the tree vertically, which the tree no longer does on its own */
	TSharedPtr<SScrollBox> BranchTreeVerticalScrollBox;
	/** Field where a branch name is typed to switch to it, revealed by the header's search toggle */
	TSharedPtr<SSearchBox> BranchSearchBox;
	/** Toggle in the branch tree header that shows or hides the branch name field */
	TSharedPtr<SSearchToggleButton> BranchSearchToggleButton;
	/** Breadcrumbs widget handler to refresh it */
	TSharedPtr<SBreadcrumbTrail<FBranchCrumb>> BreadcrumbsWidget;

	/** The main splitter which separates the branch tree from the branch graph visualizer */
	TSharedPtr<SSplitter> Splitter;
	/** Width of the branch tree panel, updated as the splitter handle is dragged */
	float BranchTreeWidth = BranchExplorerUtil::BranchTreeMinWidth;
	float RevisionDetailsWidth = 350.f;
	TSharedPtr<SLoreSourceControlBranchExplorerRevisionHistory> RevisionHistory;
	TSharedPtr<SLoreSourceControlBranchExplorerRevisionDetails> RevisionDetails;
	/** Whether the revision details are shown next to their sidebar, reset on every view switch */
	bool bIsRevisionDetailsExpanded = false;
	/** The web browser which shows the branch graph visualizer frontend */
	TSharedPtr<SWebBrowser> WebBrowser;
	/** Holds the web browser in the graph area, empty while there is none */
	TSharedPtr<SBox> WebBrowserContainer;

	/** The hooks into the CEF */
	ULoreSourceControlBranchExplorerHooks* Hooks = nullptr;
	/** List of all branches */
	TArray<TSharedPtr<FLoreBranchExplorerBranchData>> Branches;
	/** List of parent branches only, must be kept alive for STreeView */
	TArray<TSharedPtr<FLoreBranchExplorerBranchData>> ParentBranchListItems;
	/** Parent-to-children relationship map */
	TMap<FString, TArray<TSharedPtr<FLoreBranchExplorerBranchData>>> BranchParentToChildrenMap;
	/** Currently selected branch from breadcrumbs dropdown */
	TWeakPtr<FLoreBranchExplorerBranchData> BreadcrumbsSelectedBranch;
	/** Branches available from where the breadcrumbs is currently pointing */
	TArray<TSharedPtr<FLoreBranchExplorerBranchData>> AvailableBreadcrumbBranches;
}; // class SLoreSourceControlBranchExplorerWidget

/** Factory method */
TSharedRef<SWidget> MakeLoreSourceControlBranchExplorer(const TSharedPtr<ILoreSourceControlBranchExplorerController>& Controller, bool bIsDrawer)
{
	return SNew(SLoreSourceControlBranchExplorerWidget)
		.Controller(Controller)
		.bIsDrawer(bIsDrawer);
}

#undef LOCTEXT_NAMESPACE
