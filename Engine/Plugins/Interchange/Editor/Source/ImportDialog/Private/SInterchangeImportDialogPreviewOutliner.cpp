// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SInterchangeImportDialogPreviewOutliner.h"

#include "InterchangeImportDialogUtils.h"

#include "InterchangeActorFactoryNode.h"
#include "InterchangeManager.h"

#include "Nodes/InterchangeBaseNodeContainer.h"
#include "Nodes/InterchangeFactoryBaseNode.h"

#include "Animation/Skeleton.h"
#include "CoreGlobals.h"
#include "Misc/ConfigCacheIni.h"
#include "Styling/SlateIconFinder.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBox.h"

#define LOCTEXT_NAMESPACE "InterchangeImportDialogPreviewOutliner"

namespace UE::Interchange::ImportDialog
{
	const FSceneOutlinerTreeItemType FGraphNodeTreeItem::Type(&ISceneOutlinerTreeItem::Type);

	static const FString AssetNodeTypeKey("___AssetNodeType___");

	namespace AssetTypeExpansion
	{
		// The asset-type rows are rebuilt on every import, their expansion is kept in the user's settings to outlive the dialog
		static const TCHAR* ConfigSection = TEXT("InterchangeImportDialogAssetTypeExpansion");

		static bool IsExpanded(const UClass& AssetClass, bool bDefaultExpanded)
		{
			bool bIsExpanded = bDefaultExpanded;
			GConfig->GetBool(ConfigSection, *AssetClass.GetPathName(), bIsExpanded, GEditorPerProjectIni);
			return bIsExpanded;
		}

		static void SetExpanded(const UClass& AssetClass, bool bIsExpanded)
		{
			GConfig->SetBool(ConfigSection, *AssetClass.GetPathName(), bIsExpanded, GEditorPerProjectIni);
		}
	}

	const FSlateBrush* GetIconBrushFromObjectClass(UClass* ObjectClass)
	{
		if (ensure(ObjectClass))
		{
			return FSlateIconFinder::FindIconForClass(ObjectClass).GetSmallIcon();
		}

		return nullptr;
	}


	void FGraphNodeTreeItem::SetObjectClass(UClass* ObjectClass)
	{
		if (TStrongObjectPtr<UInterchangeFactoryBaseNode> FactoryNode = Node.Pin())
		{
			if (ObjectClass)
			{
				IconBrush = GetIconBrushFromObjectClass(ObjectClass);
				SupportedAssetClass = FSectionHelper::GetSupportedAssetClass(ObjectClass);

				if (FactoryNode->HasAttribute(UE::Interchange::FAttributeKey(AssetNodeTypeKey)))
				{
					AssetTypeClass = ObjectClass;
					Flags.bIsExpanded = AssetTypeExpansion::IsExpanded(*AssetTypeClass, /*bDefaultExpanded = */false);
				}
			}
			else
			{
				IconBrush = GetIconBrushFromObjectClass(FactoryNode->GetObjectClass());
			}

			bCanInteract = true;
		}
	}

	void FGraphNodeTreeItem::OnExpansionChanged()
	{
		if (AssetTypeClass)
		{
			AssetTypeExpansion::SetExpanded(*AssetTypeClass, Flags.bIsExpanded);
		}
	}

	bool FGraphNodeTreeItem::IsSkipped() const
	{
		if (TStrongObjectPtr<UInterchangeFactoryBaseNode> FactoryNode = Node.Pin())
		{
			return FactoryNode->ShouldSkipNodeImport();
		}

		return true;
	}

