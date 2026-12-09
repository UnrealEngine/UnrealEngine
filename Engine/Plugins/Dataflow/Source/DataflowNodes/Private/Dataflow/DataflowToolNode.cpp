// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/DataflowToolNode.h"

#include "Dataflow/DataflowInstance.h"
#include "Dataflow/DataflowObject.h"
#include "Dataflow/DataflowObjectInterface.h"

#define LOCTEXT_NAMESPACE "DataflowToolNode"

namespace DataflowToolNode::Private
{
	static const FName SnapshotsPropertyName("Snapshots");

	FDataflowToolNode* GetDataflowToolNode(IDataflowInstanceInterface* Interface, const FGuid& NodeGuid)
	{
		using namespace UE::Dataflow;
		if (UDataflow* DataflowAsset = Interface->GetDataflowInstance().GetDataflowAsset())
		{
			if (DataflowAsset->GetDataflow())
			{
				if (FGraph::FNodeSharedPtr Node = DataflowAsset->GetDataflow()->FindBaseNode(NodeGuid))
				{
					return Node->AsType<FDataflowToolNode>();
				}
			}
		}
		return nullptr;
	}

	bool IsDataflowToolNode(IDataflowInstanceInterface* Interface, const FGuid& NodeGuid)
	{
		return (GetDataflowToolNode(Interface, NodeGuid) != nullptr);
	}

	void InvalidateDataflowToolNode(IDataflowInstanceInterface* Interface, const FGuid& NodeGuid)
	{
		if (FDataflowToolNode* Node = GetDataflowToolNode(Interface, NodeGuid))
		{
			Node->Invalidate();
		}
	}

	IDataflowInstanceInterface* GetDataflowInstanceInterfaceFromContext(const UE::Dataflow::FContext& Context)
	{
		using namespace UE::Dataflow;
		if (const FEngineContext* EngineContext = Context.AsType<FEngineContext>())
		{
			if (UObject* BoundAsset = EngineContext->GetBoundAsset())
			{
				return InstanceUtils::GetDataflowInterfaceFromObject(BoundAsset);
			}
		}
		return nullptr;
	}

	FDataflowToolNodeSnapshotSet* GetSnapshotSetOverrideFromDataflowInstanceInterface(IDataflowInstanceInterface* Interface, const FGuid& NodeGuid, bool bAddIfMissing)
	{
		using namespace UE::Dataflow;
		if (IsDataflowToolNode(Interface, NodeGuid))
		{
			FInstancedPropertyBag* NodePropertyOverrides = bAddIfMissing
				? &Interface->GetDataflowInstance().GetOrAddOverriddenProperties(NodeGuid)
				: Interface->GetDataflowInstance().FindOverriddenProperties(NodeGuid);
			if (NodePropertyOverrides)
			{
				const FPropertyBagPropertyDesc* PropertyDesc = NodePropertyOverrides->FindPropertyDescByName(SnapshotsPropertyName);
				if (PropertyDesc == nullptr && bAddIfMissing)
				{
					NodePropertyOverrides->AddProperty(SnapshotsPropertyName, EPropertyBagPropertyType::Struct, FDataflowToolNodeSnapshotSet::StaticStruct());
					PropertyDesc = NodePropertyOverrides->FindPropertyDescByName(SnapshotsPropertyName);
				}
				if (PropertyDesc)
				{
					TValueOrError<FDataflowToolNodeSnapshotSet*, EPropertyBagResult> ValueOrError = NodePropertyOverrides->GetValueStruct<FDataflowToolNodeSnapshotSet>(*PropertyDesc);
					if (ValueOrError.HasValue())
					{
						return ValueOrError.GetValue();
					}
				}
			}
		}
		return nullptr;
	}

	FDataflowToolNodeSnapshotSet* GetSnapshotSetOverrideFromContext(const UE::Dataflow::FContext& Context, const FGuid& NodeGuid, bool bAddIfMissing)
	{
		using namespace UE::Dataflow;
		if (IDataflowInstanceInterface* Interface = GetDataflowInstanceInterfaceFromContext(Context))
		{
			return GetSnapshotSetOverrideFromDataflowInstanceInterface(Interface, NodeGuid, bAddIfMissing);
		}
		return nullptr;
	}

