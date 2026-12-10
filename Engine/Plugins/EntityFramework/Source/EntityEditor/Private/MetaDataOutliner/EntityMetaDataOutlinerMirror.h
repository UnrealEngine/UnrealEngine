// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "DataStorage/Handles.h"
#include "Delegates/IDelegateInstance.h"
#include "Internationalization/Text.h"
#include "Read/EntityMetaDataResolvedEntityTree.h"
#include "Templates/Function.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UObject;
class UWorld;
struct FEntityMetaDataNodeColumn;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace UE::EntityEditor::MetaDataOutliner
{
	/**
	 * Mirrors the nodes of one editor world's resolved entity tree as TEDS rows (FEntityMetaDataTag), so that the outliner can show the
	 * entities of the world that are not loaded.
	 *
	 * Results:
	 *   - one row per node. The row of a node with no parent (the level entity) is always hidden: no outliner lists the level entity;
	 *   - each row is parented to the row of its parent node: the parent's loaded entity row when it has one, else the parent's metadata row;
	 *   - a row gets the columns a loaded entity row gets from its object: the prefab column when its class is a prefab that is in memory
	 *     (a row filled before its class was loaded gets it in the pass that follows the load of the class's package, OnPackageLoaded),
	 *     a reference to the row of the package the node is saved in, and the primary package object tag when that package is its own.
	 *     A row is created with the package reference, filled, so that what observes the reference added reads the package; it is removed
	 *     from the row of a node that has no package. The two others are added once the row exists, which moves it to the table of the
	 *     rows that have them;
	 *   - a node whose entity is loaded has its row hidden (FHideRowFromUITag), and its unloaded children are parented to the loaded entity row;
	 *   - when that loaded entity row goes away because the entity is unloaded or re-created, the node's row is shown again and takes its
	 *     children back, unless a new row of the entity took the node meanwhile;
	 *   - when it goes away because the entity is deleted, the node's row stays hidden and the rows of the nodes under it are hidden, until
	 *     the entity comes back or a save removes the node;
	 *   - while the row of a loaded entity is hidden (FHideRowFromUITag, as an editor mode does), the rows of the nodes under its node are
	 *     hidden. The level entity is the exception: its row is always hidden, and that hides nothing under it;
	 *   - whether a row is hidden is decided in one place, ShouldHideRow, from all of the above. The mirror is the only code that adds or
	 *     removes FHideRowFromUITag on a metadata row.
	 *
	 * Threading: game thread only. The tree's events and the entity row events only queue what they report; Tick applies everything that is
	 * queued in one blocking pass, from the TEDS update-completed callback, outside every TEDS phase.
	 */
	class FEntityMetaDataOutlinerMirror
	{
	public:
		using FResolvedEntityTree = UE::EntityMetaData::Read::FResolvedEntityTree;
		using FResolvedEntityId = UE::EntityMetaData::Read::FResolvedEntityId;
		using FResolvedEntityTreeChanges = UE::EntityMetaData::Read::FResolvedEntityTreeChanges;
		using RowHandle = UE::Editor::DataStorage::RowHandle;
		using TableHandle = UE::Editor::DataStorage::TableHandle;

		/** Whether the entity of a loaded entity row that went away was deleted, as opposed to unloaded. */
		using FDeletedEntityResolver = TFunction<bool(RowHandle EntityRow)>;

		/** Finds the class at the path among the classes in memory, or null. Loads nothing. */
		using FClassResolver = TFunction<const UClass*(const FTopLevelAssetPath& ClassPath)>;

		/** Number of rows created by one pass from which the outliners are asked for one full refresh. */
		static constexpr int32 FullRefreshRowCount = 1000;

		/** Binds the tree's OnChanged and OnRebuilt. */
		FEntityMetaDataOutlinerMirror(UE::Editor::DataStorage::ICoreProvider& InStorage, TableHandle InTable, UWorld* InWorld, FResolvedEntityTree& InTree);
		~FEntityMetaDataOutlinerMirror();
		UE_NONCOPYABLE(FEntityMetaDataOutlinerMirror);

