// Copyright Epic Games, Inc. All Rights Reserved.
	

#include "AIAssistantSlateQuerier.h"

#include "EditorModes.h"
#include "Internationalization/Regex.h"
#include "LevelEditorSubsystem.h"
#include "EditorModeManager.h"
#include "IDetailsView.h"
#include "Interfaces/IMainFrameModule.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Toolkits/BaseToolkit.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Text/SRichTextBlock.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Docking/SDockTab.h"
#include "Filters/SFilterSearchBox.h"
#include "SGraphNode.h"
#include "Framework/Application/SlateApplication.h"

#include "AIAssistant.h"
#include "AIAssistantSubsystem.h"
#include "AIAssistantWebBrowser.h"
#include "AIAssistantLog.h"


#define LOCTEXT_NAMESPACE "FAIAssistantSlateQuerier"


//
// FAIAssistantSlateQueryContext
//
// Used for accumulating UI context information, and ultimately building strings for the query.
//


struct FAIAssistantSlateQueryContext
{
	TSharedPtr<SWidget> LastPickedWidget;
	TArray<FText> GeneratedContextItems;

	FText GeneratedQuery = FText();
	FText GeneratedContext = FText();
	FText GeneratedQueryInstructions = FText();
};


//
// Statics
//


static TSharedRef<SWidget> FindClosestWidgetOfType(const FWidgetPath& WidgetPathToTest, const FName& WidgetType)
{
	for (int32 WidgetIndex = WidgetPathToTest.Widgets.Num() - 1; WidgetIndex >= 0; --WidgetIndex)
	{
		const FArrangedWidget* ArrangedWidget = &WidgetPathToTest.Widgets[WidgetIndex];
		const TSharedRef<SWidget>& ThisWidget = ArrangedWidget->Widget;
		if (ThisWidget->GetType() == WidgetType)
		{
			return ThisWidget;
		}
	}
	
	return SNullWidget::NullWidget;
}


static TSharedRef<SWidget> FindFirstWidgetOfType(const FWidgetPath& WidgetPathToTest, const FName& WidgetType)
{
	for (int32 WidgetIndex = 0; WidgetIndex < WidgetPathToTest.Widgets.Num(); WidgetIndex++)
	{
		const FArrangedWidget* ArrangedWidget = &WidgetPathToTest.Widgets[WidgetIndex];
		const TSharedRef<SWidget>& ThisWidget = ArrangedWidget->Widget;
		if (ThisWidget->GetType() == WidgetType)
		{
			return ThisWidget;
		}
	}
	
	return SNullWidget::NullWidget;
}


static void FindChildWidgetsOfType(TArray<TSharedRef<SWidget>>& OutWidgets, TSharedPtr<SWidget> WidgetToTest, const FName& WidgetType)
{
	if (WidgetToTest.IsValid())
	{
		for (int32 ChildIdx = 0; ChildIdx < WidgetToTest->GetChildren()->Num(); ChildIdx++)
		{
			TSharedRef<SWidget> ThisWidget = WidgetToTest->GetChildren()->GetChildAt(ChildIdx);
			if (ThisWidget->GetType() == WidgetType)
			{
				OutWidgets.Add(ThisWidget);
			}
			FindChildWidgetsOfType(OutWidgets, ThisWidget.ToSharedPtr(), WidgetType);
		}
	}
}


static TSharedRef<SWidget> FindChildWidgetOfType(const TSharedPtr<SWidget> WidgetToTest, const FName& WidgetType)
{
	if (WidgetToTest.IsValid())
	{
		for (int32 ChildIdx = 0; ChildIdx < WidgetToTest->GetChildren()->Num(); ChildIdx++)
		{
			TSharedRef<SWidget> ThisWidget = WidgetToTest->GetChildren()->GetChildAt(ChildIdx);
			if (ThisWidget->GetType() == WidgetType)
			{
				return ThisWidget;
			}
			else
			{
				TSharedRef<SWidget> ChildWidget = FindChildWidgetOfType(ThisWidget.ToSharedPtr(), WidgetType);
				if (ChildWidget->GetType() == WidgetType)
				{
					return ChildWidget;
				}
			}
		}
	}
	
	return SNullWidget::NullWidget;
}


static FText FindChildWidgetWithText(const TSharedPtr<SWidget> WidgetToTest)
{
	// get all children and see if any are text widgets.
	// refuse any that only contain numbers (they're probably just values)
	const FRegexPattern AlphaPattern(TEXT("[A-Za-z]+"));
	if (WidgetToTest.IsValid())
	{
		if (WidgetToTest->GetType() == "STextBlock")
		{
			TSharedRef<STextBlock> TextBlock = StaticCastSharedRef<STextBlock>(WidgetToTest.ToSharedRef());
			const FText WidgetText = TextBlock->GetText();
			if (!WidgetText.IsEmpty())
			{
				FRegexMatcher AlphaMatcher(AlphaPattern, WidgetText.ToString());
				if (AlphaMatcher.FindNext())
				{
					return WidgetText;
				}
			}
		}
		for (int32 ChildIdx = 0; ChildIdx < WidgetToTest->GetChildren()->Num(); ChildIdx++)
		{
			TSharedRef<SWidget> ThisWidget = WidgetToTest->GetChildren()->GetChildAt(ChildIdx);
			const FText ChildText = FindChildWidgetWithText(ThisWidget.ToSharedPtr());
			if (!ChildText.IsEmpty())
			{
				return ChildText;
			}
		}
	}
	
	return FText();
}


