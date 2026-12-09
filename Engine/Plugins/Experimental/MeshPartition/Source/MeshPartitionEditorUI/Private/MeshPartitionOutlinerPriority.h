// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Columns/LayerOutlinerColumns.h"
#include "Containers/Array.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "MeshPartitionCluster.h"
#include "MeshPartitionClusterRegistry.h"
#include "MeshPartitionModifierComponent.h"
#include "MeshPartitionOutlinerHierarchy.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"

/**
 * Helper methods for the sub-priorities that order rows within a mesh partition outliner grouping row.
 *
 * A layer orders its standalone modifiers and clusters by sub-priority, and a cluster orders its members the same way; highest is topmost.
 * A cluster's sub-priority lives on the cluster actor, so it can only be written while the cluster is loaded.
 */
namespace UE::MeshPartition::OutlinerPriority
{
/** Minimum gap each moved row needs when it has to fit between two rows that keep their sub-priorities. */
inline constexpr double MinSubPriorityGap = 1e-6;

/** Sorting info for a Mesh Partition Outliner row. */
struct FRowSortInfo
{
	double SubPriority = 0.0;
	uint32 SortKey = 0;

	/** Descending sub-priority, then descending sort key, to match the outliner's top-to-bottom order. */
	bool operator<(const FRowSortInfo& Other) const
	{
		if (SubPriority != Other.SubPriority)
		{
			return SubPriority > Other.SubPriority;
		}
		return SortKey > Other.SortKey;
	}
};

/** A Mesh Partition Outliner row handle, with sorting info. */
struct FSortableRow : public FRowSortInfo
{
	Editor::DataStorage::RowHandle Row = Editor::DataStorage::InvalidRowHandle;
};

/** A row with associated modifier or loaded cluster, whichever holds its sub-priority. */
struct FPriorityEntry
{
	UModifierComponent* Modifier = nullptr;
	AMeshPartitionCluster* Cluster = nullptr;
	Editor::DataStorage::RowHandle Row = Editor::DataStorage::InvalidRowHandle;
};

enum class EPriorityEntryResult
{
	Ok,
	/** Neither a modifier nor a cluster row, so there is no sub-priority to assign. */
	NotAnEntry,
	/** A cluster row whose actor isn't loaded, so its sub-priority can't be written. */
	ClusterNotLoaded
};

inline UModifierComponent* GetModifier(const Editor::DataStorage::ICoreProvider& InDataStorage, Editor::DataStorage::RowHandle InRow)
{
	const FTypedElementUObjectColumn* const ObjectColumn = InDataStorage.GetColumn<FTypedElementUObjectColumn>(InRow);
	return ObjectColumn ? Cast<UModifierComponent>(ObjectColumn->Object) : nullptr;
}

inline uint32 GetSortKey(const Editor::DataStorage::ICoreProvider& InDataStorage, Editor::DataStorage::RowHandle InRow)
{
	const FMegaMeshModifierSortColumn* const SortColumn = InDataStorage.GetColumn<FMegaMeshModifierSortColumn>(InRow);
	return SortColumn ? SortColumn->SortKey : 0;
}

/** @return The sub-priority a row sorts by inside its group. Unset for a row that has none. */
inline TOptional<double> GetRowSubPriority(const Editor::DataStorage::ICoreProvider& InDataStorage, Editor::DataStorage::RowHandle InRow)
{
	if (const UModifierComponent* const Modifier = GetModifier(InDataStorage, InRow))
	{
		return Modifier->GetPriority();
	}
	if (const FMeshPartitionClusterRowColumn* const ClusterColumn = InDataStorage.GetColumn<FMeshPartitionClusterRowColumn>(InRow))
	{
		return ClusterColumn->SubPriority;
	}
	return {};
}

/** @return InGroupRow's children in table order (descending priority). */
inline TArray<FSortableRow> CollectOrderedChildren(const Editor::DataStorage::ICoreProvider& InDataStorage, Editor::DataStorage::RowHandle InGroupRow)
{
	using namespace Editor::DataStorage;

	TArray<FSortableRow> Children;

	const FMegaMeshRowParentColumn* const GroupColumn = InDataStorage.GetColumn<FMegaMeshRowParentColumn>(InGroupRow);
	if (GroupColumn == nullptr)
	{
		return Children;
	}

	Children.Reserve(GroupColumn->ChildrenSet.Num());
	for (const TPair<RowHandle, int32>& Child : GroupColumn->ChildrenSet)
	{
		// Guard against a stale ChildrenSet entry by checking the child's own half of the parent link.
		const FMegaMeshRowParentColumn* const ChildParentColumn = InDataStorage.GetColumn<FMegaMeshRowParentColumn>(Child.Key);
		if (ChildParentColumn == nullptr || ChildParentColumn->Parent != InGroupRow)
		{
			continue;
		}

		if (const TOptional<double> SubPriority = GetRowSubPriority(InDataStorage, Child.Key))
		{
			FSortableRow& Ordered = Children.AddDefaulted_GetRef();
			Ordered.SubPriority = SubPriority.GetValue();
			Ordered.SortKey = GetSortKey(InDataStorage, Child.Key);
			Ordered.Row = Child.Key;
		}
	}

	Children.Sort();
	return Children;
}

/** Fills OutEntry from a modifier or cluster row. */
inline EPriorityEntryResult MakePriorityEntry(const Editor::DataStorage::ICoreProvider& InDataStorage, Editor::DataStorage::RowHandle InRow, FPriorityEntry& OutEntry)
{
	OutEntry.Row = InRow;

	if (OutlinerHierarchy::IsClusterRow(InDataStorage, InRow))
	{
		OutEntry.Cluster = OutlinerHierarchy::GetLoadedCluster(InDataStorage, InRow);
		return OutEntry.Cluster ? EPriorityEntryResult::Ok : EPriorityEntryResult::ClusterNotLoaded;
	}

	OutEntry.Modifier = GetModifier(InDataStorage, InRow);
	return OutEntry.Modifier ? EPriorityEntryResult::Ok : EPriorityEntryResult::NotAnEntry;
}

inline double GetSubPriority(const FPriorityEntry& InEntry)
{
	check(InEntry.Cluster != nullptr || InEntry.Modifier != nullptr);
	return InEntry.Cluster ? InEntry.Cluster->GetSubPriority() : InEntry.Modifier->GetPriority();
}

/** Writes InSubPriority, and InPriorityLayer when set, to the entry's modifier or cluster and notifies it so its rows refresh. Runs inside the caller's transaction. */
inline void WritePriorityEntry(Editor::DataStorage::ICoreProvider& InDataStorage, const FPriorityEntry& InEntry, double InSubPriority,
	const TOptional<FName>& InPriorityLayer = {})
{
	check(InEntry.Cluster != nullptr || InEntry.Modifier != nullptr);

	if (InEntry.Cluster != nullptr)
	{
		InEntry.Cluster->Modify();
		if (InPriorityLayer.IsSet() && InEntry.Cluster->GetPriorityLayer() != InPriorityLayer.GetValue())
		{
			InEntry.Cluster->SetPriorityLayer(InPriorityLayer.GetValue());
		}
		InEntry.Cluster->SetSubPriority(InSubPriority);

		// The setters don't notify. This re-resolves the cluster's members and refreshes their rows.
		FClusterRegistry::OnClusterResolutionChanged.Broadcast(*InEntry.Cluster);
	}
	else
	{
		InEntry.Modifier->Modify();
		if (InPriorityLayer.IsSet() && InEntry.Modifier->GetPriorityLayer() != InPriorityLayer.GetValue())
		{
			InEntry.Modifier->SetPriorityLayer(InPriorityLayer.GetValue());
		}
		InEntry.Modifier->SetPriority(InSubPriority);

		InDataStorage.AddColumns<FTypedElementSyncFromWorldTag>(InEntry.Row);
		InEntry.Modifier->OnChanged(InEntry.Modifier->ComputeBounds(), EChangeType::StateChange);
	}
}
} // namespace UE::MeshPartition::OutlinerPriority
