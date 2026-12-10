// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubobjectEditorTreeNode.h"

#include "Components/ActorComponent.h"
#include "Misc/AssertionMacros.h"
#include "SubobjectData.h"
#include "UObject/Class.h"

FSubobjectEditorTreeNode::FSubobjectEditorTreeNode(const FSubobjectDataHandle& SubobjectDataSource, bool InbIsSeperator /*= false*/)
	: DataHandle(SubobjectDataSource)
	, FilterFlags((uint8)EFilteredState::Unknown)
	, bIsSeperator(InbIsSeperator)
{
	check(IsValid());
}

FString FSubobjectEditorTreeNode::GetDisplayString() const
{
	FSubobjectData* Data = GetDataSource();
	return Data ? Data->GetDisplayString() : TEXT("Unknown");
}

bool FSubobjectEditorTreeNode::IsComponentNode() const
{
	FSubobjectData* Data = GetDataSource();
	return Data ? Data->IsComponent() : false;
}

bool FSubobjectEditorTreeNode::IsNativeComponent() const
{
	FSubobjectData* Data = GetDataSource();
	return Data ? Data->IsNativeComponent() : false;
}

bool FSubobjectEditorTreeNode::IsRootActorNode() const
{
	// If there is no parent node pointer then this has to be top of the tree
	return ParentNodePtr == nullptr;
}

FName FSubobjectEditorTreeNode::GetVariableName() const
{
	const FSubobjectData* const Data = GetDataSource();
	check(Data);
	return Data->GetVariableName();
}

bool FSubobjectEditorTreeNode::CanReparent() const
{
	const FSubobjectData* const Data = GetDataSource();
	check(Data);
	return Data->CanReparent();
}

const UActorComponent* FSubobjectEditorTreeNode::GetComponentTemplate() const
{
	const FSubobjectData* Data = GetDataSource();
	return Data ? Data->GetComponentTemplate() : nullptr;
}

const UObject* FSubobjectEditorTreeNode::GetObject(bool bEvenIfPendingKill /* = false */) const
{
	const FSubobjectData* Data = GetDataSource();
	return Data ? Data->GetObject() : nullptr;
}

FSubobjectData* FSubobjectEditorTreeNode::GetDataSource() const
{
	return DataHandle.GetSharedDataPtr().Get();
}

bool FSubobjectEditorTreeNode::IsChildSubtreeNode() const
{
	const FSubobjectData* Data = GetDataSource();
	return Data ? Data->IsChildActorSubtreeObject() : false;
}

bool FSubobjectEditorTreeNode::IsAttachedTo(FSubobjectEditorTreeNodePtrType InNodePtr) const
{
	FSubobjectEditorTreeNodePtrType TestParentPtr = ParentNodePtr;
	while (TestParentPtr.IsValid())
	{
		if (TestParentPtr == InNodePtr)
		{
			return true;
		}

		TestParentPtr = TestParentPtr->ParentNodePtr;
	}

	return false;
}

bool FSubobjectEditorTreeNode::IsDirectlyAttachedTo(FSubobjectEditorTreeNodePtrType InNodePtr) const
{
	return ParentNodePtr == InNodePtr;
}

bool FSubobjectEditorTreeNode::CanDelete() const
{
	if(const FSubobjectData* Data = GetDataSource())
	{
		return Data->CanDelete();
	}
	return false;
}

bool FSubobjectEditorTreeNode::CanRename() const
{
	if(const FSubobjectData* Data = GetDataSource())
	{
		return Data->CanRename();
	}
	return false;
}

void FSubobjectEditorTreeNode::AddChild(FSubobjectEditorTreeNodePtrType AttachToPtr)
{
	check(AttachToPtr->IsValid());

	// Ensure the node is not already parented elsewhere
	if (AttachToPtr->GetParent())
	{
		AttachToPtr->GetParent()->RemoveChild(AttachToPtr);
	}

	Children.AddUnique(AttachToPtr);
	AttachToPtr->ParentNodePtr = AsShared();
}

void FSubobjectEditorTreeNode::RemoveChild(FSubobjectEditorTreeNodePtrType InChildNodePtr)
{
	Children.Remove(InChildNodePtr);
	InChildNodePtr->ParentNodePtr.Reset();
}

FSubobjectEditorTreeNodePtrType FSubobjectEditorTreeNode::FindChild(const FSubobjectDataHandle& InHandle)
{
	for (const FSubobjectEditorTreeNodePtrType& Child : Children)
	{
		if (Child->GetDataHandle() == InHandle)
		{
			return Child;
		}
	}
	return FSubobjectEditorTreeNodePtrType();
}

bool FSubobjectEditorTreeNode::IsFlaggedForFiltration() const
{
	return FilterFlags != EFilteredState::Unknown ? (FilterFlags & EFilteredState::FilteredInMask) == 0 : false;
}

void FSubobjectEditorTreeNode::SetCachedFilterState(bool bMatchesFilter, bool bUpdateParent)
{
	bool bFlagsChanged = false;
	if ((FilterFlags & EFilteredState::Unknown) == EFilteredState::Unknown)
	{
		FilterFlags = 0x00;
		bFlagsChanged = true;
	}

	if (bMatchesFilter)
	{
		bFlagsChanged |= (FilterFlags & EFilteredState::MatchesFilter) == 0;
		FilterFlags |= EFilteredState::MatchesFilter;
	}
	else
	{
		bFlagsChanged |= (FilterFlags & EFilteredState::MatchesFilter) != 0;
		FilterFlags &= ~EFilteredState::MatchesFilter;
	}

	const bool bHadChildMatch = (FilterFlags & EFilteredState::ChildMatches) != 0;

	// refresh the cached child state (don't update the parent, we'll do that below if it's needed)
	RefreshCachedChildFilterState(/*bUpdateParent =*/false);

	bFlagsChanged |= bHadChildMatch != ((FilterFlags & EFilteredState::ChildMatches) != 0);
	if (bUpdateParent && bFlagsChanged)
	{
		ApplyFilteredStateToParent();
	}
}

