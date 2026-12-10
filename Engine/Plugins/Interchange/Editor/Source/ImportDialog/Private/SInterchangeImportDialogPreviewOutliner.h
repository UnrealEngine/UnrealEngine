// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ISceneOutlinerColumn.h"
#include "SceneOutlinerFwd.h"
#include "ISceneOutlinerHierarchy.h"
#include "ISceneOutlinerMode.h"
#include "ISceneOutlinerTreeItem.h"

#include "Nodes/InterchangeBaseNodeContainer.h"
#include "Nodes/InterchangeFactoryBaseNode.h"

namespace UE::Interchange::ImportDialog
{
	using FInterchangeFactoryBaseNodeWeakPtr = TWeakObjectPtr<UInterchangeFactoryBaseNode>;

	DECLARE_DELEGATE_RetVal_TwoParams (bool, FOnSetAssetClassImport, UClass* /*AssetClass*/, bool /*bEnable*/);
	DECLARE_DELEGATE_RetVal_OneParam (TOptional<bool>, FOnIsAssetClassImportEnabled, UClass* /*AssetClass*/);
	DECLARE_DELEGATE_RetVal_OneParam (bool, FOnIsAssetClassImportLocked, UClass* /*AssetClass*/);
	DECLARE_DELEGATE_ThreeParams (FOnNodeSkipChanged, const FString& /*NodeUid*/, UClass* /*AssetClass*/, bool /*bSkip*/);
	DECLARE_DELEGATE_TwoParams (FOnGraphItemAdded, SSceneOutliner& /*Outliner*/, FSceneOutlinerTreeItemPtr /*Item*/);

	struct FGraphNodeTreeItem : ISceneOutlinerTreeItem
	{
		explicit FGraphNodeTreeItem(UInterchangeFactoryBaseNode* InNode)
			: ISceneOutlinerTreeItem(Type)
			, Node(InNode)
		{
		}

		// --- required ISceneOutlinerTreeItem overrides ---
		virtual bool IsValid() const override { return Node.IsValid(); }
		virtual FSceneOutlinerTreeItemID GetID() const override { return FSceneOutlinerTreeItemID(Node.Get()); }
		virtual FString GetDisplayString() const override;
		virtual bool CanInteract() const override { return bCanInteract; }
		/** Saves the expansion of an asset-type row, so that the next import opens it the same way. */
		virtual void OnExpansionChanged() override;

		void SetObjectClass(UClass* ObjectClass);
		bool IsSkipped() const;
		/** OnNodeSkipChanged is called for every container node whose skip state is set, the item's own and its children's. */
		void SetSkipped(bool bShouldSkip, const FOnNodeSkipChanged& OnNodeSkipChanged);

		// Use for ISceneOutliner's RTTI mechanism
		static const FSceneOutlinerTreeItemType Type;

		FInterchangeFactoryBaseNodeWeakPtr Node;
		const FSlateBrush* IconBrush = nullptr;
		UClass* AssetTypeClass = nullptr;
		UClass* SupportedAssetClass = nullptr;
		bool bCanInteract = false;
		bool bIsSelected = false;
		bool bIsImportRequested = false;
	};

	class FGraphNodeHierarchy : public ISceneOutlinerHierarchy
	{
	public:
		static TUniquePtr<FGraphNodeHierarchy> Create(ISceneOutlinerMode* Mode, UInterchangeBaseNodeContainer* NodeContainer, const TSet<UClass*>& TranslatedAssetClasses, bool bIsSceneImport)
		{
			return TUniquePtr<FGraphNodeHierarchy>(new FGraphNodeHierarchy(Mode, NodeContainer, TranslatedAssetClasses, bIsSceneImport));
		}

		// Begin ISceneOutlinerHierarchy interface
		virtual void CreateItems(TArray<FSceneOutlinerTreeItemPtr>& OutItems) const override;

		virtual void CreateChildren(const FSceneOutlinerTreeItemPtr& Item, TArray<FSceneOutlinerTreeItemPtr>& OutChildren) const override {}

		virtual FSceneOutlinerTreeItemPtr FindOrCreateParentItem(
			const ISceneOutlinerTreeItem& Item,
			const TMap<FSceneOutlinerTreeItemID, FSceneOutlinerTreeItemPtr>& Items, bool bCreate) override;
		// End ISceneOutlinerHierarchy interface

	private:
		FGraphNodeHierarchy(ISceneOutlinerMode* Mode, UInterchangeBaseNodeContainer* InNodeContainer, const TSet<UClass*>& InTranslatedAssetClasses, bool bInIsSceneImport)
			: ISceneOutlinerHierarchy(Mode)
			, NodeContainerWeak(InNodeContainer)
			, TranslatedAssetClasses(InTranslatedAssetClasses)
			, bIsSceneImport(bInIsSceneImport)
		{
		}