	void FGraphNodeTreeItem::SetSkipped(bool bShouldSkip, const FOnNodeSkipChanged& OnNodeSkipChanged)
	{
		TFunction<void(FSceneOutlinerTreeItemPtr&, bool)> UpdateItem;
		UpdateItem = [bShouldSkip, &OnNodeSkipChanged, &UpdateItem](FSceneOutlinerTreeItemPtr& Item, bool bRecursive) ->void
			{
				if (FGraphNodeTreeItem* NodeItem = Item->CastTo<FGraphNodeTreeItem>())
				{
					if (TStrongObjectPtr<UInterchangeFactoryBaseNode> FactoryNode = NodeItem->Node.Pin())
					{
						bShouldSkip ? FactoryNode->SetSkipNodeImport() : FactoryNode->UnsetSkipNodeImport();

						// An asset-type row's node is transient, it is not part of the container
						if (!NodeItem->AssetTypeClass)
						{
							OnNodeSkipChanged.ExecuteIfBound(FactoryNode->GetUniqueID(), NodeItem->SupportedAssetClass, bShouldSkip);
						}
					}

					if (bRecursive)
					{
						for (const TWeakPtr<ISceneOutlinerTreeItem>& ChildItem : Item->GetChildren())
						{
							if (FSceneOutlinerTreeItemPtr ChildItemPtr = ChildItem.Pin())
							{
								UpdateItem(ChildItemPtr, bRecursive);
							}
						}
					}
				}
			};

		FSceneOutlinerTreeItemPtr ItemPtr = AsShared();
		UpdateItem(ItemPtr, AssetTypeClass != nullptr);
	}

	FString FGraphNodeTreeItem::GetDisplayString() const
	{
		if (TStrongObjectPtr<UInterchangeFactoryBaseNode> FactoryNode = Node.Pin())
		{
			FString DisplayString{ FactoryNode->GetAssetName() };
			UInterchangeManager::GetInterchangeManager().SanitizeNameInline(DisplayString, ESanitizeNameTypeFlags::ObjectName | ESanitizeNameTypeFlags::ObjectPath | ESanitizeNameTypeFlags::LongPackage);

			if (AssetTypeClass)
			{
				int32 AssetCount = 0;
				FactoryNode->GetInt32Attribute(AssetNodeTypeKey, AssetCount);

				DisplayString = DisplayString + TEXT(" : ") + FString::FromInt(AssetCount);
			}

			return DisplayString;
		}

		return FString();
	}

	void FGraphNodeHierarchy::FlattenActorsHierarchy(TArray<UInterchangeFactoryBaseNode*>& FlattenedHierarchy) const
	{
		if (TStrongObjectPtr<UInterchangeBaseNodeContainer> NodeContainer = NodeContainerWeak.Pin())
		{
			TArray<UInterchangeFactoryBaseNode*> RootNodes;
			int32 ActorCount = 0;
			NodeContainer->IterateNodes([this, &RootNodes, &ActorCount](const FString& NodeUid, UInterchangeBaseNode* Node)
				{
					if (UInterchangeActorFactoryNode* FactoryNode = Cast<UInterchangeActorFactoryNode>(Node))
					{
						++ActorCount;
						if (FactoryNode->GetParentUid() == UInterchangeBaseNode::InvalidNodeUid())
						{
							RootNodes.Add(FactoryNode);
						}
					}
				});

			NodeContainer->ComputeChildrenCache();
			TMap<FString, TArray<FString>>& ChildrenCache = NodeContainer->GetChildrenCache();

			TFunction<void(UInterchangeFactoryBaseNode*)> TraverseNode;
			TraverseNode = [&NodeContainer, &ChildrenCache, &FlattenedHierarchy, &TraverseNode](UInterchangeFactoryBaseNode* FactoryNode) -> void
				{
					FlattenedHierarchy.Add(FactoryNode);

					if (ChildrenCache.Contains(FactoryNode->GetUniqueID()))
					{
						TArray<FString>& ChildNodeUids = ChildrenCache[FactoryNode->GetUniqueID()];
						for (const FString& ChildUid : ChildNodeUids)
						{
							if (UInterchangeFactoryBaseNode* ChildNode = NodeContainer->GetFactoryNode(ChildUid))
							{
								TraverseNode(ChildNode);
							}
						}
					}
				};

			FlattenedHierarchy.Reserve(ActorCount);
			for (UInterchangeFactoryBaseNode* FactoryNode : RootNodes)
			{
				TraverseNode(FactoryNode);
			}

			NodeContainer->ResetChildrenCache();
		}
	}

