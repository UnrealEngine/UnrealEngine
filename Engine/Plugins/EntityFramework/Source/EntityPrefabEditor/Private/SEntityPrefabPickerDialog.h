// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STreeView.h"

struct FEntityPrefabTreeItem;
class FVerseClassComboEntry;
class SSearchBox;

typedef TSharedPtr<FVerseClassComboEntry> FVerseClassComboEntryPtr;

typedef TSharedPtr<FEntityPrefabTreeItem> FEntityPrefabTreeItemPtr;

class SEntityPrefabPickerDialog;

namespace UE::EntityPrefabEditor::Private
{
	/**
	 * Whether a prefab in DestinationPath can derive from Class, telling the user why not. An entry still on disk when a picker's list was
	 * built was only checked by the asset reference rules, so the loaded class is checked again here.
	 */
	bool CanCreatePrefabOf(const FString& DestinationPath, const UClass* Class);
}

template <>
struct TWidgetTypeTraits<SEntityPrefabPickerDialog>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

/**
 * Modal dialog for picking an entity or prefab class when creating a new Entity Prefab asset.
 */
class SEntityPrefabPickerDialog : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SEntityPrefabPickerDialog) {}
		SLATE_ARGUMENT(TSharedPtr<SWindow>, ParentWindow)
		/** Destination package path the new prefab will be created under, used to gate the class list by asset access */
		SLATE_ARGUMENT(FString, DestinationPath)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	static bool PickEntityOrPrefab(const FString& InDestinationPath, UClass*& OutChosenClass, bool& bOutCreateEmpty);

private:
	FReply OnCreateEmptyPrefabClicked();
	FReply OnCancelClicked();
	FReply OnConfirmClicked();
	EVisibility GetSelectButtonVisibility() const;

	/** Builds the tree structure from the registry. */
	void RebuildClassTree();

	/** Filters tree children based on search text. */
	void OnSearchTextChanged(const FText& InSearchText);
	void ApplySearchFilter();

	/** STreeView delegates */
	TSharedRef<ITableRow> GenerateTreeRow(FEntityPrefabTreeItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable);
	void GetTreeChildren(FEntityPrefabTreeItemPtr Item, TArray<FEntityPrefabTreeItemPtr>& OutChildren);
	void OnTreeSelectionChanged(FEntityPrefabTreeItemPtr Item, ESelectInfo::Type SelectInfo);
	void OnTreeDoubleClick(FEntityPrefabTreeItemPtr Item);

private:
	TWeakPtr<SWindow> WeakParentWindow;

	FString DestinationPath;

	FVerseClassComboEntryPtr SelectedEntry;
	UClass* ChosenClass = nullptr;
	bool bCreateEmpty = false;
	bool bPressedOk = false;

	/** Root tree items: "Entity" and "Prefab" categories. */
	TArray<FEntityPrefabTreeItemPtr> RootItems;
	FEntityPrefabTreeItemPtr EntityCategory;
	FEntityPrefabTreeItemPtr PrefabCategory;

	TSharedPtr<STreeView<FEntityPrefabTreeItemPtr>> TreeView;
	TSharedPtr<SSearchBox> SearchBox;
	FString CurrentSearchString;

};
