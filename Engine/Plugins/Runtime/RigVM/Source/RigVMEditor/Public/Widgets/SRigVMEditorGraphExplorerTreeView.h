// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "SGraphPalette.h"
#include "RigVMModel/RigVMGraph.h"
#include "Widgets/Views/STreeView.h"

class FRigVMEditor;
class SSearchBox;
class SRigVMEditorGraphExplorerTreeView;
class SRigVMEditorGraphExplorerItem;
class FRigVMEditorGraphExplorerTreeElement;
class URigVMGraph;

enum ERigVMExplorerElementType
{
	Section,
	Graph,
	Event,
	Function,
	Variable,
	LocalVariable
};

struct FRigVMExplorerElementKey
{

	FRigVMExplorerElementKey(const ERigVMExplorerElementType& InType, const FString& InName)
		: Type(InType), Name(InName){}
	
	ERigVMExplorerElementType Type;
	FString Name;

	friend bool operator==(const FRigVMExplorerElementKey& A, const FRigVMExplorerElementKey& B)
	{
		return A.Type == B.Type && A.Name == B.Name;
	}

	friend uint32 GetTypeHash(const FRigVMExplorerElementKey& Key)
	{
		return HashCombine(GetTypeHash(Key.Type), GetTypeHash(Key.Name));
	}
};

DECLARE_DELEGATE_RetVal(TArray<const URigVMGraph*>, FOnGetRootGraphs);
DECLARE_DELEGATE( FOnCreateGraph);
DECLARE_DELEGATE_RetVal_OneParam(TArray<const URigVMGraph*>, FOnGetChildrenGraphs, const FString&);
DECLARE_DELEGATE_RetVal_OneParam(TArray<URigVMNode*>, FOnGetEventNodesInGraph, const FString&);
DECLARE_DELEGATE_RetVal_OneParam(FText, FOnGetGraphDisplayName, const FString&);
DECLARE_DELEGATE_RetVal_OneParam(FText, FOnGetEventDisplayName, const FString&);
DECLARE_DELEGATE_RetVal_OneParam(FText, FOnGetGraphTooltip, const FString&);
DECLARE_DELEGATE_RetVal_OneParam(const FSlateBrush*, FOnGetGraphIcon, const FString&);
DECLARE_DELEGATE_OneParam(FOnGraphClicked, const FString&);
DECLARE_DELEGATE_OneParam(FOnEventClicked, const FString&);
DECLARE_DELEGATE_OneParam(FOnGraphDoubleClicked, const FString&);
DECLARE_DELEGATE_OneParam(FOnEventDoubleClicked, const FString&);
DECLARE_DELEGATE_RetVal_TwoParams(bool, FOnRenameGraph, const FString&, const FString&);
DECLARE_DELEGATE_RetVal_ThreeParams(bool, FOnCanRenameGraph, const FString&, const FString&, FText&);
DECLARE_DELEGATE_RetVal(TSharedPtr<SWidget>, FOnRequestContextMenu);
DECLARE_DELEGATE_RetVal(bool, FOnHasContextMenu);

typedef STreeView<TSharedPtr<FRigVMEditorGraphExplorerTreeElement>>::FOnSelectionChanged FOnGraphExplorerSelectionChanged;

struct FRigVMEditorGraphExplorerTreeDelegates
{
public:
	FOnGetRootGraphs OnGetRootGraphs;
	FOnGetChildrenGraphs OnGetChildrenGraphs;
	FOnGetEventNodesInGraph OnGetEventNodesInGraph;
	FOnGetGraphDisplayName OnGetGraphDisplayName;
	FOnGetGraphDisplayName OnGetEventDisplayName;
	FOnGetGraphTooltip OnGetGraphTooltip;
	FOnGetGraphIcon OnGetGraphIcon;
	FOnGraphDoubleClicked OnGraphClicked;
	FOnEventDoubleClicked OnEventClicked;
	FOnGraphDoubleClicked OnGraphDoubleClicked;
	FOnEventDoubleClicked OnEventDoubleClicked;
	FOnCreateGraph OnCreateGraph;
	FOnRenameGraph OnRenameGraph;
	FOnCanRenameGraph OnCanRenameGraph;
	FOnGraphExplorerSelectionChanged OnSelectionChanged;
	FOnRequestContextMenu OnRequestContextMenu;
	FOnHasContextMenu OnHasContextMenu;

	FRigVMEditorGraphExplorerTreeDelegates()
	{
	}

	TArray<const URigVMGraph*> GetRootGraphs() const
	{
		if (OnGetRootGraphs.IsBound())
		{
			return OnGetRootGraphs.Execute();
		}
		return TArray<const URigVMGraph*>();
	}

