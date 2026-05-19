// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonLabelCollection.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STreeView.h"


struct FUAFLabelReference;

namespace UE::UAF::Editor
{
	class SLabelReferencePickerTreeView : public SCompoundWidget
	{
	public:
		using FTreeItem_Label = FUAFLabelReference;
		struct FTreeItem_LabelCollection;

		using FTreeItem = TVariant<FTreeItem_LabelCollection, FTreeItem_Label>;
		using FTreeItemPtr = TSharedPtr<FTreeItem>;
		
		struct FTreeItem_LabelCollection
		{
			TObjectPtr<UAbstractSkeletonLabelCollection> Asset;
			TArray<FTreeItemPtr> Children;
		};
		
		using FOnLabelSelectionChangedDelegate = TDelegate<void(const FUAFLabelReference&)>;
	
		SLATE_BEGIN_ARGS(SLabelReferencePickerTreeView) {}
			SLATE_ARGUMENT(const UScriptStruct*, LabelRequiredType)
			SLATE_EVENT(FOnLabelSelectionChangedDelegate, OnLabelSelectionChanged);
		SLATE_END_ARGS()
		
		void Construct(const FArguments& InArgs);
		
	private:
		TSharedRef<ITableRow> OnGenerateRow(FTreeItemPtr InItem, const TSharedRef<STableViewBase>& OwnerTable);
       	void OnGetChildren(FTreeItemPtr InItem, TArray<FTreeItemPtr>& OutChildren);
        void OnSelectionChanged(FTreeItemPtr InItem, ESelectInfo::Type SelectInfo);
	
		TSharedPtr<STreeView<FTreeItemPtr>> TreeView;
		TArray<FTreeItemPtr> RootItems;
		
		const UScriptStruct* LabelRequiredType = nullptr;
		FOnLabelSelectionChangedDelegate OnLabelSelectionChanged;
	};
}
