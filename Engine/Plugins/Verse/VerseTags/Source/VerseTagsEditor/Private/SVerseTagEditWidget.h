// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STreeView.h"

struct FAssetReferenceFilterContext;
struct FVerseTagNode;
class ITableRow; 
class SBorder;
class SSearchBox;
class STableViewBase;

namespace UE::VerseTagsEditorUIUtil
{
	class SVerseTagEditWidget;
}

template <>
struct TWidgetTypeTraits<UE::VerseTagsEditorUIUtil::SVerseTagEditWidget>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

namespace UE::VerseTagsEditorUIUtil
{
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	extern bool GVerseTagWidgetShowEpicInternalTags;
#else
	constexpr bool GVerseTagWidgetShowEpicInternalTags = false;
#endif

	class IVerseTagHolder;

	class SVerseTagEditWidget : public SCompoundWidget
	{
	public:
		DECLARE_DELEGATE(FOnTagChanged)
		DECLARE_DELEGATE_OneParam(FInitializeAssetReferenceFilterContext, FAssetReferenceFilterContext&)

		SLATE_BEGIN_ARGS(SVerseTagEditWidget)
			: _ReadOnly(false)
			, _MultiSelect(true)
			, _MaxHeight(260.0f)
		{}
			SLATE_ARGUMENT(bool, ReadOnly) // Flag to set if the list is read only
			SLATE_ARGUMENT(bool, MultiSelect) // If we can select multiple entries
			SLATE_EVENT(FOnTagChanged, OnTagChanged) // Called when a tag status changes
			SLATE_EVENT(FInitializeAssetReferenceFilterContext, InitializeAssetReferenceFilterContext) // Called to filter tags in GetRootTags
			SLATE_ARGUMENT(float, MaxHeight)	// caps the height of the tag tree
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TArray<TSharedPtr<IVerseTagHolder>>& TagHolders);

		/** Callback to be invoked when external tag system has regenerated root tags for any reason e.g. script recompile*/
		void OnNewRootTagsSet(const TArray<TSharedRef<FVerseTagNode>>& RootTags);

		TSharedPtr<SWidget> GetWidgetToFocusOnOpen();

	private:
		/** Ensures that this widget will always account for the MaxHeight if it's specified */
		virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;

		/** Updates the tag list when the filter text changes */
		void OnFilterTextChanged(const FText& InFilterText);

		/** Returns true if this TagNode has any children that match the current filter */
		bool FilterChildrenCheck(TSharedRef<FVerseTagNode> InItem);

		/** Refreshes the tags that should be displayed by the widget */
		void RefreshTags();

		/* Filters the tree view based on the current filter text. */
		void FilterTagTree();

		/* Generates Root tags */
		void GetRootTags(TArray<TSharedRef<FVerseTagNode>>& OutItems) const;

		/** Helper function to determine the visibility of the Clear Selection button */
		EVisibility DetermineClearSelectionVisibility() const;

		/** Find and remove tags which are no longer valid */
		void VerifyAssetTagValidity();

		/** Generate a row widget for the specified item node and table */
		TSharedRef<ITableRow> OnGenerateRow(TSharedRef<FVerseTagNode> InItem, const TSharedRef<STableViewBase>& OwnerTable);

		/** Get children nodes of the specified node*/
		void OnGetChildren(TSharedRef<FVerseTagNode> InItem, TArray<TSharedRef<FVerseTagNode>>& OutChildren);

		static void SortNodes(TArray<TSharedRef<FVerseTagNode>>& Nodes);

		/** Called via delegate when the status of a check box in a row changes */
		void OnTagCheckStatusChanged(ECheckBoxState NewCheckState, TSharedRef<FVerseTagNode> NodeChanged);

		/** Called via delegate to determine the checkbox state of the specified node */
		ECheckBoxState IsTagChecked(TSharedRef<FVerseTagNode> Node) const;

		/** Called via delegate to determine the checkbox enabled state of the specified node */
		bool IsTagEnabled(TSharedRef<FVerseTagNode> Node) const;

		/** Helper function called when the specified node is checked */
		void OnTagChecked(TSharedRef<FVerseTagNode> NodeChecked);

		/** Helper function called when the specified node is unchecked */
		void OnTagUnchecked(TSharedRef<FVerseTagNode> NodeUnchecked);

		/** Recursive function to uncheck all child tags */
		void UncheckChildren(TSharedRef<FVerseTagNode> NodeUnchecked, IVerseTagHolder& TagHolder);

		/** Called when the user clicks the "Clear All" button; Clears all tags */
		FReply OnClearAllClicked();

		/** Called when the user clicks the "Expand All" button; Expands the entire tag tree */
		FReply OnExpandAllClicked();

		/** Called when the user clicks the "Collapse All" button; Collapses the entire tag tree */
		FReply OnCollapseAllClicked();

		/** Helper function to set the expansion state of the tree widget */
		void SetTagTreeItemExpansion(bool bExpand);

		/** Helper function to set the expansion state of a specific node */
		void SetTagNodeItemExpansion(TSharedRef<FVerseTagNode> Node, bool bExpand);

		/** Recursive function to go through all tags in the tree and set the expansion to default*/
		void SetDefaultTagNodeItemExpansion(TSharedRef<FVerseTagNode> Node);

		/** Returns true if the user can select tags from the widget */
		bool CanSelectTags() const;

	private:
		TArray<TSharedPtr<IVerseTagHolder>> TagHolders;

		/* Filter string used during search box */
		FString FilterString;

		/* Flag to set if the list is read only*/
		bool bReadOnly;

		/* Flag to set if we can select multiple items from the list*/
		bool bMultiSelect;

		/** The maximum height of the tag tree. If 0, the height is unbound. */
		float MaxHeight;

		/* Array of tags to be displayed in the TreeView*/
		TArray<TSharedRef<FVerseTagNode>> TagItems;

		/* Array of tags to be displayed in the TreeView*/
		TArray<TSharedRef<FVerseTagNode>> FilteredTagItems;

		/** Container widget holding the tag tree */
		TSharedPtr<SBorder> TagTreeContainerWidget;

		/** Tree widget showing the tag library */
		TSharedPtr<STreeView<TSharedRef<FVerseTagNode>>> TagTreeWidget;

		/** Allows for the user to find a specific tag in the tree */
		TSharedPtr<SSearchBox> SearchTagBox;

		/** Called when the Tag list changes*/
		FOnTagChanged OnTagChanged;

		/** Called to filter tags in GetRootTags */
		FInitializeAssetReferenceFilterContext InitializeAssetReferenceFilterContext;
	};
}
