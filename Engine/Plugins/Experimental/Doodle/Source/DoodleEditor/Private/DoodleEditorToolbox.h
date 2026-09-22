// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class FUICommandInfo;
class FUICommandList;
class SWidget;
class UToolMenu;
struct FSlateIcon;

namespace UE::Doodle
{

class SEditorCanvas;
struct FDoodleScene;

/** Toolbar menu for the editor toolbox */
class FEditorToolbox : public TSharedFromThis<FEditorToolbox>
{
public:
	/** Called at initialization time to set up the categories */
	void Initialize(TSharedRef<SEditorCanvas> InOwner);

	TSharedPtr<SEditorCanvas> GetEditorCanvas() const
	{
		return OwnerWeak.Pin();
	}

	/** Sets the color bar widget to use */
	void SetColorBar(TSharedRef<SWidget> InColorBar);

	/** Widget to use when adding the command to the toolbox */
	void AddWidgetOverride(TSharedPtr<FUICommandInfo> InCommandInfo, TSharedRef<SWidget> InWidget);

	/** Generates the toolbox widget */
	TSharedRef<SWidget> GenerateWidget(const TSharedRef<FUICommandList>& InCommandList) const;

	/** Called when the tool has changed */
	void UpdateToolboxLatestTools(const TSharedRef<FUICommandList>& InCommandList);

private:
	/** Populates the entries of the toolbox */
	void PopulateToolbox(UToolMenu* InToolMenu) const;

	struct FCategorySection
	{
		/** Section name to extend */
		FName Name;
		/** Section command info for UI purposes only */
		TSharedPtr<FUICommandInfo> Info;
		/** The commands available in this section */
		TArray<TSharedPtr<FUICommandInfo>> Commands;
	};
	void PopulateSection(UToolMenu* InToolMenu, const FCategorySection& InSection) const;

	struct FCategory
	{
		/** Name of the parent section */
		FName ParentSectionName;
		/** Name of the category to add as a combo button */
		FName CategoryName;
		/** Menu section for the tools */
		FCategorySection ToolSection;
		/** Other sections to add below tool section */
		TArray<FCategorySection> OtherSections;
		/** Index to the latest used tool */
		int32 CurrentToolIndex = 0;
	};
	void PopulateCategory(UToolMenu* InToolMenu, const FCategory& InCategory, int32 InCategoryIndex) const;

	/** Maps the share target command info, if any, to the command list of the toolbox context */
	void MapShareTargetActions(UToolMenu* InToolMenu) const;

	/** Populates the share target entries in the menu */
	void PopulateShareTargets(UToolMenu* InToolMenu) const;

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

	/** Canvas widget owning the toolbox instance */
	TWeakPtr<SEditorCanvas> OwnerWeak;

	/** All the tool categories available */
	TArray<FCategory> Categories;

	/** Widget for the color bar */
	TSharedPtr<SWidget> ColorBar;

	/** Widget overrides for commands */
	TMap<TSharedPtr<FUICommandInfo>, TSharedRef<SWidget>> CommandWidgets;
};

} // UE::Doodle
