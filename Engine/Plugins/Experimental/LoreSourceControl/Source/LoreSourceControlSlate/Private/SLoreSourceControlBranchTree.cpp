// Copyright Epic Games, Inc. All Rights Reserved.

#include "SLoreSourceControlBranchTree.h"
#include "Algo/Sort.h"
#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateNoResource.h"
#include "Framework/Application/IMenu.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Framework/SlateDelegates.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Char.h"
#include "RevisionControlStyle/RevisionControlStyle.h"
#include "SSearchToggleButton.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

// The Branch Explorer's namespace, which these strings' translations are keyed under
#define LOCTEXT_NAMESPACE "SLoreSourceControlBranchExplorer"

namespace BranchTreeUtil
{

static const FName BranchesColId = "Branches";

} // namespace BranchTreeUtil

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

void SLoreSourceControlBranchTree::Construct(const FArguments& InArgs)
{
	Controller = InArgs._Controller;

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

	ChildSlot
	[
		Controller->IsConsolidatedView() ? MakeBranchSelector() : MakeBranchTree()
	];

	Refresh();
}

FReply SLoreSourceControlBranchTree::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	// Like a combo box, Up and Down open the Branch Selector
	if ((InKeyEvent.GetKey() == EKeys::Up || InKeyEvent.GetKey() == EKeys::Down)
		&& BranchSelectorButton.IsValid() && BranchSelectorButton->HasKeyboardFocus() && !IsBranchSelectorOpen())
	{
		return OpenBranchSelector();
	}

	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

void SLoreSourceControlBranchTree::SelectBranchRow(const TSharedRef<FLoreBranchExplorerBranchData>& InBranch)
{
	BranchTreeView->SetSelection(InBranch, ESelectInfo::Direct);
}

void SLoreSourceControlBranchTree::ExpandToBranch(const FString& InBranchId)
{
	ExpandBranch(InBranchId);
	SaveExpandedBranches();
}

bool SLoreSourceControlBranchTree::IsBranchListLocalOnly()
{
	// Owned by the Lore module, which this module cannot reference
	const IConsoleVariable* RemoteBranchesEnabled = IConsoleManager::Get().FindConsoleVariable(TEXT("Lore.BranchExplorer.RemoteBranchesEnabled"));
	return RemoteBranchesEnabled != nullptr && !RemoteBranchesEnabled->GetBool();
}

bool SLoreSourceControlBranchTree::IsBranchTreeShown() const
{
	return !Controller->IsConsolidatedView() || IsBranchSelectorOpen();
}

bool SLoreSourceControlBranchTree::IsBranchSelectorOpen() const
{
	return BranchSelector.IsValid() && BranchSelector->IsOpen();
}

FOptionalSize SLoreSourceControlBranchTree::GetBranchTreeViewportWidth() const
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

void SLoreSourceControlBranchTree::OnBranchTreeSelectionChanged(TSharedPtr<FLoreBranchExplorerBranchData> InBranchData, ESelectInfo::Type InSelectInfo)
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

TSharedRef<SWidget> SLoreSourceControlBranchTree::MakeBranchTree()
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
		.OnTextCommitted(this, &SLoreSourceControlBranchTree::OnBranchSearchTextCommitted);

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
			+ SHeaderRow::Column(BranchTreeUtil::BranchesColId)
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
						.IsEnabled(this, &SLoreSourceControlBranchTree::HasBranchSearchText)
						.ToolTipText(LOCTEXT("SwitchToBranchByName_ToolTip", "Switch to the branch with this name"))
						.OnClicked(this, &SLoreSourceControlBranchTree::OnSwitchToBranchByNameClicked)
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
					.MinDesiredWidth(this, &SLoreSourceControlBranchTree::GetBranchTreeViewportWidth)
					[
						SAssignNew(BranchTreeView, STreeView<TSharedPtr<FLoreBranchExplorerBranchData>>)
						// The default style recesses the tree, darker than the popup
						.TreeViewStyle(&FAppStyle::Get().GetWidgetStyle<FTableViewStyle>(bIsInBranchSelector ? "SimpleListView" : "TreeView"))
						.TreeItemsSource(&ParentBranchListItems)
						.OnGenerateRow(this, &SLoreSourceControlBranchTree::GenerateBranchListRow)
						.OnGetChildren(this, &SLoreSourceControlBranchTree::GenerateChildItems)
						.OnMouseButtonClick(this, &SLoreSourceControlBranchTree::OnBranchTreeClick)
						.OnMouseButtonDoubleClick(this, &SLoreSourceControlBranchTree::OnBranchTreeDoubleClick)
						.OnContextMenuOpening(this, &SLoreSourceControlBranchTree::GenerateBranchListContextMenu)
						.OnExpansionChanged(this, &SLoreSourceControlBranchTree::OnBranchTreeExpansionChanged)
						.OnSelectionChanged(this, &SLoreSourceControlBranchTree::OnBranchTreeSelectionChanged)
						.OnKeyDownHandler(this, &SLoreSourceControlBranchTree::OnBranchTreeKeyDown)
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

	return Result;
}

