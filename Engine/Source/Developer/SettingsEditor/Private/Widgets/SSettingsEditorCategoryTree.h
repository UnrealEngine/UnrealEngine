// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Ticker.h"
#include "SSettingsEditorCategoryItem.h"
#include "Widgets/SCompoundWidget.h"

class ISettingsContainer;
class ISettingsCategory;
class ISettingsSection;
class ITableRow;
class STableViewBase;
namespace ESelectInfo { enum Type : int; }
template <typename ItemType> class STreeView;

/**
 * Tree view that displays all the editor settings categories
 */
class SSettingsEditorCategoryTree : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_OneParam(FOnSelectionChanged, TSharedPtr<ISettingsSection> /** Section */)
	DECLARE_DELEGATE_OneParam(FOnCategorySelectionChanged, TSharedPtr<ISettingsCategory> /** Category */)

	SLATE_BEGIN_ARGS(SSettingsEditorCategoryTree)
	{}
		/** Delegate for when a section or "All Settings" is selected */
		SLATE_EVENT(FOnSelectionChanged, OnSelectionChanged)
		/** Delegate for when a category header is selected */
		SLATE_EVENT(FOnCategorySelectionChanged, OnCategorySelectionChanged)
		/** Initial selection */
		SLATE_ARGUMENT(TSharedPtr<ISettingsSection>, InitialSelection)
		/** Category whose header row is initially selected, used when InitialSelection is null */
		SLATE_ARGUMENT(TSharedPtr<ISettingsCategory>, InitialSelectedCategory)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedPtr<ISettingsContainer>& InSettingsContainer);
	virtual ~SSettingsEditorCategoryTree() override;
	
	void SetSelection(TSharedPtr<ISettingsSection> InSection);
	TSharedPtr<ISettingsSection> GetSelectedSection() const;

	/** Selects the header row of InCategory, or "All Settings" if the tree has no such row */
	void SetSelectedCategory(TSharedPtr<ISettingsCategory> InCategory);
	/** Returns the category whose header row is selected, or nullptr when a section or "All Settings" is selected */
	TSharedPtr<ISettingsCategory> GetSelectedCategory() const;

	void ForEachSection(TFunctionRef<bool(const TSharedPtr<ISettingsSection>&)> InFunctor);

private:
	TSharedRef<ITableRow> OnTreeGenerateRow(TSharedPtr<UE::SettingsEditor::Private::FTreeItem> InItem, const TSharedRef<STableViewBase>& InOwnerTable);
	void OnTreeGetChildren(TSharedPtr<UE::SettingsEditor::Private::FTreeItem> InItem, TArray<TSharedPtr<UE::SettingsEditor::Private::FTreeItem>>& OutChildren);
	void OnTreeSelectionChanged(TSharedPtr<UE::SettingsEditor::Private::FTreeItem> InItem, ESelectInfo::Type InSelectInfo);
	void UpdateTreeItemsSource();

	/** Callback for when the user's culture has changed. */
	void OnCultureChanged();

	/** Callback for the modification of categories in the settings container. */
	void OnCategoryModified(const FName& InCategory);
	
	void RefreshTreeItems();
	
	void SetSelectionInternal(TSharedPtr<ISettingsSection> InSection);

	TSharedPtr<STreeView<TSharedPtr<UE::SettingsEditor::Private::FTreeItem>>> TreeView;
	TArray<TSharedPtr<UE::SettingsEditor::Private::FTreeItem>> TreeItemsSource;
	TSharedPtr<ISettingsContainer> SettingsContainer;
	FOnSelectionChanged OnSelectionChanged;
	FOnCategorySelectionChanged OnCategorySelectionChanged;
	FTSTicker::FDelegateHandle CategoryUpdateDelegate;
};