	void FGraphNodeHierarchy::CreateItems(TArray<FSceneOutlinerTreeItemPtr>& OutItems) const
	{
		if (TStrongObjectPtr<UInterchangeBaseNodeContainer> NodeContainer = NodeContainerWeak.Pin())
		{
			auto CreateItem = [this, &OutItems](UInterchangeFactoryBaseNode* Node, UClass* ObjectClass) -> FGraphNodeTreeItem*
				{
					if (FSceneOutlinerTreeItemPtr Item = this->Mode->CreateItemFor<FGraphNodeTreeItem>(Node))
					{
						if (FGraphNodeTreeItem* NodeItem = Item->CastTo<FGraphNodeTreeItem>())
						{
							NodeItem->SetObjectClass(ObjectClass);

							OutItems.Add(Item);
							return NodeItem;
						}
					}

					return nullptr;
				};

			if (bIsSceneImport)
			{
				TArray<UInterchangeFactoryBaseNode*> FlattenedHierarchy;
				FlattenActorsHierarchy(FlattenedHierarchy);

				for (UInterchangeFactoryBaseNode* FactoryNode : FlattenedHierarchy)
				{
					CreateItem(FactoryNode, FactoryNode->GetObjectClass());
				}
			}
			else
			{
				auto CreateAssetTypeItem = [this, &CreateItem](UClass* AssetClass, int32 AssetCount)
				{
					// Create transient parent first if it does not exist
					if (!this->AssetNodeParentsByClass.Contains(AssetClass))
					{
						UInterchangeFactoryBaseNode* AssetTypeNode = NewObject<UInterchangeFactoryBaseNode>(GetTransientPackageAsObject());

						const FString AssetTypeNodeUid = AssetClass->GetName();
						AssetTypeNode->InitializeNode(AssetTypeNodeUid, AssetTypeNodeUid, EInterchangeNodeContainerType::None);

						AssetTypeNode->AddInt32Attribute(AssetNodeTypeKey, AssetCount);

						CreateItem(AssetTypeNode, AssetClass);

						TStrongObjectPtr<UInterchangeFactoryBaseNode> AssetTypeNodePtr = TStrongObjectPtr<UInterchangeFactoryBaseNode>(AssetTypeNode);
						this->AssetNodeParentsByClass.Emplace(AssetClass, MoveTemp(AssetTypeNodePtr));
					}
					else if (UInterchangeFactoryBaseNode* AssetTypeNode = this->AssetNodeParentsByClass[AssetClass].Get())
					{
						int32 CurrentCount = 0;
						AssetTypeNode->GetInt32Attribute(AssetNodeTypeKey, CurrentCount);
						AssetTypeNode->SetAttribute<int32>(AssetNodeTypeKey, CurrentCount + AssetCount);
					}
				};

				NodeContainer->IterateNodes([this, &CreateItem, &CreateAssetTypeItem](const FString& NodeUid, UInterchangeBaseNode* BaseNode)
				{
					if (UInterchangeFactoryBaseNode* FactoryNode = Cast<UInterchangeFactoryBaseNode>(BaseNode))
					{
						UClass* SupportedAssetClass = FSectionHelper::GetSupportedAssetClass(FactoryNode->GetObjectClass());

						if (!FactoryNode->GetClass()->IsChildOf(UInterchangeActorFactoryNode::StaticClass()) && SupportedAssetClass)
						{
							CreateAssetTypeItem(SupportedAssetClass, 1);

							// Add FactoryNode to the ISceneOutliner
							// Only asset-type row can be selected
							if (FGraphNodeTreeItem* NodeItem = CreateItem(FactoryNode, SupportedAssetClass))
							{
								NodeItem->bCanInteract = false;
							}
						}
					}
				});

				for (UClass* AssetClass : TranslatedAssetClasses)
				{
					if (!AssetNodeParentsByClass.Contains(AssetClass))
					{
						CreateAssetTypeItem(AssetClass, 0);
					}
				}
			}
		}
	}