	bool ClearSnapshotSetOverrideFromDataflowInstanceInterface(IDataflowInstanceInterface* Interface, const FGuid& NodeGuid)
	{
		using namespace UE::Dataflow;
		if (IsDataflowToolNode(Interface, NodeGuid))
		{
			if (FInstancedPropertyBag* NodePropertyOverrides = Interface->GetDataflowInstance().FindOverriddenProperties(NodeGuid))
			{
				return (NodePropertyOverrides->RemovePropertyByName(SnapshotsPropertyName) == EPropertyBagAlterationResult::Success);
			}
		}
		return false;
	}

	bool HasSnapshotSetOverrideFromDataflowInstanceInterface(IDataflowInstanceInterface* Interface, const FGuid& NodeGuid)
	{
		using namespace UE::Dataflow;
		if (IsDataflowToolNode(Interface, NodeGuid))
		{
			if (FInstancedPropertyBag* NodePropertyOverrides = Interface->GetDataflowInstance().FindOverriddenProperties(NodeGuid))
			{
				const FPropertyBagPropertyDesc* PropertyDesc = NodePropertyOverrides->FindPropertyDescByName(SnapshotsPropertyName);
				return (PropertyDesc != nullptr);
			}
		}
		return false;
	}
}

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

uint64 FDataflowToolNodeSnapshot::GetAllocatedSize() const
{
	return Data.GetAllocatedSize();
}

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

void FDataflowToolNodeSnapshotSet::NotifyChanged()
{
	if (OnSnapshotSetChanged.IsBound())
	{
		OnSnapshotSetChanged.Broadcast(*this);
	}
}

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

void FDataflowToolNodeSnapshotSet::SetActiveSnapshot(int32 ActiveIndex, bool bNotify)
{
	if (Snapshots.IsValidIndex(ActiveIndex))
	{
		if (ActiveSnapshot != ActiveIndex)
		{
			ActiveSnapshot = ActiveIndex;
			if (bNotify)
			{
				NotifyChanged();
			}
		}
	}
}

bool FDataflowToolNodeSnapshotSet::IsActiveSnapshot(int32 SnapshotIndex) const
{
	return (ActiveSnapshot != INDEX_NONE && ActiveSnapshot == SnapshotIndex);
}

FDataflowToolNodeSnapshot& FDataflowToolNodeSnapshotSet::AddSnapshot(bool bNotify)
{
	// if all snapshots are lock we will exceed this number 
	constexpr int32 MaxDesiredNumberOfSnapshots = 5;
	if (Snapshots.Num() >= MaxDesiredNumberOfSnapshots)
	{
		RemoveSnapshot(FindOldestUnlockedSnapShot(), /*bNotify*/false);
	}
	FDataflowToolNodeSnapshot& NewSnapshot = Snapshots.Emplace_GetRef(FDateTime::Now());
	NewSnapshot.Name = TEXT("Tool Snapshot");
	ActiveSnapshot = (Snapshots.Num() - 1);
	if (bNotify)
	{
		NotifyChanged();
	}
	return NewSnapshot;
}

bool FDataflowToolNodeSnapshotSet::RemoveSnapshot(int32 Index, bool bNotify)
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
		if (bNotify)
		{
			NotifyChanged();
		}
		return true;
	}
	return false;
}

void FDataflowToolNodeSnapshotSet::ClearSnapshots(bool bNotify)
{
	if (!Snapshots.IsEmpty())
	{
		Snapshots.Reset();
		ActiveSnapshot = INDEX_NONE;
		if (bNotify)
		{
			NotifyChanged();
		}
	}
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

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/*static*/ const FName FDataflowToolNode::StaticTypeName = FName(TEXT("FDataflowToolNode"));

FDataflowToolNode::FDataflowToolNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterNotifyChanged();
}

FDataflowToolNode::~FDataflowToolNode()
{
	UnregisterNotifyChanged();
}

/*static*/ FName FDataflowToolNode::StaticType()
{ 
	return FDataflowToolNode::StaticTypeName;
}

bool FDataflowToolNode::IsA(FName InType) const
{
	return InType == StaticType() || Super::IsA(InType);
}

void FDataflowToolNode::SerializeCopyPasteExtras(FArchive& Ar)
{
	// SerializeItem walks the struct's tagged properties, which routes FManagedArrayCollection::Data through its binary FArchive Serialize
	FDataflowToolNodeSnapshotSet::StaticStruct()->SerializeItem(Ar, &Snapshots, /*Defaults=*/nullptr);
}