	TArray<const URigVMGraph*> GetChildrenGraphs(const FString& InParentPath) const
	{
		if (OnGetChildrenGraphs.IsBound())
		{
			return OnGetChildrenGraphs.Execute(InParentPath);
		}
		return TArray<const URigVMGraph*>();
	}

	TArray<URigVMNode*> GetEventNodesInGraph(const FString& InParentPath) const
	{
		if (OnGetEventNodesInGraph.IsBound())
		{
			return OnGetEventNodesInGraph.Execute(InParentPath);
		}
		return TArray<URigVMNode*>();
	}

	FText GetGraphDisplayName(const FString& InPath) const
	{
		if (OnGetGraphDisplayName.IsBound())
		{
			return OnGetGraphDisplayName.Execute(InPath);
		}
		return FText();
	}

	FText GetEventDisplayName(const FString& InPath) const
	{
		if (OnGetEventDisplayName.IsBound())
		{
			return OnGetEventDisplayName.Execute(InPath);
		}
		return FText();
	}
	
	FText GetGraphTooltip(const FString& InPath) const
	{
		if (OnGetGraphTooltip.IsBound())
		{
			return OnGetGraphTooltip.Execute(InPath);
		}
		return FText();
	}

	const FSlateBrush* GetGraphIcon(const FString& InPath) const
	{
		if (OnGetGraphIcon.IsBound())
		{
			return OnGetGraphIcon.Execute(InPath);
		}
		return nullptr;
	}

	void GraphClicked(const FString& InPath) const
	{
		if (OnGraphClicked.IsBound())
		{
			OnGraphClicked.Execute(InPath);
		}
	}

	void EventClicked(const FString& InPath) const
	{
		if (OnEventClicked.IsBound())
		{
			OnEventClicked.Execute(InPath);
		}
	}

	void GraphDoubleClicked(const FString& InPath) const
	{
		if (OnGraphDoubleClicked.IsBound())
		{
			OnGraphDoubleClicked.Execute(InPath);
		}
	}

	void EventDoubleClicked(const FString& InPath) const
	{
		if (OnEventDoubleClicked.IsBound())
		{
			OnEventDoubleClicked.Execute(InPath);
		}
	}

	void CreateGraph() const
	{
		if (OnCreateGraph.IsBound())
		{
			OnCreateGraph.Execute();
		}
	}

	void RenameGraph(const FString& InOldPath, const FString& InNewPath) const
	{
		if (OnRenameGraph.IsBound())
		{
			OnRenameGraph.Execute(InOldPath, InNewPath);
		}
	}

	bool CanRenameGraph(const FString& InOldPath, const FString& InNewPath, FText& OutErrorMessage) const
	{
		if (OnCanRenameGraph.IsBound())
		{
			return OnCanRenameGraph.Execute(InOldPath, InNewPath, OutErrorMessage);
		}
		return false;
	}

	void HandleSelectionChanged(TSharedPtr<FRigVMEditorGraphExplorerTreeElement> Selection, ESelectInfo::Type SelectInfo)
	{
		if(bSuspendSelectionDelegate)
		{
			return;
		}
		TGuardValue<bool> Guard(bSuspendSelectionDelegate, true);
		(void)OnSelectionChanged.ExecuteIfBound(Selection, SelectInfo);
	}

	TSharedPtr<SWidget> RequestContextMenu()
	{
		if (OnRequestContextMenu.IsBound())
		{
			return OnRequestContextMenu.Execute();
		}
		return nullptr;
	}

	bool HasContextMenu()
	{
		if (OnHasContextMenu.IsBound())
		{
			return OnHasContextMenu.Execute();
		}
		return false;
	}
	
private:

	bool bSuspendSelectionDelegate = false;

	friend class SRigVMEditorGraphExplorerTreeView;
};

class SRigVMEditorGraphExplorerItem  : public STableRow<TSharedPtr<FRigVMEditorGraphExplorerTreeElement>>
{
	DECLARE_DELEGATE_RetVal_OneParam(FReply, FOnAddClickedOnSection, const FRigVMExplorerElementKey&);
	
public:
	SLATE_BEGIN_ARGS(SRigVMEditorGraphExplorerItem)
	{}
		SLATE_EVENT( FOnAddClickedOnSection, OnAddClickedOnSection )
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs,
		const TSharedRef<STableViewBase>& InOwnerTable,
		TSharedRef<FRigVMEditorGraphExplorerTreeElement> InElement,
		TSharedPtr<SRigVMEditorGraphExplorerTreeView> InTreeView);

	TSharedRef<SWidget> CreateIconWidget(const FRigVMExplorerElementKey& Key);
	TSharedRef<SWidget> CreateTextSlotWidget(const FRigVMExplorerElementKey& Key, const FText& InHighlightText);
	FText GetDisplayText() const;
	FText GetItemTooltip() const;
	bool OnVerifyNameChanged(const FText& InText, FText& OutErrorMessage);
	void OnNameCommitted(const FText& InText, ETextCommit::Type InCommitType) const;
	FReply OnAddButtonClickedOnSection(TSharedRef<FRigVMEditorGraphExplorerTreeElement> InElement);
	
	private:
	
	TWeakPtr<FRigVMEditorGraphExplorerTreeElement> WeakExplorerElement;
	TSharedPtr<SInlineEditableTextBlock> InlineRenameWidget;
	FRigVMEditorGraphExplorerTreeDelegates Delegates;

	FOnAddClickedOnSection OnAddClickedOnSection;
};