		/**
		 * Queues every node of the tree, unless an OnRebuilt arrived since the mirror was made: the OnRebuilt of the tree's build already listed
		 * every node. Called once the tree is built, for a mirror that starts after its tree, and right after the mirror is made: the OnRebuilt
		 * of a store rebuild that came in between would make this skip the nodes kept across the rebuild, which that OnRebuilt does not list.
		 */
		void QueueExistingNodes();

		/**
		 * The tree is going away (UEntityWorldMetaDataResolvedTree::OnTreeRemoving), or the mirror is stopped. Removes the tree's delegates and,
		 * when bRemoveRows, every row the mirror created. Reads nothing from the tree or its store. Not called from inside Tick (ensure):
		 * Tick keeps using what this empties.
		 */
		void Detach(bool bRemoveRows);

		/**
		 * Applies the queued changes in one pass: the tree's changes, the loaded entity rows that came or went, and the loaded entity rows
		 * that were hidden or shown. Links the loaded entity rows that wait for their node's row, then shows or hides the rows these changes
		 * touch. Does nothing while the tree has a pending change or is updating.
		 *
		 * @return Whether the outliners should be fully refreshed: a large batch of rows was created, a row that existed before this call
		 *         was shown or hidden, or a row lost its prefab column.
		 */
		bool Tick();

		/**
		 * A loaded entity row of this world appeared (or exists when the mirror starts). Only queued: the next Tick links it to its node's
		 * row, or keeps it waiting for that row. Changes no row, so it can be called from an observer.
		 */
		void OnEntityRowAdded(RowHandle InEntityRow, const FSoftObjectPath& InEntityPath);

		/**
		 * A loaded entity row is going away, of this world or not. Only queued: the next pass gives the metadata row it stood in for its
		 * children back, and shows it again unless the entity was deleted. Changes no row, so it can be called from an observer.
		 */
		void OnEntityRowRemoved(RowHandle InEntityRow);

		/**
		 * A package finished loading. Queues the nodes whose class is saved in it and was not in memory when their row was filled: the next
		 * pass reads their class again, which gives the row of a prefab instance its prefab column. Changes no row.
		 */
		void OnPackageLoaded(FName InPackageName);

		/**
		 * A loaded entity row got or lost FHideRowFromUITag, or went away while it had it. Only queued: the next Tick hides, or shows again,
		 * the rows of the nodes under the node the row is linked to. A row that is not linked is ignored: the link reads the tag. Rows hidden
		 * for another reason stay hidden. Changes no row, so it can be called from an observer.
		 */
		void OnEntityRowHiddenChanged(RowHandle InEntityRow);

		UWorld* GetWorld() const;

		/** The tree, or null once detached. */
		const FResolvedEntityTree* GetTree() const
		{
			return Tree;
		}

		/** The metadata row of the node, or InvalidRowHandle. */
		RowHandle FindRow(FResolvedEntityId InNode) const;

		/**
		 * The full path of a package's file, which is the key of the package's row. The same path a loaded object of the package gives, so
		 * that both share one package row. False when the package name has no file path.
		 */
		static bool MakePackageFilePath(FName InPackageName, bool bInIsMapPackage, FString& OutFullFilePath);

		/** Number of metadata rows. */
		int32 NumRows() const
		{
			return RowByNode.Num();
		}

		/** Whether a loaded entity row waits for its node's metadata row. */
		bool IsEntityRowUnlinked(RowHandle InEntityRow) const
		{
			return UnlinkedEntityRows.Contains(InEntityRow) || PendingAddedEntityRows.Contains(InEntityRow);
		}

		/** Whether changes are queued for the next pass. */
		bool HasQueuedChanges() const;

