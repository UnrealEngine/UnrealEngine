// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class FUICommandInfo;
class FUICommandList;
class FText;
class SWidget;
class UToolMenu;
struct FSlateIcon;

namespace UE::Doodle
{

/** Tool categories shown in the toolbox as combo buttons remembering the latest used tool */
class FToolboxCategories : public TSharedFromThis<FToolboxCategories>
{
public:
	/** Menu entry that opens a sub menu of commands */
	struct FSubMenu
	{
		/** Command info that gives the entry its name, label, description and icon */
		TSharedPtr<FUICommandInfo> Info;
		/** Commands listed in the sub menu */
		TArray<TSharedPtr<FUICommandInfo>> Commands;
	};

	struct FSection
	{
		/** Section name to extend */
		FName Name;
		/** Section command info for UI purposes only */
		TSharedPtr<FUICommandInfo> Info;
		/** The commands available in this section */
		TArray<TSharedPtr<FUICommandInfo>> Commands;
		/** Sub menus shown after the commands */
		TArray<FSubMenu> SubMenus;
	};

	struct FCategory
	{
		/** Name of the parent section */
		FName ParentSectionName;
		/** Name of the category to add as a combo button */
		FName CategoryName;
		/** Menu section for the tools */
		FSection ToolSection;
		/** Other sections to add below tool section */
		TArray<FSection> OtherSections;
		/** Index of the latest used tool. The index counts the tool section's commands, then the commands of its sub menus. */
		int32 CurrentToolIndex = 0;
	};

	/** Sets the categories */
	void SetCategories(TArray<FCategory> InCategories);

	/** Widget to use when adding the command to the toolbox */
	void AddWidgetOverride(TSharedPtr<FUICommandInfo> InCommandInfo, TSharedRef<SWidget> InWidget);

	/** Adds a combo button for each category */
	void Populate(UToolMenu* InToolMenu) const;

	/** Points each category at its checked tool in the given command list */
	void UpdateLatestTools(const TSharedRef<FUICommandList>& InCommandList);

private:
	void PopulateSection(UToolMenu* InToolMenu, const FSection& InSection) const;

	void PopulateCategory(UToolMenu* InToolMenu, const FCategory& InCategory, int32 InCategoryIndex) const;

	/** Returns the category at the given index */
	const FCategory* GetCategory(int32 InCategoryIndex) const;

	/** Returns the current tool for the given category */
	TSharedPtr<FUICommandInfo> GetCurrentTool(int32 InCategoryIndex) const;

	/** Returns the current tool's label for the given category */
	FText GetCurrentToolLabel(int32 InCategoryIndex) const;

	/** Returns the current tool's description for the given category */
	FText GetCurrentToolDescription(int32 InCategoryIndex) const;

	/** Returns the current tool's icon for the given category */
	FSlateIcon GetCurrentToolIcon(int32 InCategoryIndex) const;

	/** All the tool categories available */
	TArray<FCategory> Categories;

	/** Widget overrides for commands */
	TMap<TSharedPtr<FUICommandInfo>, TSharedRef<SWidget>> CommandWidgets;
};

} // UE::Doodle