/** An item in the tree */
class FRigVMEditorGraphExplorerTreeElement : public TSharedFromThis<FRigVMEditorGraphExplorerTreeElement>
{
public:
	FRigVMEditorGraphExplorerTreeElement(const FRigVMExplorerElementKey& InKey, TWeakPtr<SRigVMEditorGraphExplorerTreeView> InTreeView)
		: Key(InKey) {}

	FRigVMExplorerElementKey Key;
	TArray<TSharedPtr<FRigVMEditorGraphExplorerTreeElement>> Children;

	TSharedRef<ITableRow> MakeTreeRowWidget(const TSharedRef<STableViewBase>& InOwnerTable, TSharedRef<FRigVMEditorGraphExplorerTreeElement> InRigTreeElement, TSharedPtr<SRigVMEditorGraphExplorerTreeView> InTreeView);

	void RequestRename();

	/** Delegate for when the context menu requests a rename */
	DECLARE_DELEGATE(FOnRenameRequested);
	FOnRenameRequested OnRenameRequested;

};

class SRigVMEditorGraphExplorerTreeView : public STreeView<TSharedPtr<FRigVMEditorGraphExplorerTreeElement>>
{
public:

	SLATE_BEGIN_ARGS(SRigVMEditorGraphExplorerTreeView)
	{}
		SLATE_ARGUMENT(FRigVMEditorGraphExplorerTreeDelegates, RigTreeDelegates)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SRigVMEditorGraphExplorerTreeView() {}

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
	void RestoreSparseItemInfos(TSharedPtr<FRigVMEditorGraphExplorerTreeElement> ItemPtr)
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

	void RefreshTreeView(bool bRebuildContent = true);
	TSharedRef<ITableRow> MakeTableRowWidget(TSharedPtr<FRigVMEditorGraphExplorerTreeElement> InItem, const TSharedRef<STableViewBase>& OwnerTable);
	TSharedPtr< SWidget > CreateContextMenu();
	void SetExpansionRecursive(TSharedPtr<FRigVMEditorGraphExplorerTreeElement> InElement, bool bTowardsParent, bool bShouldBeExpanded);
	void HandleGetChildrenForTree(TSharedPtr<FRigVMEditorGraphExplorerTreeElement> InItem, TArray<TSharedPtr<FRigVMEditorGraphExplorerTreeElement>>& OutChildren);
	TArray<FRigVMExplorerElementKey> GetSelectedKeys() const;
	void SetSelection(TArray<FRigVMExplorerElementKey>& InSelectedKeys);
	TSharedPtr<FRigVMEditorGraphExplorerTreeElement> FindElement(const FRigVMExplorerElementKey& Key);
	
	const TArray<TSharedPtr<FRigVMEditorGraphExplorerTreeElement>>& GetRootElements() const { return RootElements; }
	FRigVMEditorGraphExplorerTreeDelegates& GetRigTreeDelegates() { return Delegates; }
	void OnItemClicked(TSharedPtr<FRigVMEditorGraphExplorerTreeElement> InElement);
	void OnItemDoubleClicked(TSharedPtr<FRigVMEditorGraphExplorerTreeElement> InElement);
	FReply OnAddButtonClickedOnSection(const FRigVMExplorerElementKey& InSectionKey);

private:

	/** A temporary snapshot of the SparseItemInfos in STreeView, used during RefreshTreeView() */
	TSparseItemMap OldSparseItemInfos;

	/** Backing array for tree view */
	TArray<TSharedPtr<FRigVMEditorGraphExplorerTreeElement>> RootElements;

	/** A map for looking up items based on their key */
	TMap<FRigVMExplorerElementKey, TSharedPtr<FRigVMEditorGraphExplorerTreeElement>> ElementMap;

	/** A map for looking up a parent based on their key */
	TMap<FRigVMExplorerElementKey, FRigVMExplorerElementKey> ParentMap;
	
	FRigVMEditorGraphExplorerTreeDelegates Delegates;

	FText FilterText;

	friend class SRigVMEditorGraphExplorer;
	friend class SRigVMEditorGraphExplorerItem;
};