void FDataflowToolNode::RegisterNotifyChanged()
{
	UnregisterNotifyChanged();
	OnNotifyChangedHandle = Snapshots.OnSnapshotSetChanged.AddRaw(this, &FDataflowToolNode::OnSnapshotSetChanged);
}

void FDataflowToolNode::UnregisterNotifyChanged()
{
	if (OnNotifyChangedHandle.IsValid())
	{
		Snapshots.OnSnapshotSetChanged.Remove(OnNotifyChangedHandle);
	}
}

void FDataflowToolNode::OnSnapshotSetChanged(FDataflowToolNodeSnapshotSet& Set)
{
	Invalidate();
}

/*static*/ void FDataflowToolNode::ClearSnapshotOverrides(UObject* BoundAsset, const FGuid& NodeGuid)
{
	if (IDataflowInstanceInterface* Interface = UE::Dataflow::InstanceUtils::GetDataflowInterfaceFromObject(BoundAsset))
	{
		DataflowToolNode::Private::ClearSnapshotSetOverrideFromDataflowInstanceInterface(Interface, NodeGuid);
		DataflowToolNode::Private::InvalidateDataflowToolNode(Interface, NodeGuid);
	}
}

/*static*/ void FDataflowToolNode::AddSnapshotOverrides(UObject* BoundAsset, const FGuid& NodeGuid)
{
	if (IDataflowInstanceInterface* Interface = UE::Dataflow::InstanceUtils::GetDataflowInterfaceFromObject(BoundAsset))
	{
		FDataflowToolNodeSnapshotSet* SnapshotSet = DataflowToolNode::Private::GetSnapshotSetOverrideFromDataflowInstanceInterface(Interface, NodeGuid, /*bAddIfMissing*/true);
		if (SnapshotSet && SnapshotSet->GetSnapshots().Num() == 0)
		{
			// empty snapshot set , make sure we copy the existing ones
			if (const FDataflowToolNode* ToolNode = DataflowToolNode::Private::GetDataflowToolNode(Interface, NodeGuid))
			{
				*SnapshotSet = ToolNode->Snapshots;
			}
		}
		DataflowToolNode::Private::InvalidateDataflowToolNode(Interface, NodeGuid);
	}
}

/*static*/ FDataflowToolNodeSnapshotSet* FDataflowToolNode::GetSnapshotOverrides(UObject* BoundAsset, const FGuid& NodeGuid)
{
	if (IDataflowInstanceInterface* Interface = UE::Dataflow::InstanceUtils::GetDataflowInterfaceFromObject(BoundAsset))
	{
		return DataflowToolNode::Private::GetSnapshotSetOverrideFromDataflowInstanceInterface(Interface, NodeGuid, /*bAddIfMissing*/false);
	}
	return nullptr;
}

/*static*/ bool FDataflowToolNode::IsSnapshotOverridesSupported(UObject* BoundAsset, const FGuid& NodeGuid)
{
	if (IDataflowInstanceInterface* Interface = UE::Dataflow::InstanceUtils::GetDataflowInterfaceFromObject(BoundAsset))
	{
		return DataflowToolNode::Private::IsDataflowToolNode(Interface, NodeGuid);
	}
	return false;
}

/*static*/ void FDataflowToolNode::InvalidateNode(UObject* BoundAsset, const FGuid& NodeGuid)
{
	if (IDataflowInstanceInterface* Interface = UE::Dataflow::InstanceUtils::GetDataflowInterfaceFromObject(BoundAsset))
	{
		DataflowToolNode::Private::InvalidateDataflowToolNode(Interface, NodeGuid);
	}
}

/*static*/ FDataflowToolNodeSnapshotSet* FDataflowToolNode::GetNodeOwnedSnapshots(UObject* BoundAsset, const FGuid& NodeGuid)
{
	if (IDataflowInstanceInterface* Interface = UE::Dataflow::InstanceUtils::GetDataflowInterfaceFromObject(BoundAsset))
	{
		if (FDataflowToolNode* Node = DataflowToolNode::Private::GetDataflowToolNode(Interface, NodeGuid))
		{
			return &Node->Snapshots;
		}
	}
	return nullptr;
}

