// Copyright Epic Games, Inc. All Rights Reserved.

#include "SLabelReferencePickerTreeView.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "UAF/AbstractSkeleton/LabelReference.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::UAF::Editor
{
	void SLabelReferencePickerTreeView::Construct(const FArguments& InArgs)
	{
		OnLabelSelectionChanged = InArgs._OnLabelSelectionChanged;
		LabelRequiredType = InArgs._LabelRequiredType;

		// TODO: A lot of room for optimisating/caching here to avoid loading/scanning assets each time this widget is mounted.
		// Just implementing the simple solution to get something stood up.
		FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
		
		TArray<FAssetData> Assets;
		AssetRegistryModule.Get().GetAssetsByClass(UAbstractSkeletonLabelCollection::StaticClass()->GetClassPathName(), Assets);

		for (FAssetData& Asset : Assets)
		{
			UAbstractSkeletonLabelCollection* LabelCollection = CastChecked<UAbstractSkeletonLabelCollection>(Asset.GetAsset()); // Note: Loads the asset if not already loaded
			
			FTreeItemPtr LabelCollectionTreeItem = RootItems.Add_GetRef(MakeShared<FTreeItem>(TInPlaceType<FTreeItem_LabelCollection>()));
			FTreeItem_LabelCollection& LabelCollectionTreeItemRef = LabelCollectionTreeItem->Get<FTreeItem_LabelCollection>();
			
			LabelCollectionTreeItemRef.Asset = LabelCollection;
			
			for (const FUAFLabel& Label : LabelCollection->GetLabels())
			{
				// If the required type is unset, show all labels, otherwise, only show labels with matching types.
				if (!LabelRequiredType || Label.GetTypeStruct() == LabelRequiredType)
				{
					FTreeItemPtr LabelTreeItem = LabelCollectionTreeItemRef.Children.Add_GetRef(MakeShared<FTreeItem>(TInPlaceType<FTreeItem_Label>()));
					FTreeItem_Label& LabelTreeItemRef = LabelTreeItem->Get<FTreeItem_Label>();
			
					LabelTreeItemRef.LabelCollection = LabelCollection;
					LabelTreeItemRef.LabelGuid = Label.Guid;
				}
			}
		}

		ChildSlot
		[
			SAssignNew(TreeView, STreeView<FTreeItemPtr>)
			.TreeItemsSource(&RootItems)
			.OnGenerateRow(this, &SLabelReferencePickerTreeView::OnGenerateRow)
			.OnGetChildren(this, &SLabelReferencePickerTreeView::OnGetChildren)
			.OnSelectionChanged(this, &SLabelReferencePickerTreeView::OnSelectionChanged)
			.SelectionMode(ESelectionMode::Single)
		];
		
		for (const FTreeItemPtr& RootItem : RootItems)
		{
			TreeView->SetItemExpansion(RootItem, true);
		}
	}
	
	TSharedRef<ITableRow> SLabelReferencePickerTreeView::OnGenerateRow(FTreeItemPtr InItem, const TSharedRef<STableViewBase>& OwnerTable)
    {
    	if (FTreeItem_LabelCollection* LabelCollectionItem = InItem->TryGet<FTreeItem_LabelCollection>())
    	{
    		return SNew(STableRow<FTreeItemPtr>, OwnerTable)
    		.ShowWires(true)
    		.IsEnabled(false)
    		.Padding(2.0f)
    		.Style(&FAppStyle().GetWidgetStyle<FTableRowStyle>("TableView.AlternatingRow"))
			.Content()
			[
				SNew(STextBlock)
				.Text(FText::FromString(LabelCollectionItem->Asset.GetName()))
			];
    	}
    	else
    	{
    		FTreeItem_Label LabelItem = InItem->Get<FTreeItem_Label>();
    		
    		return SNew(STableRow<FTreeItemPtr>, OwnerTable)
    		.ShowWires(true)
    		.Padding(2.0f)
    		.Style(&FAppStyle().GetWidgetStyle<FTableRowStyle>("TableView.AlternatingRow"))
			.Content()
			[
				SNew(STextBlock)
				.Text(FText::FromName(LabelItem.FindName()))
			];
    	}
    }
    
    void SLabelReferencePickerTreeView::OnGetChildren(FTreeItemPtr InItem, TArray<FTreeItemPtr>& OutChildren)
    {
    	if (FTreeItem_LabelCollection* LabelCollectionItem = InItem->TryGet<FTreeItem_LabelCollection>())
    	{
    		OutChildren.Append(LabelCollectionItem->Children);
    	}
    }
    
    void SLabelReferencePickerTreeView::OnSelectionChanged(FTreeItemPtr InItem, ESelectInfo::Type SelectInfo)
    {
    	if (InItem)
    	{
    		// Only label items are selectable so we can safely use Get instead of TryGet.
    		FTreeItem_Label LabelItem = InItem->Get<FTreeItem_Label>();
    		OnLabelSelectionChanged.ExecuteIfBound(LabelItem);
    	}
	    else
	    {
		    OnLabelSelectionChanged.ExecuteIfBound(FUAFLabelReference());
	    }
    }
}