	private:
		/** Gives the tests the two resolvers below, which only tests replace. */
		friend struct FEntityMetaDataOutlinerMirrorTestAccess;

		/** Replaces how a deleted entity is told from an unloaded one. The default looks at the entity object the metadata row was linked to. */
		void SetDeletedEntityResolver(FDeletedEntityResolver InResolver);

		/** Replaces how the class of a node is found from its path. The default finds the class in memory. */
		void SetClassResolver(FClassResolver InResolver);

		void HandleTreeChanged(const FResolvedEntityTree& InTree, const FResolvedEntityTreeChanges& InChanges);

		/** Removes the rows of the queued removed nodes. Returns the number of rows removed. */
		int32 ApplyRemoved();

		/**
		 * Unlinks the queued loaded entity rows that went away: records the node of a deleted entity in DeletedNodes, queues the metadata row
		 * each stood in for to be shown or hidden (QueueRowVisibility), and queues its children to be parented again.
		 */
		void ApplyRemovedEntityRows();

		/** Whether the entity is still in memory and marked as garbage. */
		static bool IsEntityDeleted(const TWeakObjectPtr<const UObject>& InEntity);

		/** Whether the node hides the rows of the nodes under it: its entity was deleted, or the row of its loaded entity is hidden. */
		bool HidesRowsUnderIt(FResolvedEntityId InNode) const;

		/** Whether a node above this one hides the rows under it (HidesRowsUnderIt). */
		bool HasHiddenAncestor(FResolvedEntityId InNode) const;

		/**
		 * Whether the node's row is hidden. The one place that decides it: the node has a loaded entity row, its entity was deleted, the row
		 * of its loaded entity is hidden, it has no parent, or bInUnderHiddenNode, which says that a node above it hides the rows under it.
		 */
		bool ShouldHideRow(FResolvedEntityId InNode, const FEntityMetaDataNodeColumn& InNodeColumn, bool bInUnderHiddenNode) const;

		/** Adds or removes the hide tag of the node's row so that it matches ShouldHideRow. Returns whether the row changed. */
		bool ApplyRowVisibility(FResolvedEntityId InNode, RowHandle InRow, bool bInUnderHiddenNode);

		/** Brings the hide tag of the node's row, and of the rows of the nodes under it when bInIncludeSubtree, in line with ShouldHideRow. Returns whether a row changed. */
		bool RefreshRowVisibility(FResolvedEntityId InNode, bool bInIncludeSubtree);

		/** Queues the node's row, with the rows of the nodes under it when bInIncludeSubtree, for RefreshQueuedRowVisibility. */
		void QueueRowVisibility(FResolvedEntityId InNode, bool bInIncludeSubtree);

		/** RefreshRowVisibility for every queued node. Returns whether a row changed. */
		bool RefreshQueuedRowVisibility();

		/** Brings HiddenNodes in line with the hide tag of the queued loaded entity rows (UpdateHiddenNode). */
		void ApplyHiddenEntityRows();

		/**
		 * Lists the node in HiddenNodes when the loaded entity row it is linked to has FHideRowFromUITag and the node has a parent, and takes
		 * it out otherwise. Queues the rows of the node and of the nodes under it to be shown or hidden when that changed.
		 */
		void UpdateHiddenNode(FResolvedEntityId InNode, RowHandle InEntityRow);

		/** Parents the metadata rows of the queued nodes' children to the row their node now gives (GetRowForChildrenOf). */
		void ApplyReparentedChildren();

		/** Parents the metadata rows of the node's children to the row. */
		void ParentChildRows(FResolvedEntityId InNode, RowHandle InParentRow);

		/** Creates, links and parents the rows of the queued added nodes. Returns the number of rows created. */
		int32 ApplyAdded();

		/** Rewrites the class, icon and template-only flag of the queued updated nodes' rows. */
		void ApplyUpdated();