bool FDataflowToolNode::HasPropertyOverride(const UE::Dataflow::FContext& Context) const
{
	if (const UE::Dataflow::FEngineContext* EngineContext = Context.AsType<UE::Dataflow::FEngineContext>())
	{
		return FDataflowToolNode::GetSnapshotOverrides(EngineContext->GetBoundAsset(), GetGuid()) != nullptr;
	}
	return false;
}

FDataflowToolNodeSnapshot& FDataflowToolNode::AddSnapshot(UE::Dataflow::FContext& Context)
{
	// Notify so editor-side subscribers (e.g. SDataflowSnapshotPanel) refresh while a tool is
	// actively capturing snapshots. Without this, the snapshot set is mutated silently and the
	// panel only re-syncs on the next selection / rebuild.
	return GetMutableSnapshotSet(Context).AddSnapshot(/*bNotify*/true);
}

bool FDataflowToolNode::RemoveSnapshot(UE::Dataflow::FContext& Context, int32 Index)
{
	return GetMutableSnapshotSet(Context).RemoveSnapshot(Index, /*bNotify*/true);
}

const FDataflowToolNodeSnapshotSet& FDataflowToolNode::GetSnapshotSet(const UE::Dataflow::FContext& Context) const
{
	if (const FDataflowToolNodeSnapshotSet* SnapshotSet = DataflowToolNode::Private::GetSnapshotSetOverrideFromContext(Context, GetGuid(), /*bAddIfMissing*/false))
	{
		return *SnapshotSet;
	}
	return Snapshots;
}

FDataflowToolNodeSnapshotSet& FDataflowToolNode::GetMutableSnapshotSet(const UE::Dataflow::FContext& Context)
{
	if (FDataflowToolNodeSnapshotSet* SnapshotSet = DataflowToolNode::Private::GetSnapshotSetOverrideFromContext(Context, GetGuid(), /*bAddIfMissing*/false))
	{
		return *SnapshotSet;
	}
	return Snapshots;
}

TConstArrayView<FDataflowToolNodeSnapshot> FDataflowToolNode::GetSnapshots(const UE::Dataflow::FContext& Context) const
{
	return GetSnapshotSet(Context).GetSnapshots();
}

const FDataflowToolNodeSnapshot* FDataflowToolNode::GetActiveSnapshot(const UE::Dataflow::FContext& Context) const
{
	return GetSnapshotSet(Context).GetActiveSnapshot();
}

//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FDataflowToolNode::FSnapshotToolChange::FSnapshotToolChange::FSnapshotToolChange(FDataflowToolNode& Node, TSharedPtr<UE::Dataflow::FContext> Context)
	: WeakNode(StaticCastWeakPtr<FDataflowToolNode>(Node.AsWeak()))
	, WeakContext(Context.ToWeakPtr())
	, SavedSnapshots(Context ? Node.GetSnapshotSet(*Context) : Node.Snapshots)
	, bWasOverride(Context
		? (DataflowToolNode::Private::GetSnapshotSetOverrideFromContext(*Context, Node.GetGuid(), /*bAddIfMissing*/false) != nullptr)
		: false)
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
	TSharedPtr<UE::Dataflow::FContext> Context = WeakContext.Pin();
	if (!Context)
	{
		UE_LOGF(LogChaosDataflow, Warning, "DataflowEditor - Tool Snapshot Undo|Redo - Null context, ignoring command");
		return;
	}

	// Re-resolve to the SAME storage the change originated from. If it was override storage
	// and the user cleared the override in between, recreate the empty slot so SavedSnapshots
	// go back where they belong instead of bleeding into node-owned Snapshots.
	FDataflowToolNodeSnapshotSet* Target = bWasOverride
		? DataflowToolNode::Private::GetSnapshotSetOverrideFromContext(*Context, Node.GetGuid(), /*bAddIfMissing*/true)
		: &Node.Snapshots;

	if (!Target)
	{
		// Only reachable when bWasOverride and the interface itself is gone (bound asset destroyed).
		UE_LOGF(LogChaosDataflow, Warning, "DataflowEditor - Tool Snapshot Undo|Redo - Override storage unreachable, skipping");
		return;
	}

	Node.UnregisterNotifyChanged();
	Swap(*Target, SavedSnapshots);
	Node.RegisterNotifyChanged();
	Node.Invalidate();
}

#undef LOCTEXT_NAMESPACE
