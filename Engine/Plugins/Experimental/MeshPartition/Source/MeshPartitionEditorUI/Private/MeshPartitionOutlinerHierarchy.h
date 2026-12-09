// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Columns/LayerOutlinerColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "MeshPartitionCluster.h"
#include "MeshPartitionClusterRegistry.h"
#include "MeshPartitionModifierComponent.h"
#include "MeshPartitionTedsFactory.h"

/**
 * Helper methods for managing the mesh partition outliner hierarchy.
 * 
 * Hierarchy rows nest as MeshPartition -> priority layer (-> optional cluster) -> modifier.
 * Layer and cluster rows both carry the FIsMeshPartitionGroupingRowTag.
 */
namespace UE::MeshPartition::OutlinerHierarchy
{
/** Deepest chain the outliner produces: MeshPartition, layer, cluster, modifier. */
inline constexpr int32 MaxRowDepth = 4;

inline bool IsClusterRow(const Editor::DataStorage::ICoreProvider& InDataStorage, Editor::DataStorage::RowHandle InRow)
{
	return InDataStorage.HasColumns<FMeshPartitionClusterRowColumn>(InRow);
}

/** @return A loaded member under InClusterRow whose cluster still resolves, or null when InClusterRow has none. */
inline const UModifierComponent* FindClusterRowMember(const Editor::DataStorage::ICoreProvider& InDataStorage, Editor::DataStorage::RowHandle InClusterRow)
{
	using namespace Editor::DataStorage;

	const FMegaMeshRowParentColumn* const Hierarchy = InDataStorage.GetColumn<FMegaMeshRowParentColumn>(InClusterRow);
	if (Hierarchy == nullptr)
	{
		return nullptr;
	}

	for (const TPair<RowHandle, int32>& Member : Hierarchy->ChildrenSet)
	{
		const FTypedElementUObjectColumn* const ObjectColumn = InDataStorage.GetColumn<FTypedElementUObjectColumn>(Member.Key);
		const UModifierComponent* const Modifier = ObjectColumn ? Cast<UModifierComponent>(ObjectColumn->Object.Get()) : nullptr;
		if (Modifier != nullptr && Modifier->HasResolvableCluster())
		{
			return Modifier;
		}
	}

	return nullptr;
}

/** @return The actor for a cluster row, resolved through one of its loaded, resolvable members. Null when none is loaded. */
inline AMeshPartitionCluster* GetLoadedCluster(const Editor::DataStorage::ICoreProvider& InDataStorage, Editor::DataStorage::RowHandle InClusterRow)
{
	const UModifierComponent* const Member = FindClusterRowMember(InDataStorage, InClusterRow);
	return Member ? Member->GetLoadedCluster() : nullptr;
}

/**
 * @return Every row grouped under InCluster.
 */
inline TArray<Editor::DataStorage::RowHandle> FindClusterRows(Editor::DataStorage::ICoreProvider& InDataStorage, const AMeshPartitionCluster& InCluster)
{
	using namespace Editor::DataStorage;

	TArray<RowHandle> ClusterRows;
	const UMegaMeshTedsFactory* const Factory = InDataStorage.FindFactory<UMegaMeshTedsFactory>();
	if (Factory == nullptr)
	{
		return ClusterRows;
	}

	// Cluster rows are grouping rows, so this query reaches them
	const FSoftObjectPath ClusterPath(&InCluster);
	InDataStorage.RunQuery(Factory->DefinitionLayerQueryRO, Queries::CreateDirectQueryCallbackBinding(
		[&InDataStorage, &ClusterRows, &ClusterPath, &InCluster](IDirectQueryContext& Context, const RowHandle* Rows)
		{
			const uint32 RowCount = Context.GetRowCount();
			for (uint32 Index = 0; Index < RowCount; ++Index)
			{
				const FMeshPartitionClusterRowColumn* const ClusterColumn = InDataStorage.GetColumn<FMeshPartitionClusterRowColumn>(Rows[Index]);
				if (ClusterColumn != nullptr
					&& FClusterRegistry::RefersToSameCluster(ClusterColumn->ClusterPath, ClusterPath)
					&& GetLoadedCluster(InDataStorage, Rows[Index]) == &InCluster)
				{
					ClusterRows.Add(Rows[Index]);
				}
			}
		}));

	return ClusterRows;
}

/**
 * Helper to traverse child row entries. Can be called on layer rows, then again on the returned rows, to collect cluster members' rows as well.
 * Note: The subquery at InSubqueryIndex *must* select FMegaMeshRowParentColumn (or query will fail its validity check)
 * 
 * @return The children of every row in InParentRows.
 */
inline TArray<Editor::DataStorage::RowHandle> GetChildRows(Editor::DataStorage::IQueryContext& InContext,
	int32 InSubqueryIndex, TConstArrayView<Editor::DataStorage::RowHandle> InParentRows)
{
	using namespace Editor::DataStorage;

	TArray<RowHandle> ChildRows;
	for (const RowHandle ParentRow : InParentRows)
	{
		InContext.RunSubquery(InSubqueryIndex, ParentRow, Queries::CreateSubqueryCallbackBinding(
			[&ChildRows](ISubqueryContext& Context, RowHandle SubqueryRow, const FMegaMeshRowParentColumn& Hierarchy)
			{
				// GetKeys resets its output, so gather into a temporary.
				TArray<RowHandle> ParentChildRows;
				Hierarchy.ChildrenSet.GetKeys(ParentChildRows);
				ChildRows.Append(ParentChildRows);
			}));
	}
	return ChildRows;
}

/** @return The layer row a modifier row sits under, stepping past its cluster row when it is grouped. */
inline Editor::DataStorage::RowHandle GetLayerRow(const Editor::DataStorage::ICoreProvider& InDataStorage,
	Editor::DataStorage::RowHandle InModifierRow)
{
	using namespace Editor::DataStorage;

	const FMegaMeshRowParentColumn* const ModifierParent = InDataStorage.GetColumn<FMegaMeshRowParentColumn>(InModifierRow);
	if (ModifierParent == nullptr)
	{
		return InvalidRowHandle;
	}

	const RowHandle ParentRow = ModifierParent->Parent;
	if (!IsClusterRow(InDataStorage, ParentRow))
	{
		return ParentRow;
	}

	const FMegaMeshRowParentColumn* const ClusterParent = InDataStorage.GetColumn<FMegaMeshRowParentColumn>(ParentRow);
	return ClusterParent ? ClusterParent->Parent : InvalidRowHandle;
}

/** @return The MeshPartition row above InRow. */
inline Editor::DataStorage::RowHandle GetMeshPartitionRow(const Editor::DataStorage::ICoreProvider& InDataStorage,
	Editor::DataStorage::RowHandle InRow)
{
	using namespace Editor::DataStorage;

	RowHandle AncestorRow = InRow;
	for (int32 Depth = 0; Depth < MaxRowDepth && InDataStorage.IsRowAvailable(AncestorRow); ++Depth)
	{
		if (InDataStorage.HasColumns<FIsMegaMeshObjectTag>(AncestorRow))
		{
			return AncestorRow;
		}

		const FMegaMeshRowParentColumn* const ParentColumn = InDataStorage.GetColumn<FMegaMeshRowParentColumn>(AncestorRow);
		if (ParentColumn == nullptr)
		{
			break;
		}
		AncestorRow = ParentColumn->Parent;
	}

	return InvalidRowHandle;
}
} // namespace UE::MeshPartition::OutlinerHierarchy