static FText FindCurrentToolTipText()
{
	for (const TArray<TSharedRef<SWindow>> AllWindows = FSlateApplication::Get().GetTopLevelWindows();
		const TSharedRef<SWindow>& ThisWindow : AllWindows)
	{
		if (ThisWindow->GetType() == EWindowType::ToolTip && ThisWindow->IsVisible())
		{
			return FindChildWidgetWithText(ThisWindow);
		}
	}
	
	return FText();
}


static TSharedRef<SWidget> FindClosestMenuItem(const FWidgetPath& WidgetPath)
{
	if (WidgetPath.IsValid())
	{
		// is it a menu item? Look up for an SMenuEntryBlock or SWidgetBlock.
		TSharedRef<SWidget> MenuItemBlock = FindClosestWidgetOfType(WidgetPath, "SMenuEntryBlock");
		if (MenuItemBlock->GetType() == "SNullWidgetContent")
		{
			MenuItemBlock = FindClosestWidgetOfType(WidgetPath, "SWidgetBlock");
		}
		// disabled menu items *contain* the menu entry block
		if (MenuItemBlock->GetType() == "SNullWidgetContent")
		{
			if (WidgetPath.GetLastWidget()->GetChildren()->Num() > 0)
			{
				for (int32 ChildIdx = 0; ChildIdx < WidgetPath.GetLastWidget()->GetChildren()->Num(); ChildIdx++)
				{
					TSharedRef<SWidget> ThisWidget = WidgetPath.GetLastWidget()->GetChildren()->GetChildAt(ChildIdx);
					if (ThisWidget->GetType() == "SMenuEntryBlock" || ThisWidget->GetType() == "SWidgetBlock")
					{
						MenuItemBlock = ThisWidget;
					}
				}
			}
		}
		if (MenuItemBlock->GetType() != "SNullWidgetContent")
		{
			return MenuItemBlock;
		}
	}

	return SNullWidget::NullWidget;
}


static FWidgetPath FindContextWidgetPath(const FWidgetPath& WidgetPath)
{
	if (const TSharedRef<SWidget> MenuItem = FindClosestMenuItem(WidgetPath);
		MenuItem->GetType() != "SNullWidgetContent")
	{
		TSharedPtr<SWidget> RootWidget = FSlateApplication::Get().GetMenuHostWidget();
		if (RootWidget.IsValid())
		{
			FWidgetPath OutWidgetPath;
			FSlateApplication::Get().GeneratePathToWidgetChecked(RootWidget.ToSharedRef(), OutWidgetPath);
			return OutWidgetPath;
		}
	}
	return WidgetPath;
}


static FText GenerateModeToolContext(const FWidgetPath& WidgetPath)
{
	FText OutContext = FText();

	// if we're in a level editor mode, include which tool is active
	TSharedRef<SWidget> LevelEditor = FindClosestWidgetOfType(WidgetPath, "SLevelEditor");
	if (LevelEditor->GetType() != "SNullWidgetContent")
	{
		FText ToolString;
		ULevelEditorSubsystem* LevelEditorSubsystem = GEditor->GetEditorSubsystem<ULevelEditorSubsystem>();
		if (FEditorModeTools* ModeManager = LevelEditorSubsystem->GetLevelEditorModeManager())
		{
			UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
			TArray<FEditorModeInfo> ModeInfos = AssetEditorSubsystem->GetEditorModeInfoOrderedByPriority();
			for (const FEditorModeInfo& ModeInfo : ModeInfos)
			{
				FString ThisModeID = ModeInfo.ID.ToString();
				if (UEdMode* EdMode = ModeManager->GetActiveScriptableMode(ModeInfo.ID))
				{
					TWeakPtr<FModeToolkit> ModeToolkit = EdMode->GetToolkit();
					if (ModeToolkit.IsValid())
					{
						FText ToolDisplayName = ModeToolkit.Pin()->GetActiveToolDisplayName();
						if (!ToolDisplayName.IsEmpty())
						{
							return FText::Format(LOCTEXT("EditorName_ModeToolFormat", "The {0} tool is active for {1} mode."), ToolDisplayName, ModeInfo.Name);
						}
					}
				}
			}
		}
	}

	return OutContext;
}


