// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Editor/Hierarchy/RigHierarchyTreeDelegates.h"
#include "Editor/Hierarchy/Models/RigHierarchyTreeElement.h"
#include "Layout/Geometry.h"
#include "Widgets/Views/STreeView.h"

class SRigHierarchyTreeView;
class SRigHierarchyItem;
class FRigTreeElement;

#define UE_API CONTROLRIGEDITOR_API

class SRigHierarchyTreeView : public STreeView<TSharedPtr<FRigTreeElement>>
{
public:

	SLATE_BEGIN_ARGS(SRigHierarchyTreeView)
		: _AutoScrollEnabled(false)
		, _PopulateOnConstruct(false)
	{}
		SLATE_ARGUMENT(FRigTreeDelegates, RigTreeDelegates)
		SLATE_ARGUMENT(bool, AutoScrollEnabled)
		SLATE_ARGUMENT(bool, PopulateOnConstruct)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SRigHierarchyTreeView() {}

	/** Performs auto scroll */
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	virtual FReply OnFocusReceived(const FGeometry& MyGeometry, const FFocusEvent& InFocusEvent) override
	{
		FReply Reply = STreeView<TSharedPtr<FRigTreeElement>>::OnFocusReceived(MyGeometry, InFocusEvent);

		LastClickCycles = FPlatformTime::Cycles();

		return Reply;
	}

	uint32 LastClickCycles = 0;

	/** Save a snapshot of the internal map that tracks item expansion before tree reconstruction */
	void SaveAndClearSparseItemInfos()
	{
		// Only save the info if there is something to save (do not overwrite info with an empty map)
		if (!SparseItemInfos.IsEmpty())
		{
			OldSparseItemInfos = SparseItemInfos;
		}
		ClearExpandedItems();
	}

	/** Restore the expansion infos map from the saved snapshot after tree reconstruction */
	void RestoreSparseItemInfos(TSharedPtr<FRigTreeElement> ItemPtr)
	{
		for (const auto& Pair : OldSparseItemInfos)
		{
			if (Pair.Key->Key == ItemPtr->Key)
			{
				// the SparseItemInfos now reference the new element, but keep the same expansion state
				SparseItemInfos.Add(ItemPtr, Pair.Value);
				break;
			}
		}
	}

	TSharedPtr<FRigTreeElement> FindElement(const FRigHierarchyKey& InElementKey) const;
	static TSharedPtr<FRigTreeElement> FindElement(const FRigHierarchyKey& InElementKey, TSharedPtr<FRigTreeElement> CurrentItem);
	bool AddElement(FRigHierarchyKey InKey, FRigHierarchyKey InParentKey = FRigHierarchyKey());
	bool AddElement(const FRigBaseElement* InElement);
	bool AddComponent(const FRigBaseComponent* InComponent);
	void AddSpacerElement();
	bool ReparentElement(FRigHierarchyKey InKey, FRigHierarchyKey InParentKey);
	bool RemoveElement(FRigHierarchyKey InKey);
	void RefreshTreeView(bool bRebuildContent = true);
	void SetExpansionRecursive(TSharedPtr<FRigTreeElement> InElement, bool bTowardsParent, bool bShouldBeExpanded);
	TSharedRef<ITableRow> MakeTableRowWidget(TSharedPtr<FRigTreeElement> InItem, const TSharedRef<STableViewBase>& OwnerTable, bool bPinned);
	void HandleGetChildrenForTree(TSharedPtr<FRigTreeElement> InItem, TArray<TSharedPtr<FRigTreeElement>>& OutChildren);
	void OnElementKeyTagDragDetected(const FRigElementKey& InDraggedTag);

	TArray<FRigHierarchyKey> GetSelectedKeys() const;
	const TArray<TSharedPtr<FRigTreeElement>>& GetRootElements() const { return RootElements; }
	FRigTreeDelegates& GetRigTreeDelegates() { return Delegates; }

	/** Given a position, return the item under that position. If nothing is there, return null. */
	const TSharedPtr<FRigTreeElement>* FindItemAtPosition(FVector2D InScreenSpacePosition) const;

private:

	void AddConnectorResolveWarningTag(TSharedPtr<FRigTreeElement> InTreeElement, const FRigBaseElement* InRigElement, const URigHierarchy* InHierarchy);
	FText GetConnectorWarningMessage(TSharedPtr<FRigTreeElement> InTreeElement, TWeakObjectPtr<UControlRig> InControlRigPtr, const FRigElementKey InConnectorKey) const;

	/** A temporary snapshot of the SparseItemInfos in STreeView, used during RefreshTreeView() */
	TSparseItemMap OldSparseItemInfos;

	/** Backing array for tree view */
	TArray<TSharedPtr<FRigTreeElement>> RootElements;
	
	/** A map for looking up items based on their key */
	TMap<FRigHierarchyKey, TSharedPtr<FRigTreeElement>> ElementMap;

	/** A map for looking up a parent based on their key */
	TMap<FRigHierarchyKey, FRigHierarchyKey> ParentMap;

	FRigTreeDelegates Delegates;

	bool bAutoScrollEnabled;
	FVector2D LastMousePosition;
	double TimeAtMousePosition;

	friend class SRigHierarchy;
};

#undef UE_API