TSharedRef<SWidget> SLoreSourceControlBranchTree::MakeBranchSelector()
{
	const FComboButtonStyle& ComboButtonStyle = FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("ComboButton");

	return SAssignNew(BranchSelector, SMenuAnchor)
		.Placement(MenuPlacement_ComboBox)
		.OnMenuOpenChanged(this, &SLoreSourceControlBranchTree::OnBranchSelectorOpenChanged)
		.MenuContent(
			SNew(SLoreKeyCharHandler)
			.OnKeyChar(this, &SLoreSourceControlBranchTree::OnBranchSelectorKeyChar)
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
							.OnTextChanged(this, &SLoreSourceControlBranchTree::OnBranchSearchTextChanged)
							.OnTextCommitted(this, &SLoreSourceControlBranchTree::OnBranchSearchTextCommittedInSelector)
							.OnKeyDownHandler(this, &SLoreSourceControlBranchTree::OnBranchSearchKeyDown)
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
				.OnClicked(this, &SLoreSourceControlBranchTree::OnBranchSelectorClicked)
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
							MakeBackupDot(TAttribute<TSharedPtr<FLoreBranchExplorerBranchData>>::CreateSP(this, &SLoreSourceControlBranchTree::GetViewedBranch))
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

TSharedRef<SWidget> SLoreSourceControlBranchTree::MakeBackupDot(const TAttribute<TSharedPtr<FLoreBranchExplorerBranchData>>& InBranch)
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

TSharedPtr<FLoreBranchExplorerBranchData> SLoreSourceControlBranchTree::GetViewedBranch() const
{
	return Controller->GetBranchData(Controller->GetSelectedBranchId());
}

FText SLoreSourceControlBranchTree::GetViewedBranchLabel()
{
	const TSharedPtr<FLoreBranchExplorerBranchData> ViewedBranch = GetViewedBranch();
	return ViewedBranch.IsValid() ? GetBranchLabel(ViewedBranch) : FText::GetEmpty();
}

FReply SLoreSourceControlBranchTree::OnBranchSelectorClicked()
{
	// A click on the field while open has already dismissed the popup
	return BranchSelector->ShouldOpenDueToClick() ? OpenBranchSelector() : FReply::Handled();
}

FReply SLoreSourceControlBranchTree::OpenBranchSelector()
{
	// Focused through the reply, as the popup's widgets only join the UI once it opens. Navigation focus would frame the whole tree
	BranchSelector->SetIsOpen(true, false);
	return FReply::Handled().SetUserFocus(BranchTreeView.ToSharedRef(), EFocusCause::SetDirectly);
}

void SLoreSourceControlBranchTree::OnBranchSelectorOpenChanged(bool bInIsOpen)
{
	if (bInIsOpen)
	{
		if (const TSharedPtr<FLoreBranchExplorerBranchData> ViewedBranch = GetViewedBranch())
		{
			SelectBranch(ViewedBranch.ToSharedRef());
		}
		// The popup lays its rows out on the next frame
		RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSP(this, &SLoreSourceControlBranchTree::ScrollSelectedBranchIntoView));
		return;
	}

	// Each opening starts without a search
	BranchSelectorSearchBox->SetText(FText::GetEmpty());
	OnBranchSearchTextChanged(FText::GetEmpty());

	FSlateApplication::Get().SetKeyboardFocus(BranchSelectorButton, EFocusCause::SetDirectly);
}

bool SLoreSourceControlBranchTree::IsSearchingBranches() const
{
	return !BranchSearchText.IsEmpty();
}

FText SLoreSourceControlBranchTree::GetBranchSearchHighlightText() const
{
	return FText::FromString(BranchSearchText);
}

void SLoreSourceControlBranchTree::OnBranchSearchTextChanged(const FText& InText)
{
	const FString SearchText = InText.ToString().TrimStartAndEnd();
	if (SearchText == BranchSearchText)
	{
		return;
	}

	BranchSearchText = SearchText;
	CloseBranchActions();
	Refresh();
}

void SLoreSourceControlBranchTree::OnBranchSearchTextCommittedInSelector(const FText& InText, ETextCommit::Type InCommitType)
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

FReply SLoreSourceControlBranchTree::OnBranchSearchKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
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

FReply SLoreSourceControlBranchTree::OnBranchSelectorKeyChar(const FGeometry& InGeometry, const FCharacterEvent& InCharacterEvent)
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

TSharedPtr<SWidget> SLoreSourceControlBranchTree::GenerateBranchListContextMenu()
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

TSharedRef<ITableRow> SLoreSourceControlBranchTree::GenerateBranchListRow(TSharedPtr<FLoreBranchExplorerBranchData> BranchData, const TSharedRef<STableViewBase>& OwningWidget)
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

TSharedRef<ITableRow> SLoreSourceControlBranchTree::GenerateBranchSelectorRow(TSharedPtr<FLoreBranchExplorerBranchData> BranchData, const TSharedRef<STableViewBase>& OwningWidget)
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
		.OnHovered(this, &SLoreSourceControlBranchTree::OnBranchActionsButtonHovered, BranchData)
		.OnClicked(this, &SLoreSourceControlBranchTree::OnBranchActionsButtonClicked, BranchData);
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
		.OnMouseMove(this, &SLoreSourceControlBranchTree::OnBranchSelectorRowMouseMove, BranchData)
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
					.HighlightText(this, &SLoreSourceControlBranchTree::GetBranchSearchHighlightText)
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

bool SLoreSourceControlBranchTree::IsBranchRowEnabled(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranchData) const
{
	return InBranchData.IsValid() && (InBranchData->WasCreatedBy(Controller->GetUserId()) || !InBranchData->IsPersonal());
}

FText SLoreSourceControlBranchTree::GetBranchRowToolTip(const TSharedPtr<FLoreBranchExplorerBranchData>& BranchData) const
{
	if (!BranchData.IsValid())
	{
		return FText::GetEmpty();
	}
	return BranchData->IsPersonal()
		? FText::Format(LOCTEXT("BranchBackup", "{0}\nA personal backup containing changes that have not been committed."), FText::FromString(BranchData->Name))
		: FText::FromString(BranchData->Name);
}

bool SLoreSourceControlBranchTree::HasPersonalBranch(const TSharedPtr<FLoreBranchExplorerBranchData>& BranchData)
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

bool SLoreSourceControlBranchTree::HasNonPersonalBranch(const TSharedPtr<FLoreBranchExplorerBranchData>& BranchData)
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

bool SLoreSourceControlBranchTree::IsCurrentLocalBranch(const TSharedPtr<FLoreBranchExplorerBranchData>& BranchData)
{
	if (BranchData.IsValid() && BranchData->Id == Controller->GetLocalBranchId(Controller->GetRepositoryRoot()))
	{
		return true;
	}
	return false;
}

bool SLoreSourceControlBranchTree::IsCurrentPersonalBranch(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranchData)
{
	if (InBranchData.IsValid() && InBranchData->IsPersonal())
	{
		return InBranchData->Id == Controller->GetBranchId(Controller->GetRepositoryRoot());
	}
	return false;
}

bool SLoreSourceControlBranchTree::ShouldShowPersonalBranch(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranchData) const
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

bool SLoreSourceControlBranchTree::ShouldShowBranch(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranchData) const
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

void SLoreSourceControlBranchTree::GenerateChildItems(TSharedPtr<FLoreBranchExplorerBranchData> BranchData, TArray<TSharedPtr<FLoreBranchExplorerBranchData>>& BranchChildren)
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

bool SLoreSourceControlBranchTree::CollectBranchSearchMatches(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranch)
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

void SLoreSourceControlBranchTree::SortChildItems(TArray<TSharedPtr<FLoreBranchExplorerBranchData>>& UnorderedChildren)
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

void SLoreSourceControlBranchTree::OnBranchTreeClick(TSharedPtr<FLoreBranchExplorerBranchData> SelectedBranch)
{
	if (SelectedBranch.IsValid())
	{
		Controller->HighlightBranch(SelectedBranch.ToSharedRef());
	}
}

void SLoreSourceControlBranchTree::OnBranchTreeExpansionChanged(TSharedPtr<FLoreBranchExplorerBranchData> InItem, bool bInExpanded)
{
	if (!bIsUpdatingTreeView)
	{
		SaveExpandedBranches();
	}
}

void SLoreSourceControlBranchTree::OnBranchTreeDoubleClick(TSharedPtr<FLoreBranchExplorerBranchData> SelectedBranch)
{
	// Branch Selector rows switch from their chevron's actions instead
	if (!Controller->IsConsolidatedView())
	{
		SwitchToBranch(SelectedBranch);
	}
}

FReply SLoreSourceControlBranchTree::OnBranchTreeKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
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

void SLoreSourceControlBranchTree::OnBranchActionsButtonHovered(TSharedPtr<FLoreBranchExplorerBranchData> InBranch)
{
	OpenBranchActions(InBranch);
}

FReply SLoreSourceControlBranchTree::OnBranchActionsButtonClicked(TSharedPtr<FLoreBranchExplorerBranchData> InBranch)
{
	OpenBranchActions(InBranch);
	return FReply::Handled();
}

FReply SLoreSourceControlBranchTree::OnBranchSelectorRowMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent, TSharedPtr<FLoreBranchExplorerBranchData> InBranch)
{
	if (InBranch.IsValid() && InBranch->Id != BranchActionsBranchId)
	{
		CloseBranchActions();
	}
	return FReply::Unhandled();
}