static FText FindItemName(const FWidgetPath& WidgetPath, FAIAssistantSlateQueryContext& SlateQueryContext)
{
	FText OutName = FText();
	FText OutDescriptor = LOCTEXT("ItemDescriptor_Generic", "control");
	TSet<FName> ButtonTypes = TSet<FName>({
		"SButton",
		"SPrimaryButton",
		"SCheckbox"
		});

	FText ChildText = FText();

	if (!WidgetPath.IsValid())
	{
		return OutName;
	}

	// Is it a graph node?
	// Look up for an SGraphEditor and then down for an SGraphPanel. Whatever is the child of that SGraphPanel is our SGraphNode.
	// Note that this rests on the assumption that SGraphPanel only contains children that are SGraphNodes. This assumption is also
	// made in the code of SGraphPanel itself.
	TSharedPtr<SGraphEditor> GraphEditor;
	for (int32 WidgetIndex = WidgetPath.Widgets.Num() - 1; WidgetIndex >= 0; --WidgetIndex)
	{
		const FArrangedWidget* ArrangedWidget = &WidgetPath.Widgets[WidgetIndex];
		const TSharedRef<SWidget>& ThisWidget = ArrangedWidget->Widget;
		if (ThisWidget->GetType() == "SGraphEditor")
		{
			for (int32 EditorDescendantIndex = WidgetIndex; EditorDescendantIndex < WidgetPath.Widgets.Num(); EditorDescendantIndex++)
			{
				const FArrangedWidget* DescendantArrangedWidget = &WidgetPath.Widgets[EditorDescendantIndex];
				const TSharedRef<SWidget>& ThisDescendantWidget = DescendantArrangedWidget->Widget;
				if (ThisDescendantWidget->GetType() == "SGraphPanel" && (EditorDescendantIndex + 1 < WidgetPath.Widgets.Num()))
				{
					const FArrangedWidget* NodeArrangedWidget = &WidgetPath.Widgets[EditorDescendantIndex+1];
					const TSharedRef<SWidget>& ThisNodeWidget = NodeArrangedWidget->Widget;
					if (ThisNodeWidget->GetType() == "SNiagaraOverviewStackNode")
					{
						// Niagara emitters don't typically have useful node names
						continue;
					}
					const TSharedPtr<SGraphNode> AsGraphNode = StaticCastSharedPtr<SGraphNode>(ThisNodeWidget.ToSharedPtr());
					OutName = AsGraphNode->GetNodeObj()->GetNodeTitle(ENodeTitleType::MenuTitle);
					OutDescriptor = LOCTEXT("ItemDescriptor_GraphNode", "graph node");
					SlateQueryContext.LastPickedWidget = ThisNodeWidget.ToSharedPtr();
				}
			}
		}
	}


	// Is it a button? Look up for an SButton and then down for the text.
	TSharedPtr<SWidget> Button;
	for (int32 WidgetIndex = WidgetPath.Widgets.Num() - 1; WidgetIndex >= 0; --WidgetIndex)
	{
		const FArrangedWidget* ArrangedWidget = &WidgetPath.Widgets[WidgetIndex];
		const TSharedRef<SWidget>& ThisWidget = ArrangedWidget->Widget;
		if (ButtonTypes.Contains(ThisWidget->GetType()))
		{
			Button = ThisWidget.ToSharedPtr();
		}
	}
	// Disabled buttons *contain* the menu entry block.
	if (!Button.IsValid() && WidgetPath.GetLastWidget()->GetChildren()->Num() > 0)
	{
		for (int32 ChildIdx = 0; ChildIdx < WidgetPath.GetLastWidget()->GetChildren()->Num(); ChildIdx++)
		{
			TSharedRef<SWidget> ThisWidget = WidgetPath.GetLastWidget()->GetChildren()->GetChildAt(ChildIdx);
			if (ButtonTypes.Contains(ThisWidget->GetType()))
			{
				Button = ThisWidget.ToSharedPtr();
			}
		}
	}
	if (Button.IsValid())
	{
		ChildText = FindChildWidgetWithText(Button);
		if (!ChildText.IsEmpty() || !FindCurrentToolTipText().IsEmpty())
		{
			OutName = (!ChildText.IsEmpty()) ? ChildText : LOCTEXT("ButtonWithNoTextPlaceholderName", "[icon-only]");
			OutDescriptor = LOCTEXT("ItemDescriptor_Button", "button");
			SlateQueryContext.LastPickedWidget = Button;
		}
	}


	// Is it a toolbar button? Look for an SToolbarButtonBlock.
	TSharedRef<SWidget> ToolbarItemBlock = FindClosestWidgetOfType(WidgetPath, "SToolBarButtonBlock");
	if (ToolbarItemBlock->GetType() == "SNullWidgetContent")
	{
		ToolbarItemBlock = FindClosestWidgetOfType(WidgetPath, "SToolBarComboButtonBlock");
	}
	// Disabled items *contain* the entry block.
	if (ToolbarItemBlock->GetType() == "SNullWidgetContent")
	{
		if (WidgetPath.GetLastWidget()->GetChildren()->Num() > 0)
		{
			for (int32 ChildIdx = 0; ChildIdx < WidgetPath.GetLastWidget()->GetChildren()->Num(); ChildIdx++)
			{
				TSharedRef<SWidget> ThisWidget = WidgetPath.GetLastWidget()->GetChildren()->GetChildAt(ChildIdx);
				if (ThisWidget->GetType() == "SToolBarButtonBlock" || ThisWidget->GetType() == "SToolBarComboButtonBlock")
				{
					ToolbarItemBlock = ThisWidget;
				}
			}
		}
	}
	if (ToolbarItemBlock->GetType() != "SNullWidgetContent")
	{
		ChildText = FindChildWidgetWithText(ToolbarItemBlock);
		if (!ChildText.IsEmpty() || !FindCurrentToolTipText().IsEmpty())
		{
			OutName = (!ChildText.IsEmpty()) ? ChildText : LOCTEXT("ButtonWithNoTextPlaceholderName", "[icon-only]");
			OutDescriptor = LOCTEXT("ItemDescriptor_ToolbarButton", "toolbar button");
			SlateQueryContext.LastPickedWidget = ToolbarItemBlock.ToSharedPtr();
		}
	}


	// Is it a search/filter field?
	FText HintText;
	TSharedRef<SWidget> SearchBox = FindClosestWidgetOfType(WidgetPath, "SSearchBox");
	if (SearchBox->GetType() != "SNullWidgetContent")
	{
		TSharedRef<SSearchBox> ThisSearchBoxCast = StaticCastSharedRef<SSearchBox>(SearchBox);
		HintText = ThisSearchBoxCast->GetHintText();
	}
	else
	{
		SearchBox = FindClosestWidgetOfType(WidgetPath, "SFilterSearchBox");
		if (SearchBox->GetType() != "SNullWidgetContent")
		{
			TSharedRef<SWidget> EditableText = FindChildWidgetOfType(SearchBox, "SEditableText");
			if (EditableText->GetType() != "SNullWidgetContent")
			{
				TSharedRef<SEditableText> ThisEditableTextCast = StaticCastSharedRef<SEditableText>(EditableText);
				HintText = ThisEditableTextCast->GetHintText();
			}
		}
	}
	if (SearchBox->GetType() != "SNullWidgetContent")
	{
		OutName = FText::Format(LOCTEXT("SearchBoxFormat", "{0}"), (HintText.IsEmpty()) ? LOCTEXT("SearchBoxDefaultName","search") : HintText);
		OutDescriptor = LOCTEXT("ItemDescriptor_SearchBox", " box");
		SlateQueryContext.LastPickedWidget = SearchBox.ToSharedPtr();
	}

	// Is it a console input box?
	TSharedRef<SWidget> ConsoleInputBox = FindClosestWidgetOfType(WidgetPath, "SConsoleInputBox");
	if (ConsoleInputBox->GetType() != "SNullWidgetContent")
	{
		TSharedRef<SWidget> EditableText = FindChildWidgetOfType(ConsoleInputBox, "SMultiLineEditableTextBox");
		if (EditableText->GetType() != "SNullWidgetContent")
		{
			TSharedRef<SMultiLineEditableTextBox> ThisMultiLineEditableTextBoxCast = StaticCastSharedRef<SMultiLineEditableTextBox>(EditableText);
			HintText = ThisMultiLineEditableTextBoxCast->GetHintText();
		}
		OutName = FText::Format(LOCTEXT("ConsoleInputBoxFormat", "{0}"), (HintText.IsEmpty() ? LOCTEXT("ConsoleInputBoxDefaultName","Console") : HintText));
		OutDescriptor = LOCTEXT("ItemDescriptor_ConsoleInputBox", " input box");
		SlateQueryContext.LastPickedWidget = ConsoleInputBox.ToSharedPtr();
	}

	// Is it a menu item? Look up for an SMenuEntryBlock or SWidgetBlock and then down for the text.
	TSharedRef<SWidget> MenuItemBlock = FindClosestMenuItem(WidgetPath);
	if (MenuItemBlock->GetType() != "SNullWidgetContent")
	{
		ChildText = FindChildWidgetWithText(MenuItemBlock);
		if (!ChildText.IsEmpty())
		{
			OutName = ChildText;
			OutDescriptor = LOCTEXT("ItemDescriptor_Menu", "menu item");
			SlateQueryContext.LastPickedWidget = MenuItemBlock.ToSharedPtr();
		}
	}

	// Is it a details panel property? Look up for an SDetailSingleItemRow [could be others?] then down through the SPropertyNameWidget.
	TSharedRef<SWidget> PropertyRow = FindClosestWidgetOfType(WidgetPath, "SDetailSingleItemRow");
	if (PropertyRow->GetType() != "SNullWidgetContent")
	{
		TSharedRef<SWidget> PropertyNameWidget = FindChildWidgetOfType(PropertyRow, "SPropertyNameWidget");
		if (PropertyNameWidget->GetType() != "SNullWidgetContent")
		{
			ChildText = FindChildWidgetWithText(PropertyNameWidget);
			if (!ChildText.IsEmpty())
			{
				OutName = ChildText;
				OutDescriptor = LOCTEXT("ItemDescriptor_Property", "setting");
				SlateQueryContext.LastPickedWidget = PropertyRow.ToSharedPtr();
			}
		}
	}

	// Is it a breadcrumb trail button?
	TSharedRef<SWidget> BreadcrumbTrail = FindClosestWidgetOfType(WidgetPath, "SBreadcrumbTrail<FNavigationCrumb>");
	if (BreadcrumbTrail->GetType() != "SNullWidgetContent")
	{
		TSharedRef<SWidget> BreadcrumbButton = FindClosestWidgetOfType(WidgetPath, "SButton");
		ChildText = FindChildWidgetWithText(BreadcrumbButton);
		if (!ChildText.IsEmpty())
		{
			OutName = ChildText;
			OutDescriptor = LOCTEXT("ItemDescriptor_Breadcrumb", "navigation breadcrumb");
			SlateQueryContext.LastPickedWidget = BreadcrumbButton.ToSharedPtr();
		}
	}

	// Is it an asset tile item?
	TSharedRef<SWidget> AssetTileItem = FindClosestWidgetOfType(WidgetPath, "SAssetTileItem");
	if (AssetTileItem->GetType() != "SNullWidgetContent")
	{
		// TSharedRef<SAssetTileItem> ThisAssetTileItemCast = StaticCastSharedRef<SAssetTileItem>(AssetTileItem);
		TSharedRef<SWidget> AssetThumbnail = FindClosestWidgetOfType(WidgetPath, "SAssetThumbnail");
		if (AssetThumbnail->GetType() != "SNullWidgetContent")
		{
			ChildText = FindChildWidgetWithText(AssetThumbnail); // This returns TYPE of asset instead of name
			OutDescriptor = LOCTEXT("ItemDescriptor_Asset", "asset");
			if (!ChildText.IsEmpty())
			{
				OutName = ChildText;
				SlateQueryContext.LastPickedWidget = AssetThumbnail.ToSharedPtr();
			}
		}
		else
		{
			ChildText = FindChildWidgetWithText(AssetTileItem);
			OutDescriptor = LOCTEXT("ItemDescriptor_Folder", "asset folder");
			if (!ChildText.IsEmpty())
			{
				OutName = ChildText;
				SlateQueryContext.LastPickedWidget = AssetTileItem.ToSharedPtr();
			}
		}
	}

	if (!OutName.IsEmpty())
	{
		return FText::Format(LOCTEXT("ItemName_Format", " the \"{0}\" {1}"), { OutName, OutDescriptor });
	}
	
	return OutName;
}


