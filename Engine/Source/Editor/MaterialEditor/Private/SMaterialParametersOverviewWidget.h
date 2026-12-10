// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DetailColumnSizeData.h"
#include "Engine/EngineTypes.h"
#include "Framework/Views/TreeFilterHandler.h"
#include "IDetailTreeNode.h"
#include "MaterialEditorDelegates.h"
#include "Misc/TextFilter.h"
#include "MaterialPropertyHelpers.h"
#include "Materials/Material.h"
#include "PropertyCustomizationHelpers.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STreeView.h"

class IPropertyHandle;
class SMaterialParametersOverviewTree;
class SSearchBox;
class UMaterialEditorPreviewParameters;

// ********* SMaterialParametersOverviewTreeItem *******
class SMaterialParametersOverviewTreeItem : public STableRow< TSharedPtr<FSortedParamData> >
{
public:

	SLATE_BEGIN_ARGS(SMaterialParametersOverviewTreeItem)
		: _StackParameterData(nullptr),
		_MaterialEditorInstance(nullptr)
	{}

	/** The item content. */
	SLATE_ARGUMENT(TSharedPtr<FSortedParamData>, StackParameterData)
	SLATE_ARGUMENT(UMaterialEditorPreviewParameters*, MaterialEditorInstance)
	SLATE_ARGUMENT(TSharedPtr<SMaterialParametersOverviewTree>, InTree)
	SLATE_END_ARGS()

	void RefreshOnRowChange(const FAssetData& AssetData, TSharedPtr<SMaterialParametersOverviewTree> InTree);

	/**
	* Construct the widget
	*
	* @param InArgs   A declaration from which to construct the widget
	*/
	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView);

private:
	const FSlateBrush* GetBorderImage() const;

	FSlateColor GetOuterBackgroundColor(TSharedPtr<FSortedParamData> InParamData) const;
private:

	/** The node info to build the tree view row from. */
	TSharedPtr<FSortedParamData> StackParameterData;

	/** The tree that contains this item */
	TWeakPtr<SMaterialParametersOverviewTree> Tree;

	/** The set of material parameters this is associated with */
	UMaterialEditorPreviewParameters* MaterialEditorInstance;
};

// ********* SMaterialParametersOverviewPanel *******
class SMaterialParametersOverviewPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMaterialParametersOverviewPanel)
		: _InMaterialEditorInstance(nullptr)
		, _InGenerator()
	{}

	SLATE_ARGUMENT(UMaterialEditorPreviewParameters*, InMaterialEditorInstance)
	SLATE_ARGUMENT(TSharedPtr<class IPropertyRowGenerator>, InGenerator)
	SLATE_EVENT(FSelectMaterialNode, SelectMaterialNode)
	SLATE_ATTRIBUTE(bool, InIsEditable)
	SLATE_END_ARGS()
	void Refresh();
	void Construct(const FArguments& InArgs);
	void UpdateEditorInstance(UMaterialEditorPreviewParameters* InMaterialEditorInstance);
	TSharedPtr<class IPropertyRowGenerator> GetGenerator();

	bool IsEditable() const { return IsEditableAttribute.Get(true); }

private:
	const FSlateBrush* GetBackgroundImage() const;

	int32 GetPanelIndex() const;

	void OnFilterTextChanged(FText const& InFilterText);

	/** Shown in place of the tree when a search is active but matched nothing */
	EVisibility GetNoSearchResultsVisibility() const;

private:
	/** The set of material parameters this is associated with */
	class UMaterialEditorPreviewParameters* MaterialEditorInstance;

	/** The tree contained in this item */
	TSharedPtr<class SMaterialParametersOverviewTree> NestedTree;

	TSharedPtr<class SScrollBar> ExternalScrollbar;
	TWeakPtr<class IPropertyRowGenerator> Generator;

	/** True unless the hosting editor is read-only */
	TAttribute<bool> IsEditableAttribute;

	/** Filters the parameter list. Built once and re-slotted by Refresh() so typed text and focus survive a rebuild. */
	TSharedPtr<SSearchBox> SearchBox;
};

// ********* SMaterialParametersOverviewTree *******
class SMaterialParametersOverviewTree : public STreeView<TSharedPtr<FSortedParamData>>
{
	friend class SMaterialParametersOverviewTreeItem;

public:

