// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Dataflow/DataflowSelection.h"
#include "DetailLayoutBuilder.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SComboBox.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "GeometryCollection/ManagedArrayAccessor.h"
#include "Delegates/Delegate.h"
#include "UObject/NameTypes.h"
#include "Styling/StarshipCoreStyle.h"
#include "Widgets/Views/STreeView.h"

//////////////////////////////////////////////////////////////////////////////////////////
/* -- Widget to display Collection/Transform group data in a hierarchy -- */
//////////////////////////////////////////////////////////////////////////////////////////

class FGeometryCollection;
class FGeometryCollectionTreeItem;
class FGeometryCollectionTreeItemBone;
class STransformOutliner;

typedef TArray<TSharedPtr<FGeometryCollectionTreeItem>> FGeometryCollectionTreeItemList;
typedef TSharedPtr<FGeometryCollectionTreeItem> FGeometryCollectionTreeItemPtr;
typedef TSharedPtr<class FGeometryCollectionTreeItemBone> FGeometryCollectionTreeItemBonePtr;

class FGeometryCollectionTreeItem : public TSharedFromThis<FGeometryCollectionTreeItem>
{
public:
	virtual ~FGeometryCollectionTreeItem() {}
	virtual TSharedRef<ITableRow> MakeTreeRowWidget(const TSharedRef<STableViewBase>& InOwnerTable, bool bIsPinned = false) = 0;
	virtual void GetChildren(FGeometryCollectionTreeItemList& OutChildren) = 0;

	virtual int32 GetBoneIndex() const { return INDEX_NONE; }

	void GenerateContextMenu(UToolMenu* Menu, STransformOutliner& Outliner);
};

class FGeometryCollectionTreeItemCollection : public FGeometryCollectionTreeItem
{
public:
	FGeometryCollectionTreeItemCollection(TSharedPtr<FManagedArrayCollection> InCollection, FName InOutputName, TSharedPtr<STreeView<FGeometryCollectionTreeItemPtr>> InTreeView)
		: Collection(InCollection)
		, OutputName(InOutputName)
		, TreeView(InTreeView)
	{
		RegenerateChildren();
	}

	virtual ~FGeometryCollectionTreeItemCollection() {}

	// FGeometryCollectionTreeItem interface
	virtual TSharedRef<ITableRow> MakeTreeRowWidget(const TSharedRef<STableViewBase>& InOwnerTable, bool bIsPinned = false);
	virtual void GetChildren(FGeometryCollectionTreeItemList& OutChildren) override;

	FGeometryCollectionTreeItemPtr GetItemFromBoneIndex(int32 BoneIndex) const;

	void GetChildrenForBone(FGeometryCollectionTreeItemBone& BoneItem, FGeometryCollectionTreeItemList& OutChildren) const;
	bool HasChildrenForBone(const FGeometryCollectionTreeItemBone& BoneItem) const;

	void ExpandAll();
	void RegenerateChildren();
	void RequestTreeRefresh();
	void ExpandByLevel(const int32 InLevel);

	TSharedPtr<FManagedArrayCollection> GetCollection() { return Collection; }

	bool IsValid() const;

	// Mark item as unused/invalid; helpful because slate defers destroying tree items and can still run callbacks on them until tick
	void Invalidate()
	{
		bInvalidated = true;
	}

private:
	bool FilterBoneIndex(int32 BoneIndex) const;

	TSharedPtr<FManagedArrayCollection> Collection;
	FName OutputName;

	TSharedPtr<STreeView<FGeometryCollectionTreeItemPtr>> TreeView;

	// The direct children under this component
	TArray<FGeometryCollectionTreeItemPtr> ChildItems;
	TMap<int32, FGeometryCollectionTreeItemPtr> ItemsByBoneIndex;
	int32 RootIndex;

	// track whether the item has been explicitly invalidated
	bool bInvalidated = false;
};

class FGeometryCollectionTreeItemBone : public FGeometryCollectionTreeItem
{
public:
	FGeometryCollectionTreeItemBone(const int32 InBoneIndex, FGeometryCollectionTreeItemCollection* InParentCollectionItem)
		: BoneIndex(InBoneIndex)
		, ParentCollectionItem(InParentCollectionItem)
		, ItemColor(FSlateColor::UseForeground())
	{}