		void FlattenActorsHierarchy(TArray<UInterchangeFactoryBaseNode*>& FlattenedHierarchy) const;

	private:

		TWeakObjectPtr<UInterchangeBaseNodeContainer> NodeContainerWeak;
		mutable TMap<UClass*, TStrongObjectPtr<UInterchangeFactoryBaseNode>> AssetNodeParentsByClass;
		TSet<UClass*> TranslatedAssetClasses;
		bool bIsSceneImport = false;
	};

	class FGraphOutlinerMode : public ISceneOutlinerMode
	{
	public:

		FGraphOutlinerMode(SSceneOutliner* InOutliner, UInterchangeBaseNodeContainer* InNodeContainer, const TSet<UClass*>& InTranslatedAssetClasses, bool bInIsSceneImport, FOnGraphItemAdded&& InOnItemAdded = {});

		virtual void Rebuild() override;
		virtual void OnItemAdded(FSceneOutlinerTreeItemPtr Item) override;
		virtual void OnItemSelectionChanged(FSceneOutlinerTreeItemPtr Item, ESelectInfo::Type, const FSceneOutlinerItemSelection& Selection) override {}
		virtual ESelectionMode::Type GetSelectionMode() const override { return SelectionMode.Get(ESelectionMode::Single); }

		void SetSelectionMode(TAttribute<ESelectionMode::Type> InSelectionMode) { SelectionMode = MoveTemp(InSelectionMode); }

	protected:

		virtual TUniquePtr<ISceneOutlinerHierarchy> CreateHierarchy() override;

	private:
		TWeakObjectPtr<UInterchangeBaseNodeContainer> NodeContainerWeak;
		TSet<UClass*> TranslatedAssetClasses;
		FOnGraphItemAdded OnGraphItemAdded;
		TAttribute<ESelectionMode::Type> SelectionMode = ESelectionMode::Single;
		bool bIsSceneImport = false;
	};

	class FCheckBoxColumn : public ISceneOutlinerColumn
	{
	public:
		explicit FCheckBoxColumn(ISceneOutliner& InOutliner, FOnSetAssetClassImport&& InOnSetAssetClassImport, FOnIsAssetClassImportEnabled&& InOnIsAssetClassImportEnabled, FOnNodeSkipChanged&& InOnNodeSkipChanged, FOnIsAssetClassImportLocked&& InOnIsAssetClassImportLocked)
			: OnSetAssetClassImport{ MoveTemp(InOnSetAssetClassImport)}
			, OnIsAssetClassImportEnabled{ MoveTemp(InOnIsAssetClassImportEnabled)}
			, OnIsAssetClassImportLocked{ MoveTemp(InOnIsAssetClassImportLocked)}
			, OnNodeSkipChanged{ MoveTemp(InOnNodeSkipChanged)}
		{}
		static FName GetID() { return FName("Checkbox"); }
		virtual FName GetColumnID() override { return GetID(); }

		virtual SHeaderRow::FColumn::FArguments ConstructHeaderRowColumn() override
		{
			return SHeaderRow::Column(GetID()).DefaultLabel(FText::GetEmpty()).FixedWidth(24.f + LeftPadding);
		}

		virtual const TSharedRef<SWidget> ConstructRowWidget(FSceneOutlinerTreeItemRef TreeItem, const STableRow<FSceneOutlinerTreeItemPtr>& Row) override;

	private:

		FOnSetAssetClassImport OnSetAssetClassImport;
		FOnIsAssetClassImportEnabled OnIsAssetClassImportEnabled;
		FOnIsAssetClassImportLocked OnIsAssetClassImportLocked;
		FOnNodeSkipChanged OnNodeSkipChanged;
		static constexpr float LeftPadding = 8.f; // padding between the border and the checkbox
	};

	class FIconLabelColumn : public ISceneOutlinerColumn
	{
	public:
		explicit FIconLabelColumn(ISceneOutliner& InOutliner) {}
		static FName GetID() { return FName("IconLabel"); }
		virtual FName GetColumnID() override { return GetID(); }

		virtual SHeaderRow::FColumn::FArguments ConstructHeaderRowColumn() override
		{
			return SHeaderRow::Column(GetID()).DefaultLabel(NSLOCTEXT("GraphOutliner", "Name", "Name")).FillWidth(1.f);
		}

		virtual const TSharedRef<SWidget> ConstructRowWidget(FSceneOutlinerTreeItemRef TreeItem, const STableRow<FSceneOutlinerTreeItemPtr>& Row) override;

		virtual void PopulateSearchStrings(const ISceneOutlinerTreeItem& Item, TArray<FString>& OutSearchStrings) const override;
	};
}
