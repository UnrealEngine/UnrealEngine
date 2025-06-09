// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/AnimData/AttributeIdentifier.h"
#include "CoreMinimal.h"
#include "EditorUndoClient.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Views/STreeView.h"

class FUICommandList;
class SSearchBox;
class UAbstractSkeletonSetBinding;

namespace UE::Anim::SkelTemplates::Sets
{
	class SSetBinding : public SCompoundWidget, public FSelfRegisteringEditorUndoClient
	{
		SLATE_BEGIN_ARGS(SSetBinding) {}
			SLATE_EVENT(FSimpleDelegate, OnTreeRefreshed)
		SLATE_END_ARGS()

	public:
		struct ITreeItem
		{
			virtual ~ITreeItem() = default;
			virtual FName GetType() const = 0;
			virtual void GetChildren(TArray<TSharedPtr<ITreeItem>>& OutChildren) = 0;
			virtual TSharedRef<ITableRow> GenerateRow(const TSharedRef<STableViewBase>& OwnerTable) = 0;
			virtual bool GenerateContextMenu(SSetBinding& SetBindingWidget, FMenuBuilder& Menu) = 0;
		};

		struct FTreeItem_Set : public ITreeItem
		{
			virtual ~FTreeItem_Set() override = default;
			
			static FName StaticGetType() { return FName("Set"); }
			
			virtual FName GetType() const override { return StaticGetType(); }
			virtual void GetChildren(TArray<TSharedPtr<ITreeItem>>& OutChildren) override;
			virtual TSharedRef<ITableRow> GenerateRow(const TSharedRef<STableViewBase>& OwnerTable) override;
			virtual bool GenerateContextMenu(SSetBinding& SetBindingWidget, FMenuBuilder& Menu) override;

			FName Name;
			FName ParentName;
			TArray<TSharedPtr<ITreeItem>> Children;
			STableRow<TSharedPtr<ITreeItem>>::FOnCanAcceptDrop OnCanAcceptDrop;
			STableRow<TSharedPtr<ITreeItem>>::FOnAcceptDrop OnAcceptDrop;
		};

		struct FTreeItem_Bone : public ITreeItem
		{
			virtual ~FTreeItem_Bone() override = default;

			static FName StaticGetType() { return FName("Bone"); }
			
			virtual FName GetType() const override { return StaticGetType(); }
			virtual void GetChildren(TArray<TSharedPtr<ITreeItem>>& OutChildren) override;
			virtual TSharedRef<ITableRow> GenerateRow(const TSharedRef<STableViewBase>& OwnerTable) override;
			virtual bool GenerateContextMenu(SSetBinding& SetBindingWidget, FMenuBuilder& Menu) override;

			FName BoneName;
		};
		
		struct FTreeItem_Attribute : public ITreeItem
		{
			virtual ~FTreeItem_Attribute() override = default;

			static FName StaticGetType() { return FName("Attribute"); }
			
			virtual FName GetType() const override { return StaticGetType(); }
			virtual void GetChildren(TArray<TSharedPtr<ITreeItem>>& OutChildren) override;
			virtual TSharedRef<ITableRow> GenerateRow(const TSharedRef<STableViewBase>& OwnerTable) override;
			virtual bool GenerateContextMenu(SSetBinding& SetBindingWidget, FMenuBuilder& Menu) override;

			FAnimationAttributeIdentifier Attribute;
		};

		void Construct(const FArguments& InArgs, TWeakObjectPtr<UAbstractSkeletonSetBinding> InSetBinding);

		/** FSelfRegisteringEditorUndoClient interface */
		virtual void PostUndo(bool bSuccess) override;
		virtual void PostRedo(bool bSuccess) override;

		void RepopulateTreeData();

		void SetSetBinding(TWeakObjectPtr<UAbstractSkeletonSetBinding> InSetBinding);

	private:
		virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

		TSharedRef<ITableRow> TreeView_OnGenerateRow(TSharedPtr<ITreeItem> InItem, const TSharedRef<STableViewBase>& OwnerTable);

		void TreeView_OnGetChildren(TSharedPtr<ITreeItem> InItem, TArray<TSharedPtr<ITreeItem>>& OutChildren);

		TSharedPtr<SWidget> TreeView_OnContextMenuOpening();

		void ExpandAllTreeItems();

		void BindCommands();

		TArray<TSharedPtr<ITreeItem>> GetAllTreeItems();

	public:
		TWeakObjectPtr<UAbstractSkeletonSetBinding> SetBinding;

	private:
		TSharedPtr<STreeView<TSharedPtr<ITreeItem>>> TreeView;

		TArray<TSharedPtr<ITreeItem>> RootItems;

		TSharedPtr<SSearchBox> SearchBox;

		TSharedPtr<FUICommandList> CommandList;

		FSimpleDelegate OnTreeRefreshed;

		bool bRepopulating = false;
	};

}
