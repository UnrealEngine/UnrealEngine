// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/AnimData/AttributeIdentifier.h"
#include "CoreMinimal.h"
#include "EditorUndoClient.h"
#include "UAF/AbstractSkeleton/AbstractSkeletonSetCollection.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

#include "SAttributesList.generated.h"

class UAbstractSkeletonSetBinding;
class SInlineEditableTextBlock;
class FUICommandList;

namespace UE::UAF::Editor
{
	class SSetsAttributesListRow;
	
	class SSetsAttributesList : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSetsAttributesList) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, TWeakObjectPtr<UAbstractSkeletonSetBinding> SetBinding);

	private:
		struct FListItem
		{
			FListItem(FUAFSetGuid InSetGuid, const FName InSetName, const FAnimationAttributeIdentifier& InAttribute);

			FAnimationAttributeIdentifier Attribute;
			FName SetName;
			FUAFSetGuid SetGuid;
		};

		using FListItemPtr = TSharedPtr<FListItem>;
		
		/** SCompoundWidget */
		virtual void Tick(const FGeometry& AllocatedGeometry, const double InCurrentTime, const float InDeltaTime) override;
		virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
		
		void RepopulateListData();

		void BindCommands();
		
		// Called when the bindings inside the set binding asset we're editing have been modified
		void HandleBindingsChanged();

		void HandleUnbindSelection();

		void HandleRenameSelection();

		void HandleDeleteSelection();

		bool CanUnbindSelection() const;
		
		bool IsSelectionNonEmpty() const;

		bool IsSelectionSingle() const;
		
		void HandleAddNewAttribute();

		TSharedRef<ITableRow> ListView_OnGenerateRow(FListItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable);

		TSharedPtr<SWidget> ListView_OnContextMenuOpening();
		
		TSharedRef<SWidget> CreateAddAttributeWidget();

		FListItemPtr FindTreeItem(FName AttributeName) const;

	private:
		TArray<FListItemPtr> ListItems;

		TSharedPtr<SListView<FListItemPtr>> ListView;

		TWeakObjectPtr<UAbstractSkeletonSetBinding> SetBinding;

		FDelegateHandle OnBindingsChangedHandle;

		TSharedPtr<FUICommandList> CommandList;
		
		bool bListDirty = false;

		FName AttributeNamePendingRenaming;
		
		friend SSetsAttributesListRow;
	};

}

UCLASS()
class UAttributesListMenuContext : public UObject
{
	GENERATED_BODY()
	
public:
	TWeakPtr<UE::UAF::Editor::SSetsAttributesList> SetBindingWidget;
};