	FSceneOutlinerTreeItemPtr FGraphNodeHierarchy::FindOrCreateParentItem(
		const ISceneOutlinerTreeItem& Item,
		const TMap<FSceneOutlinerTreeItemID, FSceneOutlinerTreeItemPtr>& Items,
		bool bCreate)
	{
		if (TStrongObjectPtr<UInterchangeBaseNodeContainer> NodeContainer = NodeContainerWeak.Pin())
		{
			auto CreateItem = [this](UInterchangeFactoryBaseNode* Node, UClass* ObjectClass) -> FSceneOutlinerTreeItemPtr
				{
					if (FSceneOutlinerTreeItemPtr Item = this->Mode->CreateItemFor<FGraphNodeTreeItem>(Node))
					{
						if (FGraphNodeTreeItem* NodeItem = Item->CastTo<FGraphNodeTreeItem>())
						{
							NodeItem->SetObjectClass(ObjectClass);

							return Item;
						}
					}

					return nullptr;
				};

			// Return the item for this node's single parent (or null for a root).
			const FGraphNodeTreeItem* NodeItem = Item.CastTo<FGraphNodeTreeItem>();
			TStrongObjectPtr<UInterchangeFactoryBaseNode> FactoryNode = NodeItem && NodeItem->IsValid() ? NodeItem->Node.Pin() : TStrongObjectPtr<UInterchangeFactoryBaseNode>();
			if (FactoryNode)
			{
				UInterchangeFactoryBaseNode* ParentNode = nullptr;
				UClass* ParentNodeClass = nullptr;
				if (bIsSceneImport)
				{
					FString ParentUid = FactoryNode->GetParentUid();
					if (ParentUid != UInterchangeBaseNode::InvalidNodeUid())
					{
						ParentNode = NodeContainer->GetFactoryNode(ParentUid);
					}
				}
				else
				{
					if (UClass* SupportedAssetClass = FSectionHelper::GetSupportedAssetClass(FactoryNode->GetObjectClass()))
					{
						ParentNodeClass = SupportedAssetClass;
						if (const TStrongObjectPtr<UInterchangeFactoryBaseNode>* ParentNodePtr = AssetNodeParentsByClass.Find(SupportedAssetClass))
						{
							ParentNode = (*ParentNodePtr).Get();
						}
					}
				}

				if (!ParentNode)
				{
					return nullptr;
				}

				if (const FSceneOutlinerTreeItemPtr* Found = Items.Find(FSceneOutlinerTreeItemID(ParentNode)))
				{
					return *Found;
				}

				return bCreate ? CreateItem(ParentNode, ParentNodeClass) : nullptr;
			}
		}

		return nullptr;
	}

