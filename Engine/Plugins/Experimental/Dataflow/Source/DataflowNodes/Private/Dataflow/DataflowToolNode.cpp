// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowToolNode.h"

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

uint64 FDataflowToolNodeSnapshot::GetAllocatedSize() const
{
	return Data.GetAllocatedSize();
}

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TConstArrayView<FDataflowToolNodeSnapshot> FDataflowToolNodeSnapshotSet::GetSnapshots() const
{
	return Snapshots;
}

const FDataflowToolNodeSnapshot* FDataflowToolNodeSnapshotSet::GetActiveSnapshot() const
{
	if (Snapshots.IsValidIndex(ActiveSnapshot))
	{
		return &Snapshots[ActiveSnapshot];
	}
	return nullptr;
	
}

void FDataflowToolNodeSnapshotSet::SetActiveSnapshot(int32 ActiveIndex)
{
	if (Snapshots.IsValidIndex(ActiveIndex))
	{
		ActiveSnapshot = ActiveIndex;
	}
}

FDataflowToolNodeSnapshot& FDataflowToolNodeSnapshotSet::AddSnapshot()
{
	// if all snapshots are lock we will exceed this number 
	constexpr int32 MaxDesiredNumberOfSnapshots = 5;
	if (Snapshots.Num() >= MaxDesiredNumberOfSnapshots)
	{
		RemoveSnapshot(FindOldestUnlockedSnapShot());
	}
	FDataflowToolNodeSnapshot& NewSnapshot = Snapshots.AddDefaulted_GetRef();
	NewSnapshot.Name = TEXT("Tool Snapshot");
	ActiveSnapshot = (Snapshots.Num() - 1);
	return NewSnapshot;
}

bool FDataflowToolNodeSnapshotSet::RemoveSnapshot(int32 Index)
{
	if (Snapshots.IsValidIndex(Index))
	{
		Snapshots.RemoveAt(Index);
		if (ActiveSnapshot == Index)
		{
			ActiveSnapshot = Snapshots.IsEmpty() ? INDEX_NONE : (Snapshots.Num() - 1);
		}
		else if (ActiveSnapshot > Index)
		{
			ActiveSnapshot = ActiveSnapshot - 1;
		}

		return true;
	}
	return false;
}

int32 FDataflowToolNodeSnapshotSet::FindOldestUnlockedSnapShot()
{
	int32 OldestSnapshotIndex = INDEX_NONE;
	FDateTime OldestSnapshotDate = FDateTime::MaxValue();
	const int32 NumSnapShots = Snapshots.Num();
	for (int32 Index = 0; Index < NumSnapShots; ++Index)
	{
		const FDataflowToolNodeSnapshot& Snapshot = Snapshots[Index];
		if (Snapshot.GetDate() < OldestSnapshotDate && !Snapshot.IsLocked())
		{
			OldestSnapshotIndex = Index;
			OldestSnapshotDate = Snapshot.GetDate();
		}
	}
	return OldestSnapshotIndex;
}

void FDataflowToolNodeSnapshotSet::SwapSnapshots(TArray<FDataflowToolNodeSnapshot>& InOutSnapshots)
{
	Swap(InOutSnapshots, Snapshots);
}

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FDataflowToolNode::FDataflowToolNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{}

FDataflowToolNodeSnapshot& FDataflowToolNode::AddSnapshot()
{
	return Snapshots.AddSnapshot();
}

bool FDataflowToolNode::RemoveSnapshot(int32 Index)
{
	return Snapshots.RemoveSnapshot(Index);
}

void FDataflowToolNode::SwapSnapshots(TArray<FDataflowToolNodeSnapshot>& InOutSnapshots)
{
	Snapshots.SwapSnapshots(InOutSnapshots);
}

TConstArrayView<FDataflowToolNodeSnapshot> FDataflowToolNode::GetSnapshots() const
{
	return Snapshots.GetSnapshots();
}

const FDataflowToolNodeSnapshot* FDataflowToolNode::GetActiveSnapshot() const
{
	return Snapshots.GetActiveSnapshot();
}

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FDataflowToolNode::FSnapshotToolChange::FSnapshotToolChange::FSnapshotToolChange(FDataflowToolNode& Node)
	: WeakNode(StaticCastWeakPtr<FDataflowToolNode>(Node.AsWeak()))
	, SavedSnapshots(Node.GetSnapshots())
{}

FString FDataflowToolNode::FSnapshotToolChange::ToString() const
{
	return TEXT("FDataflowToolNode::FSnapshotToolChange");
}

void FDataflowToolNode::FSnapshotToolChange::Apply(UObject* Object)
{
	if (TSharedPtr<FDataflowToolNode> Node = WeakNode.Pin())
	{
		SwapApplyRevert(Object, *Node);
	}
}

void FDataflowToolNode::FSnapshotToolChange::Revert(UObject* Object)
{
	if (TSharedPtr<FDataflowToolNode> Node = WeakNode.Pin())
	{
		SwapApplyRevert(Object, *Node);
	}
}

void FDataflowToolNode::FSnapshotToolChange::SwapApplyRevert(UObject* Object, FDataflowToolNode& Node)
{
	Node.SwapSnapshots(SavedSnapshots);
	Node.Invalidate();
}