static FText FindTabName(const FWidgetPath& WidgetPath, FAIAssistantSlateQueryContext& SlateQueryContext)
{
	FText OutName = FText();

	TSharedRef<SWidget> TabStack = FindClosestWidgetOfType(WidgetPath, "SDockingTabStack");
	if (TabStack->GetType() != "SNullWidgetContent")
	{
		TArray<TSharedRef<SWidget>> DockTabs;
		FindChildWidgetsOfType(DockTabs, TabStack.ToSharedPtr(), "SDockTab");
		for (auto& ThisTab : DockTabs)
		{
			TSharedRef<SDockTab> ThisTabCast = StaticCastSharedRef<SDockTab>(ThisTab);
			if (ThisTabCast->GetTabRole() == ETabRole::MajorTab || ThisTabCast->GetTabRole() == ETabRole::DocumentTab)
			{
				return OutName;
			}
			if (ThisTabCast->IsForeground())
			{
				SlateQueryContext.LastPickedWidget = TabStack.ToSharedPtr();
				OutName = ThisTabCast->GetTabLabel();
			}
		}
	}
	
	if (!OutName.IsEmpty())
	{
		return FText::Format(LOCTEXT("TabName_Format", " the {0} panel"), { OutName });
	}
	
	return OutName;
}


static FText GenerateDetailsViewContext(const FWidgetPath& WidgetPath, FAIAssistantSlateQueryContext& SlateQueryContext)
{
	FText OutContext = FText();

	// if we're in a details panel, include the class of actor or object that we're editing
	const TSharedRef<SWidget> DetailsView = FindClosestWidgetOfType(WidgetPath, "SDetailsView");
	if (DetailsView->GetType() != "SNullWidgetContent")
	{
		const TSharedRef<IDetailsView> DetailsViewCast = StaticCastSharedRef<IDetailsView>(DetailsView);
		if (DetailsViewCast->GetSelectedActors().Num() > 0)
		{
			FString ActorName;
			DetailsViewCast->GetSelectedActors()[0]->GetClass()->GetName(ActorName);
			const FText ActorClass = FText::FromString(ActorName);
			SlateQueryContext.GeneratedContextItems.Add(FText::Format(LOCTEXT("QueryContextDetailsObjectAddition", "The property panel I'm working in is editing at least one actor of the class \"{0}\"."), ActorClass));
		}
		else if (DetailsViewCast->GetSelectedObjects().Num() > 0)
		{
			FString ObjectName;
			DetailsViewCast->GetSelectedObjects()[0]->GetClass()->GetName(ObjectName);
			const FText ObjectClass = FText::FromString(ObjectName);
			SlateQueryContext.GeneratedContextItems.Add(FText::Format(LOCTEXT("QueryContextDetailsObjectAddition", "The property panel I'm working in is editing at least one object of the class \"{0}\"."), ObjectClass));
		}
	}

	return OutContext;
}


