// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Editor/Hierarchy/ModularRigHierarchyTreeDelegates.h"
#include "Editor/Hierarchy/Views/SModularRigHierarchyTreeItem.h"
#include "Editor/Hierarchy/Views/SRigHierarchySearchableTreeView.h"
#include "ModularRig.h"
#include "Widgets/Views/STreeView.h"

class SSearchBox;
class SModularRigTreeView;
class FModularRigTreeElement;

class SModularRigTreeView : public STreeView<TSharedPtr<FModularRigTreeElement>>
{
public:

	static const FName Column_Module;
	static const FName Column_Tags;
	static const FName Column_Connector;
	static const FName Column_Buttons;

	SLATE_BEGIN_ARGS(SModularRigTreeView)
		: _AutoScrollEnabled(false)
		, _FilterText()
		, _ShowSecondaryConnectors(false)
		, _ShowOptionalConnectors(false)
		, _ShowUnresolvedConnectors(true)
	{}
		SLATE_ARGUMENT( TSharedPtr<SHeaderRow>, HeaderRow )
		SLATE_ARGUMENT(FModularRigTreeDelegates, RigTreeDelegates)
		SLATE_ARGUMENT(bool, AutoScrollEnabled)
		SLATE_ATTRIBUTE(FText, FilterText)
		SLATE_ATTRIBUTE(bool, ShowSecondaryConnectors)
		SLATE_ATTRIBUTE(bool, ShowOptionalConnectors)
		SLATE_ATTRIBUTE(bool, ShowUnresolvedConnectors)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SModularRigTreeView() {}

	/** Performs auto scroll */
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	bool bRequestRenameSelected = false;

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
	void RestoreSparseItemInfos(TSharedPtr<FModularRigTreeElement> ItemPtr)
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


	TSharedPtr<FModularRigTreeElement> FindElement(const FString& InElementKey);
	static TSharedPtr<FModularRigTreeElement> FindElement(const FString& InElementKey, TSharedPtr<FModularRigTreeElement> CurrentItem);
	bool AddElement(FString InKey, FString InParentKey = FString(), bool bApplyFilterText = true);
	bool AddElement(const FRigModuleInstance* InElement, bool bApplyFilterText);
	void AddSpacerElement();
	bool ReparentElement(const FString InKey, const FString InParentKey);
	void RefreshTreeView(bool bRebuildContent = true);
	TSharedRef<ITableRow> MakeTableRowWidget(TSharedPtr<FModularRigTreeElement> InItem, const TSharedRef<STableViewBase>& OwnerTable, bool bPinned);
	void HandleGetChildrenForTree(TSharedPtr<FModularRigTreeElement> InItem, TArray<TSharedPtr<FModularRigTreeElement>>& OutChildren);

	TArray<FName> GetSelectedModuleNames() const;
	void SetSelection(const TArray<TSharedPtr<FModularRigTreeElement>>& InSelection);
	const TArray<TSharedPtr<FModularRigTreeElement>>& GetRootElements() const { return RootElements; }
	FModularRigTreeDelegates& GetRigTreeDelegates() { return Delegates; }

	/** Given a position, return the item under that position. If nothing is there, return null. */
	const TSharedPtr<FModularRigTreeElement>* FindItemAtPosition(FVector2D InScreenSpacePosition) const;

private:

	/** A temporary snapshot of the SparseItemInfos in STreeView, used during RefreshTreeView() */
	TSparseItemMap OldSparseItemInfos;

	/** Backing array for tree view */
	TArray<TSharedPtr<FModularRigTreeElement>> RootElements;
	
	/** A map for looking up items based on their key */
	TMap<FString, TSharedPtr<FModularRigTreeElement>> ElementMap;

	/** A map for looking up a parent based on their key */
	TMap<FString, FString> ParentMap;

	FModularRigTreeDelegates Delegates;

	bool bAutoScrollEnabled;
	FVector2D LastMousePosition;
	double TimeAtMousePosition;

	TAttribute<FText> FilterText;
	TAttribute<bool> ShowSecondaryConnectors;
	TAttribute<bool> ShowOptionalConnectors;
	TAttribute<bool> ShowUnresolvedConnectors;

	friend class SModularRigModel;
};