	SLATE_BEGIN_ARGS(SMaterialParametersOverviewTree)
		: _InMaterialEditorInstance(nullptr)
		, _InOwner(nullptr)
		, _InScrollbar()
	{}

	SLATE_ARGUMENT(UMaterialEditorPreviewParameters*, InMaterialEditorInstance)
	SLATE_ARGUMENT(TSharedPtr<SMaterialParametersOverviewPanel>, InOwner)
	SLATE_ARGUMENT(TSharedPtr<SScrollBar>, InScrollbar)
	SLATE_EVENT(FSelectMaterialNode, SelectMaterialNode)
	SLATE_ATTRIBUTE(bool, InIsEditable)
	SLATE_END_ARGS()

	/** Constructs this widget with InArgs */
	void Construct(const FArguments& InArgs);
	TSharedRef< ITableRow > OnGenerateRowMaterialLayersFunctionsTreeView(TSharedPtr<FSortedParamData> Item, const TSharedRef< STableViewBase >& OwnerTable);
	void OnGetChildrenMaterialLayersFunctionsTreeView(TSharedPtr<FSortedParamData> InParent, TArray< TSharedPtr<FSortedParamData> >& OutChildren);
	void OnExpansionChanged(TSharedPtr<FSortedParamData> Item, bool bIsExpanded);
	void SetParentsExpansionState();

	TSharedPtr<class FAssetThumbnailPool> GetTreeThumbnailPool();

	/** Object that stores all of the possible parameters we can edit */
	UMaterialEditorPreviewParameters* MaterialEditorInstance;

	/** Builds the custom parameter groups category */
	void CreateGroupsWidget();

	TWeakPtr<SMaterialParametersOverviewPanel> GetOwner() { return Owner; }
	bool HasAnyParameters() const { return bHasAnyParameters; }

	/** Restricts the visible rows to those matching InFilterText. */
	void SetFilterText(FText const& InFilterText);

	bool HasActiveFilter() const { return SearchFilter.IsValid() && !SearchFilter->GetRawFilterText().IsEmpty(); }
	bool HasAnyVisibleParameters() const { return FilteredParameters.Num() > 0; }

	/** Non-empty when the search text could not be parsed, for display on the search box */
	FText GetFilterErrorText() const { return SearchFilter.IsValid() ? SearchFilter->GetFilterErrorText() : FText::GetEmpty(); }

	bool IsEditable() const { return IsEditableAttribute.Get(true); }

	FDetailColumnSizeData& GetColumnSizeData() { return ColumnSizeData; }

	virtual bool Private_OnItemDoubleClicked(TSharedPtr<FSortedParamData> TheItem) override;

protected:

	void ShowSubParameters();

private:

	typedef TTextFilter<TSharedPtr<FSortedParamData>> FParameterTextFilter;
	typedef TreeFilterHandler<TSharedPtr<FSortedParamData>> FParameterFilterHandler;

	/** Supplies the strings a row is matched against: its parameter name, and the name of its group */
	void PopulateSearchStrings(TSharedPtr<FSortedParamData> InItem, TArray<FString>& OutSearchStrings) const;

	/** Re-applies the active filter and restores expansion when no filter is set */
	void RefreshFilteredTree();

	TArray<TSharedPtr<FSortedParamData>> SortedParameters;

	/** The subset of SortedParameters the tree displays, maintained by FilterHandler */
	TArray<TSharedPtr<FSortedParamData>> FilteredParameters;

	TSharedPtr<FParameterTextFilter> SearchFilter;

	TSharedPtr<FParameterFilterHandler> FilterHandler;

	/** Set while the filter drives expansion, so it is not mistaken for a user action and persisted */
	bool bIsApplyingFilterExpansion = false;

	TArray<FUnsortedParamData> UnsortedParameters;

	TWeakPtr<SMaterialParametersOverviewPanel> Owner;

	bool bHasAnyParameters;

	/** True unless the hosting editor is read-only */
	TAttribute<bool> IsEditableAttribute;
	
	FDetailColumnSizeData ColumnSizeData;

	/** Called when a node should be selected in the material editor. */
	FSelectMaterialNode SelectMaterialNodeDelegate;
};