static FText FindEditorName(const FWidgetPath& WidgetPath, FAIAssistantSlateQueryContext& SlateQueryContext)
{
	FText OutName = FText();

	if (!WidgetPath.IsValid())
	{
		return OutName;
	}

	// is it in the status bar?
	TSharedRef<SWidget> StatusBar = FindClosestWidgetOfType(WidgetPath, "SStatusBar");
	if (StatusBar->GetType() != "SNullWidgetContent")
	{
		SlateQueryContext.LastPickedWidget = StatusBar.ToSharedPtr();
		return LOCTEXT("TabName_StatusBar", " the Status Bar");
	}

	TSet<FEditorModeID> BlockedModeIDs = TSet<FEditorModeID>({
		FBuiltinEditorModes::EM_Default,
		"EditMode.SubTrackEditMode"
		});

	TSharedRef<SWidget> DockingArea = FindFirstWidgetOfType(WidgetPath, "SDockingArea");
	if (DockingArea->GetType() != "SNullWidgetContent")
	{
		TSharedRef<SWidget> TabStack = FindChildWidgetOfType(DockingArea.ToSharedPtr(), "SDockingTabStack");
		if (TabStack->GetType() != "SNullWidgetContent")
		{
			// are we in the level editor?
			TSharedRef<SWidget> LevelEditor = FindChildWidgetOfType(TabStack, "SLevelEditor");
			if (LevelEditor->GetType() != "SNullWidgetContent")
			{
				FText ModeString;
				ULevelEditorSubsystem* LevelEditorSubsystem = GEditor->GetEditorSubsystem<ULevelEditorSubsystem>();
				if (FEditorModeTools* ModeManager = LevelEditorSubsystem->GetLevelEditorModeManager())
				{
					UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
					TArray<FEditorModeInfo> ModeInfos = AssetEditorSubsystem->GetEditorModeInfoOrderedByPriority();
					for (const FEditorModeInfo& ModeInfo : ModeInfos)
					{
						if (ModeString.IsEmpty() && ModeManager->IsModeActive(ModeInfo.ID) && !BlockedModeIDs.Contains(ModeInfo.ID))
						{
							ModeString = FText::Format(LOCTEXT("EditorName_ModeFormat", " with {0} mode active"), { ModeInfo.Name });
						}
					}
				}
				SlateQueryContext.LastPickedWidget = LevelEditor.ToSharedPtr();
				return FText::Format(LOCTEXT("EditorName_LevelEditorAndMode", " the Level Editor{0}"), ModeString);
			}

			// if not, are we in a different asset editor?
			TArray<TSharedRef<SWidget>> DockTabs;
			FindChildWidgetsOfType(DockTabs, TabStack.ToSharedPtr(), "SDockTab");
			for (auto& ThisTab : DockTabs)
			{
				TSharedRef<SDockTab> ThisTabCast = StaticCastSharedRef<SDockTab>(ThisTab);
				if (ThisTabCast->IsForeground())
				{
					TSharedPtr<FTabManager> PickedWidgetTabManager = ThisTabCast->GetTabManagerPtr();

					if (PickedWidgetTabManager.IsValid())
					{
						UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
						TArray<UObject*> AllEditedAssets = AssetEditorSubsystem->GetAllEditedAssets();
						for (auto& ThisEditedAsset : AllEditedAssets)
						{
							IAssetEditorInstance* ThisEditor = AssetEditorSubsystem->FindEditorForAsset(ThisEditedAsset, false);
							if (ThisEditor->GetAssociatedTabManager() == PickedWidgetTabManager)
							{
								SlateQueryContext.LastPickedWidget = TabStack.ToSharedPtr();
								return FText::Format(LOCTEXT("EditorName_AssetEditorFormat", " the {0} editor"), { FText::FromName(ThisEditor->GetEditorName()) });
							}
						}
					}
				}
			}
		}
	}

	// Is it in a drawer overlay?
	TSharedRef<SWidget> DrawerOverlay = FindFirstWidgetOfType(WidgetPath, "SDrawerOverlay");
	if (DrawerOverlay->GetType() != "SNullWidgetContent")
	{
		FText DrawerName;

		TSharedRef<SWidget> DrawerWidget = FindChildWidgetOfType(DrawerOverlay, "SContentBrowser");
		if (DrawerWidget->GetType() != "SNullWidgetContent")
		{
			DrawerName = LOCTEXT("DrawerName_ContentBrowser", "ContentBrowser");
		}
		else
		{
			DrawerWidget = FindChildWidgetOfType(DrawerOverlay, "SOutputLog");
			if (DrawerWidget->GetType() != "SNullWidgetContent")
			{
				DrawerName = LOCTEXT("DrawerName_OutputLog", "OutputLog");
			}
		}
		// Are there other items that are commonly in drawers?

		if (!DrawerName.IsEmpty())
		{
			SlateQueryContext.LastPickedWidget = DrawerWidget.ToSharedPtr();
			return FText::Format(LOCTEXT("DrawerNameFormat", "the {0} drawer"), DrawerName);
		}
	}

	TSharedRef<SWindow> WidgetWindow = WidgetPath.GetWindow();
	// is it the main window that hosts the level editor?
	if (FModuleManager::Get().IsModuleLoaded("LevelEditor"))
	{
		IMainFrameModule& MainFrameModule = FModuleManager::LoadModuleChecked<IMainFrameModule>(TEXT("MainFrame"));
		if (WidgetWindow.ToSharedPtr() == MainFrameModule.GetParentWindow())
		{
			return LOCTEXT("WindowMainFrame_Title", " the editor's main window");
		}
	}
	
	// does the window have a title, like the Project Browser or Color Picker?
	FText WindowTitle = WidgetWindow->GetTitle();
	if (!WindowTitle.IsEmpty())
	{
		SlateQueryContext.LastPickedWidget = WidgetWindow.ToSharedPtr();
		return FText::Format(LOCTEXT("WindowNameFormat_Title", " the {0} window"), WindowTitle);
	}

	// TODO: how to find other editor contexts?
	return OutName;
}


