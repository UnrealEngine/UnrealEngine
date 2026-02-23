// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowToolNode.h"

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

uint64 FDataflowToolNodeSnapshot::GetAllocatedSize() const
{
	return Data.GetAllocatedSize();
}

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FDataflowToolNode::FDataflowToolNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{}

FDataflowToolNodeSnapshot& FDataflowToolNode::AddSnapshot()
{
	constexpr int32 MaxNumberOfSnapshots = 5;
	if (Snapshots.Num() >= MaxNumberOfSnapshots)
	{
		Snapshots.RemoveAt(0);
	}
	FDataflowToolNodeSnapshot& NewSnapshot = Snapshots.AddDefaulted_GetRef();
	NewSnapshot.Name = TEXT("Tool Snapshot");
	return NewSnapshot;
}

bool FDataflowToolNode::RemoveSnapshot(int32 Index)
{
	if (Snapshots.IsValidIndex(Index))
	{
		Snapshots.RemoveAt(Index);
		return true;
	}
	return false;
}

void FDataflowToolNode::SwapSnapshots(TArray<FDataflowToolNodeSnapshot>& InOutSnapshots)
{
	Swap(InOutSnapshots, Snapshots);
}

TConstArrayView<FDataflowToolNodeSnapshot> FDataflowToolNode::GetSnapshots() const
{
	return Snapshots;
}

const FDataflowToolNodeSnapshot* FDataflowToolNode::GetLastSnapshot() const
{
	return Snapshots.IsEmpty() ? nullptr : &Snapshots.Last();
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