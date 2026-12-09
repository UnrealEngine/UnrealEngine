// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DoodleEditorToolboxCategories.h"
#include "Algo/AnyOf.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Framework/Commands/UICommandList.h"
#include "Misc/EnumerateRange.h"
#include "Textures/SlateIcon.h"
#include "ToolMenus.h"

namespace UE::Doodle
{

void FToolboxCategories::SetCategories(TArray<FCategory> InCategories)
{
	Categories = MoveTemp(InCategories);

	// UpdateLatestTools looks for the latest tool in the tool section's commands
	for (FCategory& Category : Categories)
	{
		for (const FSubMenu& SubMenu : Category.ToolSection.SubMenus)
		{
			Category.ToolSection.Commands.Append(SubMenu.Commands);
		}
	}
}

void FToolboxCategories::AddWidgetOverride(TSharedPtr<FUICommandInfo> InCommandInfo, TSharedRef<SWidget> InWidget)
{
	CommandWidgets.Add(InCommandInfo, InWidget);
}

void FToolboxCategories::Populate(UToolMenu* InToolMenu) const
{
	for (TConstEnumerateRef<FCategory> Category : EnumerateRange(Categories))
	{
		PopulateCategory(InToolMenu, *Category, Category.GetIndex());
	}
}

void FToolboxCategories::UpdateLatestTools(const TSharedRef<FUICommandList>& InCommandList)
{
	for (FCategory& Category : Categories)
	{
		for (TConstEnumerateRef<TSharedPtr<FUICommandInfo>> Command : EnumerateRange(Category.ToolSection.Commands))
		{
			if (Command->IsValid() && InCommandList->GetCheckState(Command->ToSharedRef()) == ECheckBoxState::Checked)
			{
				Category.CurrentToolIndex = Command.GetIndex();
			}
		}
	}
}

void FToolboxCategories::PopulateSection(UToolMenu* InToolMenu, const FSection& InSection) const
{
	if (!InToolMenu || InSection.Name.IsNone() || !InSection.Info.IsValid())
	{
		return;
	}

	FToolMenuSection& Section = InToolMenu->FindOrAddSection(InSection.Name, InSection.Info->GetLabel());
	for (const TSharedPtr<FUICommandInfo>& Command : InSection.Commands)
	{
		const bool bInSubMenu = Algo::AnyOf(InSection.SubMenus,
			[&Command](const FSubMenu& InSubMenu)
			{
				return InSubMenu.Commands.Contains(Command);
			});

		if (bInSubMenu)
		{
			continue;
		}

		if (const TSharedRef<SWidget>* OverrideWidget = CommandWidgets.Find(Command))
		{
			FToolMenuEntry& Entry = Section.AddEntry(FToolMenuEntry::InitWidget(Command->GetCommandName()
				, *OverrideWidget
				, Command->GetLabel()
				, /*bNoIndent*/false
				, /*bSearchable*/true
				, /*NoPadding*/false
				, Command->GetDescription()));

			Entry.Icon = Command->GetIcon();
		}
		else
		{
			Section.AddMenuEntry(Command);
		}
	}

	for (const FSubMenu& SubMenu : InSection.SubMenus)
	{
		if (!SubMenu.Info.IsValid())
		{
			continue;
		}

		Section.AddSubMenu(SubMenu.Info->GetCommandName()
			, SubMenu.Info->GetLabel()
			, SubMenu.Info->GetDescription()
			, FNewToolMenuDelegate::CreateLambda(
				[SubMenuCommands = SubMenu.Commands](UToolMenu* InSubMenu)
				{
					FToolMenuSection& SubMenuSection = InSubMenu->AddSection(NAME_None);
					for (const TSharedPtr<FUICommandInfo>& SubMenuCommand : SubMenuCommands)
					{
						SubMenuSection.AddMenuEntry(SubMenuCommand);
					}
				})
			, /*bInOpenSubMenuOnClick*/false
			, SubMenu.Info->GetIcon());
	}
}

void FToolboxCategories::PopulateCategory(UToolMenu* InToolMenu, const FCategory& InCategory, int32 InCategoryIndex) const
{
	if (!InToolMenu || InCategory.CategoryName.IsNone())
	{
		return;
	}

	FToolUIAction Action;

	Action.ExecuteAction = FToolMenuExecuteAction::CreateSPLambda(this,
		[this, InCategoryIndex](const FToolMenuContext& InContext)
		{
			if (const TSharedPtr<FUICommandInfo> Command = GetCurrentTool(InCategoryIndex))
			{
				if (const FUIAction* const Action = InContext.GetActionForCommand(Command))
				{
					Action->Execute();
				}
			}
		});

	Action.GetActionCheckState = FToolMenuGetActionCheckState::CreateSPLambda(this,
		[this, InCategoryIndex](const FToolMenuContext& InContext)->ECheckBoxState
		{
			if (const TSharedPtr<FUICommandInfo> Command = GetCurrentTool(InCategoryIndex))
			{
				if (const FUIAction* const Action = InContext.GetActionForCommand(Command))
				{
					return Action->GetCheckState();
				}
			}
			return ECheckBoxState::Unchecked;
		});

	FToolMenuEntry& Entry = InToolMenu->FindOrAddSection(InCategory.ParentSectionName)
		.AddEntry(FToolMenuEntry::InitComboButton(InCategory.CategoryName
		, FToolUIActionChoice(Action)
		, FNewToolMenuDelegate::CreateSPLambda(this,
			[this, InCategoryIndex](UToolMenu* InSubMenu)
			{
				const FCategory* const Category = GetCategory(InCategoryIndex);
				if (InSubMenu && Category)
				{
					PopulateSection(InSubMenu, Category->ToolSection);
					for (const FSection& Section : Category->OtherSections)
					{
						PopulateSection(InSubMenu, Section);
					}
				}
			})
		, TAttribute<FText>::CreateSP(this, &FToolboxCategories::GetCurrentToolLabel, InCategoryIndex)
		, TAttribute<FText>::CreateSP(this, &FToolboxCategories::GetCurrentToolDescription, InCategoryIndex)
		, TAttribute<FSlateIcon>::CreateSP(this, &FToolboxCategories::GetCurrentToolIcon, InCategoryIndex)
		, /*bSimpleComboBox*/false));

	Entry.UserInterfaceActionType = EUserInterfaceActionType::ToggleButton;
}

const FToolboxCategories::FCategory* FToolboxCategories::GetCategory(int32 InCategoryIndex) const
{
	if (Categories.IsValidIndex(InCategoryIndex))
	{
		return &Categories[InCategoryIndex];
	}
	return nullptr;
}

TSharedPtr<FUICommandInfo> FToolboxCategories::GetCurrentTool(int32 InCategoryIndex) const
{
	const FCategory* const Category = GetCategory(InCategoryIndex);
	if (Category && Category->ToolSection.Commands.IsValidIndex(Category->CurrentToolIndex))
	{
		return Category->ToolSection.Commands[Category->CurrentToolIndex];
	}
	return nullptr;
}

FText FToolboxCategories::GetCurrentToolLabel(int32 InCategoryIndex) const
{
	const TSharedPtr<FUICommandInfo> Command = GetCurrentTool(InCategoryIndex);
	return Command.IsValid() ? Command->GetLabel() : FText();
}

FText FToolboxCategories::GetCurrentToolDescription(int32 InCategoryIndex) const
{
	const TSharedPtr<FUICommandInfo> Command = GetCurrentTool(InCategoryIndex);
	return Command.IsValid() ? Command->GetDescription() : FText();
}

FSlateIcon FToolboxCategories::GetCurrentToolIcon(int32 InCategoryIndex) const
{
	const TSharedPtr<FUICommandInfo> Command = GetCurrentTool(InCategoryIndex);
	return Command.IsValid() ? Command->GetIcon() : FSlateIcon();
}

} // UE::Doodle