static FText FindTextUnderCursor(const FWidgetPath& WidgetPath, FAIAssistantSlateQueryContext& AccumulatedSlateQueryContext)
{
	FText OutText;

	if (WidgetPath.IsValid())
	{
		const FRegexPattern AlphaPattern(TEXT("[A-Za-z]+"));
		TSharedRef<SWidget> WidgetToTest = WidgetPath.GetLastWidget();
		FText WidgetText;
		if (WidgetToTest->GetType() == "STextBlock")
		{
			TSharedRef<STextBlock> TextBlock = StaticCastSharedRef<STextBlock>(WidgetToTest);
			WidgetText = TextBlock->GetText();
		}
		else if (WidgetToTest->GetType() == "SRichTextBlock")
		{
			TSharedRef<SRichTextBlock> TextBlock = StaticCastSharedRef<SRichTextBlock>(WidgetToTest);
			WidgetText = TextBlock->GetText();
		}
		if (!WidgetText.IsEmpty())
		{
			FRegexMatcher AlphaMatcher(AlphaPattern, WidgetText.ToString());
			if (AlphaMatcher.FindNext())
			{
				OutText = WidgetText;
			}
		}

		if (!OutText.IsEmpty())
		{
			AccumulatedSlateQueryContext.LastPickedWidget = WidgetToTest;
		}
	}

	return OutText;
}