		/** What a row gets from its node's class and package. */
		struct FNodeClassAndPackage
		{
			/** The class loading creates for the node, and that class when it is in memory. */
			FTopLevelAssetPath ClassPath;
			const UClass* Class = nullptr;

			/** The row of the package the node is saved in, or InvalidRowHandle. */
			RowHandle PackageRow = UE::Editor::DataStorage::InvalidRowHandle;

			/** Whether the node is saved in its own package. */
			bool bIsPrimaryPackageObject = false;

			/** Whether Class is a prefab, and a Verse one. */
			bool bIsPrefab = false;
			bool bIsVersePrefab = false;
		};

		/** Reads what the node's row gets. Finds or creates the row of the node's package. */
		FNodeClassAndPackage ReadNodeClassAndPackage(FResolvedEntityId InNode);

		/** Fills the columns a row is created with for the node, the package reference included, in place: called while the row is created. */
		void FillNewRow(FResolvedEntityId InNode, RowHandle InRow, const FNodeClassAndPackage& InClassAndPackage);

		/**
		 * Writes the columns that follow the node's class and binding: class, type display name, icon, template-only flag. Lists the node
		 * in NodesByMissingClassPackage while its class is not in memory, and takes it out of the package it waited for before.
		 */
		void WriteClassColumns(FResolvedEntityId InNode, RowHandle InRow, const FNodeClassAndPackage& InClassAndPackage);

		/**
		 * Brings the columns only some rows have in line with InClassAndPackage: the prefab column, the package reference and the primary package
		 * object tag, and parents the row to its package's row. Not called while the row is created, as adding or removing a column moves
		 * the row.
		 */
		void SyncOptionalColumns(RowHandle InRow, const FNodeClassAndPackage& InClassAndPackage);

		/**
		 * Gives the rows just created the prefab column and the primary package object tag they get, and fills the prefab column. The rows
		 * that get the same ones are given them together, which moves them in one batch. The package reference is not given here: a row
		 * is created with it (FillNewRow). InClassAndPackageOfNodes is parallel to InRows.
		 */
		void AddOptionalColumnsToNewRows(TConstArrayView<RowHandle> InRows, TConstArrayView<FNodeClassAndPackage> InClassAndPackageOfNodes);

		/** Takes the node out of the nodes that wait for the package of a class to load. Does nothing when the node does not wait for it. */
		void StopWaitingForClassPackage(FResolvedEntityId InNode, FName InPackageName);

		/** The row of the package, created when no loaded object of the package made it yet. InvalidRowHandle when the package has no file path. */
		RowHandle FindOrAddPackageRow(FName InPackageName);

		/** The class loading creates for the node, or an empty path when it cannot be read. */
		FTopLevelAssetPath ReadNodeClass(FResolvedEntityId InNode) const;

		/** The class of a template-only node, built from its prefab levels. */
		FTopLevelAssetPath ReadTemplateOnlyNodeClass(FResolvedEntityId InNode) const;

		/** The type display name of a class, one shared text per class. */
		const FText& GetClassDisplayName(const FTopLevelAssetPath& InClassPath, const UClass* InClass);

		/** The row the node's children are parented to: its loaded entity row, else its metadata row. */
		RowHandle GetRowForChildrenOf(FResolvedEntityId InNode) const;

		/**
		 * Links the loaded entity row to the node at the path, when that node has a metadata row: gives the metadata row its loaded entity
		 * row, queues it to be hidden (QueueRowVisibility), reads whether the entity row is hidden (UpdateHiddenNode) and parents the metadata
		 * rows of the node's children to the entity row. True when the entity row is linked. False when no node at the path has a metadata row,
		 * when another live entity row holds that row, or when the entity row is not assigned yet.
		 */
		bool TryLink(RowHandle InEntityRow, const FSoftObjectPath& InEntityPath);