	// FGeometryCollectionTreeItem interface
	TSharedRef<ITableRow> MakeTreeRowWidget(const TSharedRef<STableViewBase>& InOwnerTable, bool bIsPinned = false);
	TSharedRef<SWidget> MakeIndexColumnWidget() const;
//	TSharedRef<SWidget> MakeSimulationTypeColumnWidget() const;
	TSharedRef<SWidget> MakeEmptyColumnWidget() const;

	virtual void GetChildren(FGeometryCollectionTreeItemList& OutChildren) override;
	bool IsValidBone() const;
	virtual int32 GetBoneIndex() const override { return BoneIndex; }
	FSlateColor GetItemColor() const { return ItemColor; }
	bool HasChildren() const;
	TSharedPtr<FManagedArrayCollection> GetCollection() const;

protected:

private:
	void UpdateItemColorFromCollection();

	const int32 BoneIndex;
	FGeometryCollectionTreeItemCollection* ParentCollectionItem;
	FSlateColor ItemColor;
};

class STransformOutlinerRow : public SMultiColumnTableRow<FGeometryCollectionTreeItemBonePtr>
{
protected:
	FGeometryCollectionTreeItemBonePtr Item;

public:
	SLATE_BEGIN_ARGS(STransformOutlinerRow) {}
	SLATE_END_ARGS()

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override;

	void Construct(const FArguments& InArgs, TSharedRef<STableViewBase> OwnerTableView, FGeometryCollectionTreeItemBonePtr InItemToEdit)
	{
		Item = InItemToEdit;
		SMultiColumnTableRow<FGeometryCollectionTreeItemBonePtr>::Construct(
			FSuperRowType::FArguments()
			.Style(&FStarshipCoreStyle::GetCoreStyle().GetWidgetStyle<FTableRowStyle>("TableView.AlternatingRow"))
			, OwnerTableView);
	}
};

class STransformOutliner : public SCompoundWidget
{
	SLATE_BEGIN_ARGS(STransformOutliner) {}
		SLATE_ARGUMENT(TSharedPtr<SScrollBar>, ExternalVerticalScrollBar)
	SLATE_END_ARGS()

public:
	void Construct(const FArguments& InArgs);

	void RegenerateItems();
	void RegenerateHeader();

	TSharedRef<ITableRow> MakeTreeRowWidget(FGeometryCollectionTreeItemPtr InInfo, const TSharedRef<STableViewBase>& OwnerTable);
	TSharedRef<ITableRow> OnGeneratePinnedRowWidget(FGeometryCollectionTreeItemPtr InItem, const TSharedRef<STableViewBase>& InOwnerTable, bool bPinned);
	void OnGetChildren(TSharedPtr<FGeometryCollectionTreeItem> InInfo, TArray< TSharedPtr<FGeometryCollectionTreeItem> >& OutChildren);
	TSharedPtr<SWidget> OnOpenContextMenu();

	void UpdateGeometryCollection();
	void SetCollection(const TSharedPtr<FManagedArrayCollection>& InCollection, const FName InOutputName);
	int32 GetBoneSelectionCount() const;

	void ExpandAll();
	void ExpandRecursive(TSharedPtr<FGeometryCollectionTreeItem> TreeItem, bool bInExpansionState) const;
	void ExpandByLevel(const int32 InLevel);

	int32 DisplayLevel = -1;

	void ContextMenuExpandAll();
	void ContextMenuPreviousLevel();
	void ContextMenuNextLevel();
	
private:
	void OnSelectionChanged(FGeometryCollectionTreeItemPtr Item, ESelectInfo::Type SelectInfo);

	TSharedPtr<STreeView<FGeometryCollectionTreeItemPtr>> TreeView;
	TSharedPtr<SHeaderRow> HeaderRowWidget;
	TArray<TSharedPtr<FGeometryCollectionTreeItemCollection>> RootNodes;
	bool bPerformingSelection;
	TSharedPtr<FManagedArrayCollection> Collection;
};