static FString CleanExtraWhiteSpaceFromString(const FString& InString)
{
	FString CleanString = "";
	static const FRegexPattern WhiteSpacePattern(TEXT("(\\S+)"));
	FRegexMatcher Matcher(WhiteSpacePattern, InString);
	while (Matcher.FindNext())
	{
		if (!CleanString.IsEmpty())
		{
			CleanString += " ";
		}
		
		CleanString += Matcher.GetCaptureGroup(1);
	}

	return MoveTemp(CleanString);
}


//
// UE::AIAssistant::SlateQuerier
//


void UE::AIAssistant::SlateQuerier::QueryAIAssistantAboutSlateWidgetUnderCursor()
{
	TSharedPtr<SAIAssistantWebBrowser> AIAssistantWebBrowserWidget =
		FModuleManager::LoadModuleChecked<FAIAssistantModule>(UE_PLUGIN_NAME).GetAIAssistantWebBrowserWidget();
	check(AIAssistantWebBrowserWidget.IsValid());


	// Get the path to the widget under the cursor.
	
	FWidgetPath WidgetPath;
	{
		const FVector2f CursorPos = FSlateApplication::Get().GetCursorPos();
		const TArray<TSharedRef<SWindow>>& Windows = FSlateApplication::Get().GetTopLevelWindows();
		WidgetPath = FSlateApplication::Get().LocateWindowUnderMouse(CursorPos, Windows, true);
	}


	// We build this up, below.
	
	FAIAssistantSlateQueryContext SlateQueryContext;
	
	
	// For menu items, we want to generate the context based on the root widget that spawned the menu,
	// not on the actual menu item itself.
	const FWidgetPath ContextWidgetPath = FindContextWidgetPath(WidgetPath);

	// Is there an identifiable asset editor, mode, or window?
	const FText WindowName = FindEditorName(ContextWidgetPath, SlateQueryContext);

	// Is there an identifiable tab?
	// Look up the chain for an SDockingTabStack, then look down to find an SDockTab.
	const FText TabName = FindTabName(ContextWidgetPath, SlateQueryContext);

	// Is there text under the cursor??
	const FText TextUnderCursor = FindTextUnderCursor(WidgetPath, SlateQueryContext);

	// Is there an identifiable item?
	const FText ItemName = FindItemName(WidgetPath, SlateQueryContext);

	// Is there a current tool-tip?
	const FText ToolTipText = FindCurrentToolTipText();


	{
		static const FText QueryAdditionalInstructions = LOCTEXT("QueryInstructions",
			"If the object is clickable, like a button, then explain what happens if I click on it, including any unrecoverable or unexpected side effects.  If it is safe, don't bother mentioning it. If the object is something you select, like an asset or a blueprint node, describe what the object is or what it does.");

		if (!ItemName.IsEmpty() || !TabName.IsEmpty() || !WindowName.IsEmpty())
		{
			const FText NameToQuery = (!ItemName.IsEmpty()) ? ItemName : (!TabName.IsEmpty()) ? TabName : WindowName;

			static const FText QueryFormat = LOCTEXT("QueryFormat1",
				"I would like to know what {0} does in the Unreal Editor UI.");
			SlateQueryContext.GeneratedQuery = FText::Format(QueryFormat, NameToQuery);
			
			static const FText QueryInstructionsFormat = LOCTEXT("QueryInstructionsFormat1",
				"Provide a short, conversational answer that describes what the widget does. {0}");
			SlateQueryContext.GeneratedQueryInstructions =
				FText::Format(QueryInstructionsFormat, QueryAdditionalInstructions);
		}
		
		if (ItemName.IsEmpty())
		{
			if (!TextUnderCursor.IsEmpty())
			{
				static const FText QueryFormat = LOCTEXT("QueryFormat2",
					"What does \"{0}\" mean in the Unreal Editor UI?");
				SlateQueryContext.GeneratedQuery = FText::Format(QueryFormat, TextUnderCursor);
				
				static const FText QueryInstructionsFormat = LOCTEXT("QueryInstructionsFormat2",
					"Provide a short, conversational answer that describes what I should know about it. {0}");
				SlateQueryContext.GeneratedQueryInstructions =
					FText::Format(QueryInstructionsFormat, QueryAdditionalInstructions);
			}
		}

		if (SlateQueryContext.GeneratedQuery.IsEmpty())
		{
			UE_LOG(LogAIAssistant, Warning, TEXT("Could not generate query for widget."));
			
			return;
		}
	}


	{
		if (!TabName.IsEmpty() || !WindowName.IsEmpty())
		{
			const FText TabConnector = (!TabName.IsEmpty() && !WindowName.IsEmpty()) ? LOCTEXT("Query_TabConnector", " of") : FText();

			SlateQueryContext.GeneratedContextItems.Add(FText::Format(LOCTEXT("QueryFormat", "I am working in {0}{1}{2}."), TabName, TabConnector, WindowName));

			if (const FText ModeToolContext = GenerateModeToolContext(WidgetPath);
				!ModeToolContext.IsEmpty())
			{
				SlateQueryContext.GeneratedContextItems.Add(ModeToolContext);
			}
		}

		if (const FText DetailsViewContext = GenerateDetailsViewContext(WidgetPath, SlateQueryContext);
			!DetailsViewContext.IsEmpty())
		{
			SlateQueryContext.GeneratedContextItems.Add(DetailsViewContext);
		}

		if (!ToolTipText.IsEmpty())
		{
			SlateQueryContext.GeneratedContextItems.Add(FText::Format(LOCTEXT("QueryContextToolTipAddition", "The text of the current tooltip is: \"{0}\""), ToolTipText));
		}

		
		if (!SlateQueryContext.GeneratedContextItems.IsEmpty())
		{
			for (const FText& ContextItem : SlateQueryContext.GeneratedContextItems)
			{
				SlateQueryContext.GeneratedContext = FText::Format(LOCTEXT("LastGeneratedContentFormat", "{0} {1}"), SlateQueryContext.GeneratedContext, ContextItem);
			}
		}
	}

	// OPTIONAL - We're done using these members. We can clear them to reduce size for lambda capture below.
	
	SlateQueryContext.LastPickedWidget.Reset();
	SlateQueryContext.GeneratedContextItems.Empty();


	// Send widget query to AI Assistant.

	AIAssistantWebBrowserWidget->ExecuteWhenReady([SlateQueryContext]
		{
			UAIAssistantSubsystem::NewChatThread();

				
			const FString VisiblePromptString =
				CleanExtraWhiteSpaceFromString(SlateQueryContext.GeneratedQuery.ToString());

			const FString HiddenContextString = 
				CleanExtraWhiteSpaceFromString(SlateQueryContext.GeneratedQueryInstructions.ToString()) +
				FText(LOCTEXT("ContextPrefix", "(Context: ")).ToString() +
				CleanExtraWhiteSpaceFromString(SlateQueryContext.GeneratedContext.ToString()) +
				FText(LOCTEXT("ContextPostfix", ")")).ToString();
				
			UAIAssistantSubsystem::SendUserPrompt(VisiblePromptString, HiddenContextString);
		});
}


#undef LOCTEXT_NAMESPACE