TSharedPtr<SLoreBranchActionsMenu> SLoreSourceControlBranchTree::OpenBranchActions(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranch)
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
		.OnBack(this, &SLoreSourceControlBranchTree::OnBranchActionsBack);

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

	Menu->GetOnMenuDismissed().AddSP(this, &SLoreSourceControlBranchTree::OnBranchActionsDismissed);
	BranchActionsMenu = Menu;
	BranchActionsMenuContent = Content;
	BranchActionsBranchId = InBranch->Id;
	return Content;
}

void SLoreSourceControlBranchTree::CloseBranchActions()
{
	if (const TSharedPtr<IMenu> Menu = BranchActionsMenu.Pin())
	{
		Menu->Dismiss();
	}
	BranchActionsMenu.Reset();
	BranchActionsMenuContent.Reset();
	BranchActionsBranchId.Reset();
}

void SLoreSourceControlBranchTree::OnBranchActionsDismissed(TSharedRef<IMenu> InMenu)
{
	if (BranchActionsMenu.Pin().Get() == &InMenu.Get())
	{
		BranchActionsMenu.Reset();
		BranchActionsMenuContent.Reset();
		BranchActionsBranchId.Reset();
	}
}

FReply SLoreSourceControlBranchTree::OnBranchActionsBack()
{
	// Focus moves first, so the menu stack sees it stay in the Branch Selector rather than leave the menus
	FSlateApplication::Get().SetKeyboardFocus(BranchTreeView, EFocusCause::SetDirectly);
	CloseBranchActions();
	return FReply::Handled();
}

