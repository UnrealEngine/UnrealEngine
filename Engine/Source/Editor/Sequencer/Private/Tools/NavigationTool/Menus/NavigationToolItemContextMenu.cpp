// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationToolItemContextMenu.h"
#include "Framework/Commands/GenericCommands.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "Tools/NavigationTool/Menus/NavigationToolItemMenuContext.h"
#include "Tools/NavigationTool/NavigationTool.h"
#include "Tools/NavigationTool/NavigationToolCommands.h"
#include "Tools/NavigationTool/NavigationToolView.h"

#define LOCTEXT_NAMESPACE "NavigationToolItemContextMenu"

namespace UE::Sequencer::NavigationTool
{

FName FNavigationToolItemContextMenu::GetMenuName()
{
	static const FName MenuName(TEXT("Sequencer.NavigationTool.ItemContextMenu"));
	return MenuName;
}

TSharedRef<SWidget> FNavigationToolItemContextMenu::CreateMenu(const TSharedRef<FNavigationToolView>& InToolView, const TArray<FNavigationToolItemPtr>& InItemList)
{
	UToolMenus* const ToolMenus = UToolMenus::Get();

	const FName MenuName = GetMenuName();

	if (!ToolMenus->IsMenuRegistered(MenuName))
	{
		UToolMenu* const ContextMenu = ToolMenus->RegisterMenu(MenuName, NAME_None, EMultiBoxType::Menu);
		ContextMenu->AddDynamicSection(TEXT("Main"), FNewToolMenuDelegate::CreateStatic(&FNavigationToolItemContextMenu::PopulateMenu));
	}

	UNavigationToolItemMenuContext* const ContextObject = NewObject<UNavigationToolItemMenuContext>();
	ContextObject->Init(InToolView->GetOwnerTool(), InItemList);

	FToolMenuContext Context(InToolView->GetViewCommandList(), nullptr, ContextObject);
	return ToolMenus->GenerateWidget(MenuName, Context);
}

void FNavigationToolItemContextMenu::PopulateMenu(UToolMenu* const InMenu)
{
	if (!InMenu)
	{
		return;
	}

	UToolMenu& MenuRef = *InMenu;

	UNavigationToolItemMenuContext* const ItemsContext = MenuRef.FindContext<UNavigationToolItemMenuContext>();
	if (!IsValid(ItemsContext))
	{
		return;
	}

	CreateToolSection(MenuRef);
	CreateGenericSection(MenuRef);

	/*FToolMenuSection* ContextActionsSection = MenuRef.FindSection(TEXT("ContextActions"));
	if (!ContextActionsSection)
	{
		ContextActionsSection = &MenuRef.AddSection(TEXT("ContextActions")
			, LOCTEXT("ContextActions", "Context Actions")
			, FToolMenuInsert(NAME_None, EToolMenuInsertType::First));
	}*/

	// Note: Since the Navigation Tool Command List is linked to the Command List (see INavigationTool::SetBaseCommandList),
	// we do NOT need to add the entry with a different Command List
	/*ContextActionsSection->AddMenuEntry(
		ToolCommands.OpenAdvancedRenamerTool_SelectedActors,
		TAttribute<FText>(),
		TAttribute<FText>(),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("GenericCommands.Rename")));

	ContextActionsSection->AddMenuEntry(
		ToolCommands.OpenAdvancedRenamerTool_SharedClassActors,
		TAttribute<FText>(),
		TAttribute<FText>(),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("GenericCommands.Rename")));*/
}

void FNavigationToolItemContextMenu::CreateGenericSection(UToolMenu& InMenu)
{
	const FGenericCommands& GenericCommands = FGenericCommands::Get();

	FToolMenuSection& GenericSection = InMenu.FindOrAddSection(TEXT("GenericActions"), LOCTEXT("GenericActionsHeader", "Generic Actions"));

	//GenericSection.AddMenuEntry(GenericCommands.Cut);
	//GenericSection.AddMenuEntry(GenericCommands.Copy);
	//GenericSection.AddMenuEntry(GenericCommands.Paste);
	//GenericSection.AddMenuEntry(GenericCommands.Duplicate);
	GenericSection.AddMenuEntry(GenericCommands.Delete);
	GenericSection.AddMenuEntry(GenericCommands.Rename);
}

void FNavigationToolItemContextMenu::CreateToolSection(UToolMenu& InMenu)
{
	const FNavigationToolCommands& ToolCommands = FNavigationToolCommands::Get();

	FToolMenuSection& ToolSection = InMenu.FindOrAddSection(TEXT("ToolActions"), LOCTEXT("ToolActionsHeader", "Navigation Tool Actions"));

	ToolSection.AddMenuEntry(ToolCommands.ExpandAll);
	ToolSection.AddMenuEntry(ToolCommands.CollapseAll);
	ToolSection.AddMenuEntry(ToolCommands.SelectAllChildren);
	ToolSection.AddMenuEntry(ToolCommands.SelectImmediateChildren);
	ToolSection.AddMenuEntry(ToolCommands.FocusSingleSelection);
}

}

#undef LOCTEXT_NAMESPACE
