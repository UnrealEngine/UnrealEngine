// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Editor/Hierarchy/ModularRigHierarchyTreeDelegates.h"
#include "Editor/Hierarchy/Views/SModularRigHierarchyTreeItem.h"
#include "Editor/Hierarchy/Views/SRigHierarchySearchableTreeView.h"
#include "ModularRig.h"
#include "Widgets/Views/STreeView.h"

class SSearchBox;
class SModularRigTreeView;
class FModularRigHierarchyTreeElement;

namespace UE::ControlRigEditor
{
	/** Utility to override per project per user settings and always show the schematic viewport. Useful for drag-drop */
	struct FModularRigHierarchyShowSchematicViewportOverride
	{
		/** Sets if the schematic viewport should be shown in any case */
		void SetState(const bool bForceShowSchematicViewport);

	private:
		/** The state to restore */
		bool bRestoreState = false;

		/** While true, per project per user settings are overriden */
		bool bOverriden = false;
	};
}

class SModularRigTreeView : public STreeView<TSharedPtr<FModularRigHierarchyTreeElement>>
{
	using FModularRigHierarchyShowSchematicViewportOverride = UE::ControlRigEditor::FModularRigHierarchyShowSchematicViewportOverride;

public:

	static const FName Column_Module;
	static const FName Column_Tags;
	static const FName Column_Connector;
	static const FName Column_Buttons;

	SLATE_BEGIN_ARGS(SModularRigTreeView)
		: _AutoScrollEnabled(false)
		, _FilterText()
	{}
		SLATE_ARGUMENT( TSharedPtr<SHeaderRow>, HeaderRow )
		SLATE_ARGUMENT(FModularRigHierarchyTreeDelegates, RigTreeDelegates)
		SLATE_ARGUMENT(bool, AutoScrollEnabled)
		SLATE_ATTRIBUTE(FText, FilterText)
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
	void RestoreSparseItemInfos(TSharedPtr<FModularRigHierarchyTreeElement> ItemPtr)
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


	TSharedPtr<FModularRigHierarchyTreeElement> FindElement(const FString& InElementKey);
	static TSharedPtr<FModularRigHierarchyTreeElement> FindElement(const FString& InElementKey, TSharedPtr<FModularRigHierarchyTreeElement> CurrentItem);
	bool AddElement(FString InKey, FString InParentKey = FString(), bool bApplyFilterText = true);
	bool AddElement(const FRigModuleInstance* InElement, bool bApplyFilterText);
	void AddSpacerElement();
	bool ReparentElement(const FString InKey, const FString InParentKey);
	void RefreshTreeView(bool bRebuildContent = true);
	TSharedRef<ITableRow> MakeTableRowWidget(TSharedPtr<FModularRigHierarchyTreeElement> InItem, const TSharedRef<STableViewBase>& OwnerTable, bool bPinned);
	void HandleGetChildrenForTree(TSharedPtr<FModularRigHierarchyTreeElement> InItem, TArray<TSharedPtr<FModularRigHierarchyTreeElement>>& OutChildren);

	TArray<FName> GetSelectedModuleNames() const;
	void SetSelection(const TArray<TSharedPtr<FModularRigHierarchyTreeElement>>& InSelection);
	const TArray<TSharedPtr<FModularRigHierarchyTreeElement>>& GetRootElements() const { return RootElements; }
	FModularRigHierarchyTreeDelegates& GetRigTreeDelegates() { return Delegates; }

	/** Given a position, return the item under that position. If nothing is there, return null. */
	const TSharedPtr<FModularRigHierarchyTreeElement>* FindItemAtPosition(FVector2D InScreenSpacePosition) const;

private:

	/** A temporary snapshot of the SparseItemInfos in STreeView, used during RefreshTreeView() */
	TSparseItemMap OldSparseItemInfos;

	/** Backing array for tree view */
	TArray<TSharedPtr<FModularRigHierarchyTreeElement>> RootElements;
	
	/** A map for looking up items based on their key */
	TMap<FString, TSharedPtr<FModularRigHierarchyTreeElement>> ElementMap;

	/** A map for looking up a parent based on their key */
	TMap<FString, FString> ParentMap;

	FModularRigHierarchyTreeDelegates Delegates;

	bool bAutoScrollEnabled;
	FVector2D LastMousePosition;
	double TimeAtMousePosition;

	TAttribute<FText> FilterText;

	/** Overrides the per project per user schematic viewport visibility */
	FModularRigHierarchyShowSchematicViewportOverride ShowSchematicViewportOverride;

	friend class SModularRigHierarchy;
};

