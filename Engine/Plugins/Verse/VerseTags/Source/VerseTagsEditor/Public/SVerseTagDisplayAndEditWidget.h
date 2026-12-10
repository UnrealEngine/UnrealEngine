// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
 
#pragma once
 
#include "Containers/Array.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

struct FAssetReferenceFilterContext;
struct FVerseTagTypeInfo;
struct FVerseTagNode;
class ITableRow;
class SComboButton;
class SWidget;
namespace verse
{
	class tag_component;
}
 
namespace UE::VerseTagsEditorUIUtil
{
	class IVerseTagHolder;
	class SVerseTagEditWidget;
	class SVerseTagDisplayAndEditWidget;
}

template <>
struct TWidgetTypeTraits<UE::VerseTagsEditorUIUtil::SVerseTagDisplayAndEditWidget>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

namespace UE::VerseTagsEditorUIUtil
{
	class SVerseTagDisplayAndEditWidget : public SCompoundWidget
	{
	public:
		DECLARE_DELEGATE_OneParam(FInitializeAssetReferenceFilterContext, FAssetReferenceFilterContext&)

		SLATE_BEGIN_ARGS(SVerseTagDisplayAndEditWidget)
			: _ReadOnly(false)
			{
			}
			SLATE_ARGUMENT(bool, ReadOnly) // Flag to set if the list is read only
			// Called to filter available tags when editing
			SLATE_EVENT(FInitializeAssetReferenceFilterContext, InitializeAssetReferenceFilterContext) 
		SLATE_END_ARGS()

		/** Construct the actual widget */
		VERSETAGSEDITOR_API void Construct(const FArguments& ArgsIn, const TArray<TSharedPtr<IVerseTagHolder>>& TagHolders);
		
		/** Callback to be invoked when external tag system has regenerated root tags for any reason e.g. script recompile*/
		VERSETAGSEDITOR_API void OnNewRootTagsSet(const TArray<TSharedRef<FVerseTagNode>>& RootTags);

		/** Updates the list of selected tags. Can be called from a property handle OnPropertyValueChanged. */
		void RefreshTagList();
	private:
		/** On Generate Row Delegate */
		TSharedRef<ITableRow> MakeListViewWidget(TSharedRef<FVerseTagTypeInfo> Item, const TSharedRef<STableViewBase>& OwnerTable);

		ECheckBoxState GetShowFullTagHierarchyCheckboxState() const;

		/** Returns the visibility of the "clear all" button (collapsed when there are no tags) */
		EVisibility GetClearAllVisibility() const;

		/** Returns the visibility of the tags list box (collapsed when there are no tags) */
		EVisibility GetTagsListVisibility() const;

		/** Callback function to create content for the combo button. */
		TSharedRef<SWidget> GetListContent();

		/** Returns the selected tags list widget*/
		TSharedRef<SWidget> ActiveTags();

		void OnTagListMenuOpenStateChanged(bool bIsOpened);

		void OnShowFullTagHierarchyCheckboxChanged(ECheckBoxState NewState);

		FReply OnRemoveTagClicked(FVerseTagTypeInfo Tag);

		/** Called when the clear all button is clicked; Clears all selected tags in the container*/
		FReply OnClearAllButtonClicked();

	private:
		TArray<TSharedPtr<IVerseTagHolder>> TagHolders;

		/** List of tags selected in the tag containers */
		TArray<TSharedRef<FVerseTagTypeInfo> > TagList;

		/** The TagList, kept as a member so we can update it later */
		TSharedPtr<SListView<TSharedRef<FVerseTagTypeInfo>>> TagListView;

		TSharedPtr<SComboButton> EditButton;

		TWeakPtr<SVerseTagEditWidget> LastTagWidget;

		bool bShowFullTagHierarchy = false;

		bool bReadOnly;

		/** Called to filter tags in GetRootTags */
		FInitializeAssetReferenceFilterContext InitializeAssetReferenceFilterContext;
	};
}//end namespace UE::VerseTagsEditorUIUtil