FReply SLoreSourceControlBranchTree::FocusFirstBranchAction(const TSharedPtr<SLoreBranchActionsMenu>& InMenu)
{
	return InMenu.IsValid() ? InMenu->FocusFirstAction() : FReply::Handled();
}

TArray<FLoreBranchAction> SLoreSourceControlBranchTree::MakeBranchActions(const TSharedRef<FLoreBranchExplorerBranchData>& InBranch)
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

bool SLoreSourceControlBranchTree::HasChildBranches(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranch) const
{
	const TArray<TSharedPtr<FLoreBranchExplorerBranchData>>* Children = BranchParentToChildrenMap.Find(InBranch->Id);
	return Children != nullptr && !Children->IsEmpty();
}

bool SLoreSourceControlBranchTree::SwitchToBranch(TSharedPtr<FLoreBranchExplorerBranchData> InBranch)
{
	if (InBranch.IsValid())
	{
		return Controller->SwitchBranch(InBranch.ToSharedRef());
	}
	return false;
}

bool SLoreSourceControlBranchTree::HasBranchSearchText() const
{
	return BranchSearchBox.IsValid() && !BranchSearchBox->GetText().IsEmpty();
}

void SLoreSourceControlBranchTree::SwitchToBranchByName()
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

ELoreSwitchBranchByNameResult SLoreSourceControlBranchTree::SwitchToTypedBranch(const FString& InTypedBranch)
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