void FSubobjectEditorTreeNode::ApplyFilteredStateToParent()
{
	FSubobjectEditorTreeNode* Child = this;
	while (Child->ParentNodePtr.IsValid())
	{
		FSubobjectEditorTreeNode* Parent = Child->ParentNodePtr.Get();

		if (!IsFlaggedForFiltration())
		{
			if ((Parent->FilterFlags & EFilteredState::ChildMatches) == 0)
			{
				Parent->FilterFlags |= EFilteredState::ChildMatches;
			}
			else
			{
				// all parents from here on up should have the flag
				break;
			}
		}
		// have to see if this was the only child contributing to this flag
		else if (Parent->FilterFlags & EFilteredState::ChildMatches)
		{
			Parent->FilterFlags &= ~EFilteredState::ChildMatches;
			for (const FSubobjectEditorTreeNodePtrType& Sibling : Parent->Children)
			{
				if (Sibling.Get() == Child)
				{
					continue;
				}

				if (Sibling->FilterFlags & EFilteredState::FilteredInMask)
				{
					Parent->FilterFlags |= EFilteredState::ChildMatches;
					break;
				}
			}

			if (Parent->FilterFlags & EFilteredState::ChildMatches)
			{
				// another child added the flag back
				break;
			}
		}
		Child = Parent;
	}
}

void FSubobjectEditorTreeNode::RefreshCachedChildFilterState(bool bUpdateParent)
{
	const bool bContainedMatch = !IsFlaggedForFiltration();

	FilterFlags &= ~EFilteredState::ChildMatches;
	for (FSubobjectEditorTreeNodePtrType Child : Children)
	{
		// Separator nodes should not contribute to child matches for the parent nodes
		if (Child->IsSeperator())
		{
			continue;
		}

		if (!Child->IsFlaggedForFiltration())
		{
			FilterFlags |= EFilteredState::ChildMatches;
			break;
		}
	}
	const bool bContainsMatch = !IsFlaggedForFiltration();

	const bool bStateChange = bContainedMatch != bContainsMatch;
	if (bUpdateParent && bStateChange)
	{
		ApplyFilteredStateToParent();
	}
}

bool FSubobjectEditorTreeNode::RefreshFilteredState(const UClass* InFilterType, const TArray<FString>& InFilterTerms, bool bRecursive)
{
	bool bHasAnyVisibleChildren = false;
	if (bRecursive)
	{
		for (FSubobjectEditorTreeNodePtrType Child : GetChildren())
		{
			bHasAnyVisibleChildren |= Child->RefreshFilteredState(InFilterType, InFilterTerms, bRecursive);
		}
	}

	// Don't check a root actor node - it doesn't have a valid variable name. Let it recache based on children and hide itself based on their filter states.
	if (IsRootActorNode())
	{
		SetCachedFilterState(bHasAnyVisibleChildren, /*bUpdateParent =*/!bRecursive);
		return bHasAnyVisibleChildren;
	}

	bool bIsFilteredOut = InFilterType && !MatchesFilterType(InFilterType);
	if (!bIsFilteredOut && !IsSeperator())
	{
		FString DisplayStr = GetDisplayString();
		for (const FString& FilterTerm : InFilterTerms)
		{
			if (!DisplayStr.Contains(FilterTerm))
			{
				bIsFilteredOut = true;
			}
		}
	}

	// if we're not recursing, then assume this is for a new node and we need to update the parent
	// otherwise, assume the parent was hit as part of the recursion
	const bool bUpdateParent = !bRecursive;
	SetCachedFilterState(!bIsFilteredOut, bUpdateParent);
	return !bIsFilteredOut;
}

bool FSubobjectEditorTreeNode::MatchesFilterType(const UClass* InFilterType) const
{
	if(IsComponentNode())
	{
		if (const UActorComponent* ComponentObject = GetComponentTemplate())
		{
			const UClass* ComponentClass = ComponentObject->GetClass();
			check(ComponentClass);

			if (ComponentClass->IsChildOf(InFilterType))
			{
				return true;
			}
		}
		return false;
	}

	// All other nodes will pass the type filter by default.
	return true;
}

void FSubobjectEditorTreeNode::SetOngoingCreateTransaction(TUniquePtr<FScopedTransaction> InTransaction)
{
	OngoingCreateTransaction = MoveTemp(InTransaction);
}

void FSubobjectEditorTreeNode::CloseOngoingCreateTransaction()
{
	OngoingCreateTransaction.Reset();
}

void FSubobjectEditorTreeNode::ForEachNodeImpl(TFunctionRef<void(FSubobjectEditorTreeNode& Data)> Ftor)
{
	for(const FSubobjectEditorTreeNodePtrType& Child : Children)
	{
		Child->ForEachNodeImpl(Ftor);
	}

	Ftor(*this);
}

void FSubobjectEditorTreeNode::DisposeUnsafe()
{
	if(FSubobjectData* Data = GetDataSource())
	{
		Data->DisposeUnsafe();
	}
	ParentNodePtr = FSubobjectEditorTreeNodePtrType();
}