	const TSharedRef<SWidget> FCheckBoxColumn::ConstructRowWidget(FSceneOutlinerTreeItemRef TreeItem, const STableRow<FSceneOutlinerTreeItemPtr>& Row)
	{
		TWeakPtr<ISceneOutlinerTreeItem> WeakItem = TreeItem;

		// Unchecking a skeleton while trying to import a SkeletalMesh makes the editor crash in Interchange
		const FGraphNodeTreeItem* RowNodeItem = TreeItem->CastTo<FGraphNodeTreeItem>();
		const bool bIsSkeletonRow = RowNodeItem && RowNodeItem->SupportedAssetClass && RowNodeItem->SupportedAssetClass->IsChildOf<USkeleton>();

		// The preset locks the pipeline flag importing this asset type, as the legacy dialog shows a locked property read-only
		const bool bIsImportLocked = RowNodeItem && RowNodeItem->AssetTypeClass && OnIsAssetClassImportLocked.IsBound() && OnIsAssetClassImportLocked.Execute(RowNodeItem->AssetTypeClass);

		FText ToolTipText;
		if (bIsSkeletonRow)
		{
			ToolTipText = LOCTEXT("SkeletonImportToolTip", "Skeletons are imported along with the skeletal meshes and animations using them.");
		}
		else if (bIsImportLocked)
		{
			ToolTipText = LOCTEXT("LockedImportToolTip", "The preset locks the import of this asset type.");
		}

		return SNew(SBox)
			.Padding(LeftPadding, 0.f, 0.f, 0.f)
			.VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.IsEnabled(!bIsSkeletonRow && !bIsImportLocked)
				.ToolTipText(ToolTipText)
				.IsChecked_Lambda([WeakItem, this]
				{
					if (FSceneOutlinerTreeItemPtr TreeItem = WeakItem.Pin())
					{
						FGraphNodeTreeItem* NodeItem = TreeItem->CastTo<FGraphNodeTreeItem>();

						// An asset-type row groups transient nodes that are never imported, so it reflects its children,
						// which can be toggled one by one without going through it.
						if (NodeItem && NodeItem->AssetTypeClass)
						{
							bool bHasImportedChild = false;
							bool bHasSkippedChild = false;
							for (const TWeakPtr<ISceneOutlinerTreeItem>& ChildItem : TreeItem->GetChildren())
							{
								if (FSceneOutlinerTreeItemPtr ChildItemPtr = ChildItem.Pin())
								{
									if (const FGraphNodeTreeItem* ChildNodeItem = ChildItemPtr->CastTo<FGraphNodeTreeItem>())
									{
										if (ChildNodeItem->IsSkipped())
										{
											bHasSkippedChild = true;
										}
										else
										{
											bHasImportedChild = true;
										}
									}
								}
							}

							if (!bHasImportedChild && !bHasSkippedChild)
							{
								const bool bIsImportEnabled = NodeItem->bIsImportRequested && OnIsAssetClassImportEnabled.IsBound() && OnIsAssetClassImportEnabled.Execute(NodeItem->AssetTypeClass).Get(false);
								return bIsImportEnabled ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
							}

							if (!bHasImportedChild)
							{
								return ECheckBoxState::Unchecked;
							}

							return bHasSkippedChild ? ECheckBoxState::Undetermined : ECheckBoxState::Checked;
						}

						return NodeItem && NodeItem->IsSkipped() ? ECheckBoxState::Unchecked : ECheckBoxState::Checked;
					}
					return ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([WeakItem, this](ECheckBoxState NewState)
				{
					if (FSceneOutlinerTreeItemPtr TreeItem = WeakItem.Pin())
					{
						if (FGraphNodeTreeItem* NodeItem = TreeItem->CastTo<FGraphNodeTreeItem>())
						{
							const bool bEnable = NewState == ECheckBoxState::Checked;

							// An asset-type row drives the pipeline flag importing its type
							if (NodeItem->AssetTypeClass)
							{
								if (OnSetAssetClassImport.IsBound())
								{
									OnSetAssetClassImport.Execute(NodeItem->AssetTypeClass, bEnable);
								}

								if (TreeItem->GetChildren().IsEmpty())
								{
									NodeItem->bIsImportRequested = bEnable;
									return;
								}
							}

							NodeItem->SetSkipped(!bEnable, OnNodeSkipChanged);
						}
					}
				})
			];
	}

	const TSharedRef<SWidget> FIconLabelColumn::ConstructRowWidget(FSceneOutlinerTreeItemRef TreeItem, const STableRow<FSceneOutlinerTreeItemPtr>& Row)
	{
		if (const FGraphNodeTreeItem* NodeItem = TreeItem->CastTo<FGraphNodeTreeItem>())
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Left)
				.Padding(10.f, 0.f, 0.f, 0.f)
				[
					SNew(SImage).Image(NodeItem->IconBrush)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Left)
				.Padding(10.f, 0.f, 0.f, 0.f)
				[
					SNew(STextBlock).Text(FText::FromString(NodeItem->GetDisplayString()))
				];
		}

		return SNullWidget::NullWidget;
	}

	void FIconLabelColumn::PopulateSearchStrings(const ISceneOutlinerTreeItem& Item, TArray<FString>& OutSearchStrings) const
	{
		OutSearchStrings.Add(Item.GetDisplayString());
	}

	FGraphOutlinerMode::FGraphOutlinerMode(SSceneOutliner* InOutliner, UInterchangeBaseNodeContainer* InNodeContainer, const TSet<UClass*>& InTranslatedAssetClasses, bool bInIsSceneImport, FOnGraphItemAdded&& InOnItemAdded)
		: ISceneOutlinerMode(InOutliner)
		, NodeContainerWeak(InNodeContainer)
		, TranslatedAssetClasses(InTranslatedAssetClasses)
		, OnGraphItemAdded(MoveTemp(InOnItemAdded))
		, bIsSceneImport(bInIsSceneImport)
	{
	}

	void FGraphOutlinerMode::Rebuild()
	{
		Hierarchy = CreateHierarchy();
	}

	void FGraphOutlinerMode::OnItemAdded(FSceneOutlinerTreeItemPtr Item)
	{
		if (SceneOutliner)
		{
			OnGraphItemAdded.ExecuteIfBound(*SceneOutliner, Item);
		}
	}

	TUniquePtr<ISceneOutlinerHierarchy> FGraphOutlinerMode::CreateHierarchy()
	{
		return FGraphNodeHierarchy::Create(this, NodeContainerWeak.Get(), TranslatedAssetClasses, bIsSceneImport);
	}

}

#undef LOCTEXT_NAMESPACE