FReply SLoreSourceControlBranchTree::OnSwitchToBranchByNameClicked()
{
	SwitchToBranchByName();
	return FReply::Handled();
}

void SLoreSourceControlBranchTree::OnBranchSearchTextCommitted(const FText& InText, ETextCommit::Type InCommitType)
{
	if (InCommitType == ETextCommit::OnEnter)
	{
		SwitchToBranchByName();
	}
}

void SLoreSourceControlBranchTree::MergeFromBranch(TSharedPtr<FLoreBranchExplorerBranchData> InBranch)
{
	if (InBranch.IsValid())
	{
		Controller->MergeBranch(InBranch.ToSharedRef());
	}
}

void SLoreSourceControlBranchTree::ArchiveBranch(TSharedPtr<FLoreBranchExplorerBranchData> InBranch)
{
	if (InBranch.IsValid())
	{
		Controller->ArchiveBranch(InBranch.ToSharedRef());
	}
}

void SLoreSourceControlBranchTree::UnarchiveBranch(TSharedPtr<FLoreBranchExplorerBranchData> InBranch)
{
	if (InBranch.IsValid())
	{
		Controller->UnarchiveBranch(InBranch.ToSharedRef());
	}
}

void SLoreSourceControlBranchTree::RefreshBranchItems()
{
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
}

void SLoreSourceControlBranchTree::CollapseAllBranches()
{
	TGuardValue<bool> Guard(bIsUpdatingTreeView, true);

	const TArray<TSharedPtr<FLoreBranchExplorerBranchData>>& BranchList = Controller->GetBranches();
	for (const TSharedPtr<FLoreBranchExplorerBranchData>& Branch : BranchList)
	{
		BranchTreeView->SetItemExpansion(Branch, false);
	}
}

bool SLoreSourceControlBranchTree::ExpandBranch(const FString& InBranchId)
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

TArray<FString> SLoreSourceControlBranchTree::GetExpandedBranchIds() const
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

void SLoreSourceControlBranchTree::ExpandBranches(const TArray<FString>& BranchIds)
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

void SLoreSourceControlBranchTree::SaveExpandedBranches()
{
	// A search expands everything it shows, which is not the user's choice
	if (IsSearchingBranches())
	{
		return;
	}

	const TArray<FString> ExpandedBranchIds = GetExpandedBranchIds();
	Controller->SetPersistentExpandedBranchIds(ExpandedBranchIds);
}

void SLoreSourceControlBranchTree::RestoreExpandedBranches()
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

void SLoreSourceControlBranchTree::Refresh()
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

void SLoreSourceControlBranchTree::SelectBranch(const TSharedRef<FLoreBranchExplorerBranchData>& InBranch)
{
	// A row under a collapsed parent can't be selected
	if (ExpandBranch(InBranch->Id))
	{
		SaveExpandedBranches();
	}
	BranchTreeView->SetSelection(InBranch, ESelectInfo::Direct);
	if (IsBranchTreeShown() && !BranchTreeView->WidgetFromItem(InBranch).IsValid())
	{
		RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateSP(this, &SLoreSourceControlBranchTree::ScrollSelectedBranchIntoView));
	}
}

EActiveTimerReturnType SLoreSourceControlBranchTree::ScrollSelectedBranchIntoView(double InCurrentTime, float InDeltaTime)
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

TSharedRef<SImage> SLoreSourceControlBranchTree::GetBranchIcon(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranchData)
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

FText SLoreSourceControlBranchTree::GetBranchDisplayName(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranchData)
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

FText SLoreSourceControlBranchTree::GetBranchLabel(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranchData)
{
	return InBranchData.IsValid() && InBranchData->bDeletedRemote
		? FText::Format(LOCTEXT("ArchivedBranchLabel", "[Archived] {0}"), GetBranchDisplayName(InBranchData))
		: GetBranchDisplayName(InBranchData);
}

FSlateColor SLoreSourceControlBranchTree::GetBranchNameColor(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranchData)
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

FSlateColor SLoreSourceControlBranchTree::GetArchivedBranchColor(const TSharedPtr<FLoreBranchExplorerBranchData>& InBranchData) const
{
	return (BranchTreeView.IsValid() && BranchTreeView->IsItemSelected(InBranchData)) ? FSlateColor::UseForeground() : FStyleColors::Hover;
}

#undef LOCTEXT_NAMESPACE
