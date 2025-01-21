// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"

#include "Textures/SlateIcon.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "Widgets/Views/SListView.h"

struct FCinematicProduction;

/** Structure for the list view of menu entires */
struct FProductionWizardMenuEntry
{
	/** Displayed menu entry text */
	FText Label;

	/** Displayed menu entry icon */
	FSlateIcon Icon;

	/** Widget to attach to the content panel slot when this menu entry is selected */
	TSharedPtr<SWidget> Panel;
};

/** 
 * Button used in the Productions panel, containing functionality for a single FCinematicProduction.
 * This button supports right-click (for renaming) and will show an editable text box for the user to rename a button.
 */
class SProductionListButton : public SButton
{
public:
	SProductionListButton();

	SLATE_BEGIN_ARGS(SProductionListButton)
		: _ProductionID()
		{ }

		/** ID of the production that this button controls */
		SLATE_ATTRIBUTE(FGuid, ProductionID)

	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** OnMouseButtonDown is overridden because the base class SButton ignores right-clicks */
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;

	/** Put the editable text block into edit mode */
	void EnterEditMode();

private:
	/** ID of the production that this button controls */
	TSlateAttribute<FGuid, EInvalidateWidgetReason::Paint> ProductionID;

	/** User-editable text widget for renaming the production */
	TSharedPtr<SInlineEditableTextBlock> EditableTextBlock;

	/** Hover state, used to determine color/opacity of the button icon */
	bool bIsHovered = false;
};

/**
 * Main UI widget for the Production Wizard Tool
 */
class SProductionWizard : public SCompoundWidget
{
public:
	SProductionWizard() = default;
	~SProductionWizard();

	SLATE_BEGIN_ARGS(SProductionWizard) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	/** Creates the list of productions used by the production list view widget*/
	void UpdateProductionList();

	/** Creates the menu on the left side of the production wizard */
	TSharedRef<SWidget> MakeMenuPanel();

	/** Creates the buttons on the bottom of the production wizard */
	TSharedRef<SWidget> MakeButtonsPanel();

	/** Functions for creating the panels for each of the production wizard's menu entries */
	TSharedRef<SWidget> MakeRevisionControlPanel();
	TSharedRef<SWidget> MakeProductionsPanel();
	TSharedRef<SWidget> MakeSequencerSettingsPanel();
	TSharedRef<SWidget> MakeNamingTokensPanel();
	TSharedRef<SWidget> MakeAssetNamingPanel();
	TSharedRef<SWidget> MakeFolderHierarchyPanel();

	/** Creates the widget displaying the active production, used commonly by each of the production menu entry panels */
	TSharedRef<SWidget> MakeActiveProductionWidget();

	/** Generates a row in the menu list views */
	TSharedRef<ITableRow> OnGenerateMenuRow(TSharedPtr<FProductionWizardMenuEntry> MenuEntry, const TSharedRef<STableViewBase>& OwnerTable);

	/** Generates a row in the production list view */
	TSharedRef<ITableRow> OnGenerateProductionRow(TSharedPtr<FCinematicProduction> InItem, const TSharedRef<STableViewBase>& OwnerTable);

	/** Callback when one of the user menu entries is selected, which will cause its panel to be displayed on the right side of the production wizard */
	void OnUserMenuSelectionChanged(TSharedPtr<FProductionWizardMenuEntry> SelectedEntry, ESelectInfo::Type SelectInfo);

	/** Callback when one of the production menu entries is selected, which will cause its panel to be displayed on the right side of the production wizard */
	void OnProductionMenuSelectionChanged(TSharedPtr<FProductionWizardMenuEntry> SelectedEntry, ESelectInfo::Type SelectInfo);

	/** Callback when the production list view is finished regenerating its rows */
	void OnProductionListItemsRebuilt();

private:
	/** Slots for the menu and menu entry content panels */
	SSplitter::FSlot* MenuPanelSlot = nullptr;
	SSplitter::FSlot* ContentPanelSlot = nullptr;

	/** List items sources for the menu list views */
	TArray<TSharedPtr<FProductionWizardMenuEntry>> UserMenuEntries;
	TArray<TSharedPtr<FProductionWizardMenuEntry>> ProductionMenuEntries;

	/** Menu list views, which allow the user to select a step in the production wizard */
	TSharedPtr<SListView<TSharedPtr<FProductionWizardMenuEntry>>> UserMenuListView;
	TSharedPtr<SListView<TSharedPtr<FProductionWizardMenuEntry>>> ProductionMenuListView;

	/** List items sources for the production list view */
	TArray<TSharedPtr<FCinematicProduction>> ProductionList;

	/** Production list views, which allows the user to interact with one of the available productions in the Productions menu */
	TSharedPtr<SListView<TSharedPtr<FCinematicProduction>>> ProductionListView;

	/** Button belonging to one of the production list view rows that needs to be put into edit mode for the user to rename its production */
	TSharedPtr<SProductionListButton> ProductionListButtonToRename;

	/** Handle to the delegate which responds to changes in UProductionSettings list of productions */
	FDelegateHandle ProductionListChangedHandle;
};