		/**
		 * Tries to link the loaded entity rows queued since the last Tick, and, when the pass made a link possible (bRetryUnlinkedEntityRows),
		 * the ones that already waited for their node.
		 */
		void RetryUnlinkedEntityRows();

		UE::Editor::DataStorage::ICoreProvider& Storage;
		TableHandle Table;
		TWeakObjectPtr<UWorld> World;
		FResolvedEntityTree* Tree = nullptr;
		FDelegateHandle ChangedHandle;
		FDelegateHandle RebuiltHandle;
		FDeletedEntityResolver DeletedEntityResolver;
		FClassResolver ClassResolver;

		/** The metadata row of each node that has one. */
		TMap<FResolvedEntityId, RowHandle> RowByNode;

		/** Loaded entity row -> the metadata row it stands in for. */
		TMap<RowHandle, RowHandle> MetaDataRowByLoadedEntityRow;

		/** Loaded entity rows that were tried and found no metadata row to link to, with the entity's path when it was added. */
		TMap<RowHandle, FSoftObjectPath> UnlinkedEntityRows;

		/**
		 * Loaded entity rows added since the last Tick, with the entity's path: the next Tick tries to link them, and the ones that are not
		 * linked wait in UnlinkedEntityRows. A row that is only reserved stays here until it is assigned, as nothing tells when that happens.
		 */
		TMap<RowHandle, FSoftObjectPath> PendingAddedEntityRows;

		/**
		 * Set when the pass did something that can let a row of UnlinkedEntityRows be linked: it created metadata rows, a loaded entity row
		 * went away, a linked row went back to waiting, or every node is read again.
		 */
		bool bRetryUnlinkedEntityRows = false;

		/** One shared type display name per class, by the package of the class, then by the name of the class. */
		TMap<FName, TMap<FName, FText>> ClassDisplayNames;

		/** The nodes whose class was not in memory when their row was last filled, by the package of that class. */
		TMap<FName, TSet<FResolvedEntityId>> NodesByMissingClassPackage;

		/** The package rows found so far, by package name. The rows are not the mirror's: they stay when it detaches. */
		TMap<FName, RowHandle> PackageRows;

		// Changes queued by the tree's events, applied by the next pass
		TArray<UE::EntityMetaData::Read::FResolvedEntityRemoved> PendingRemoved;
		TArray<FResolvedEntityId> PendingAdded;
		TArray<UE::EntityMetaData::Read::FResolvedEntityUpdated> PendingUpdated;
		bool bPendingAllUpdated = false;

		/** Loaded entity rows that went away while they stood in for a node, unlinked by the next pass. */
		TArray<RowHandle> PendingRemovedEntityRows;

		/** Nodes whose children's metadata rows the next pass parents again: their loaded entity row went away, and took the children's parent with it. */
		TSet<FResolvedEntityId> PendingReparentedNodes;

		/** Nodes whose loaded entity was deleted: their row and the rows of the nodes under them stay hidden. */
		TSet<FResolvedEntityId> DeletedNodes;

		/** Nodes whose loaded entity row is hidden (FHideRowFromUITag), the level entity's node excepted: the rows of the nodes under them stay hidden. */
		TSet<FResolvedEntityId> HiddenNodes;

		/** Loaded entity rows that are linked and whose hide tag changed since the last Tick. */
		TSet<RowHandle> PendingHiddenEntityRows;

		/** Nodes whose row the current or next Tick shows or hides to match ShouldHideRow; the value says whether the rows of the nodes under it are too. */
		TMap<FResolvedEntityId, bool> PendingVisibilityNodes;

		/** Set while Tick applies the queued changes when a row loses its prefab column: that Tick asks the outliners for a full refresh. */
		bool bPendingFullRefresh = false;

		/** Set while Tick applies the queued changes. Detach must not be called meanwhile. */
		bool bApplyingQueuedChanges = false;

		/** Set by an OnRebuilt since the mirror was made. */
		bool bReceivedRebuilt = false;
	};
}
