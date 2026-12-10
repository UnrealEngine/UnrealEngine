// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SceneGraphEditorUIUtil.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class SSearchBox;
class SWindow;

typedef TSharedPtr<UE::SceneGraphEditorUIUtil::FLevelPrefabEntry> FLevelPrefabEntryPtr;

/**
 * Modal dialog for picking the parent of a new level prefab: level_entity itself, or another level prefab.
 * This is an internal only feature guarded behind a cvar
 */
class SLevelPrefabParentPickerDialog : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SLevelPrefabParentPickerDialog) {}
		SLATE_ARGUMENT(TSharedPtr<SWindow>, ParentWindow)
		/** Destination package path the new prefab will be created under, used to gate the list by asset access */
		SLATE_ARGUMENT(FString, DestinationPath)
		SLATE_ARGUMENT(TArray<FLevelPrefabEntryPtr>, LevelPrefabs)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/**
	 * Lists the level prefabs a new prefab in InDestinationPath may derive from.
	 */
	static TArray<FLevelPrefabEntryPtr> GatherParentCandidates(const FString& InDestinationPath);

	/**
	 * Shows the dialog over InLevelPrefabs. Returns false when cancelled.
	 *
	 * @param OutChosenClass The chosen level prefab's class, or null for a prefab derived from level_entity itself.
	 */
	static bool PickParent(const FString& InDestinationPath, TArray<FLevelPrefabEntryPtr> InLevelPrefabs, UClass*& OutChosenClass);

private:
	FReply OnCreatePlainClicked();
	FReply OnCancelClicked();
	FReply OnConfirmClicked();
	EVisibility GetSelectButtonVisibility() const;

	void OnSearchTextChanged(const FText& InSearchText);
	void ApplySearchFilter();

	TSharedRef<ITableRow> GenerateRow(FLevelPrefabEntryPtr Entry, const TSharedRef<STableViewBase>& OwnerTable);
	void OnSelectionChanged(FLevelPrefabEntryPtr Entry, ESelectInfo::Type SelectInfo);
	void OnDoubleClick(FLevelPrefabEntryPtr Entry);

	/** Loads Entry's class and closes the dialog, or leaves it open with a notification when a prefab can't derive from it. */
	void ConfirmEntry(const FLevelPrefabEntryPtr& Entry);
	void CloseWindow();

private:
	TWeakPtr<SWindow> WeakParentWindow;

	FString DestinationPath;

	TArray<FLevelPrefabEntryPtr> AllEntries;
	TArray<FLevelPrefabEntryPtr> FilteredEntries;
	FLevelPrefabEntryPtr SelectedEntry;

	UClass* ChosenClass = nullptr;
	bool bPressedOk = false;

	TSharedPtr<SListView<FLevelPrefabEntryPtr>> ListView;
	TSharedPtr<SSearchBox> SearchBox;
	FString CurrentSearchString;
};
