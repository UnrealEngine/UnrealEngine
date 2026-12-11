// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "Read/EntityMetaDataInheritanceLevelsReport.h"
#include "MetaDataViewer/EntityMetaDataEventLog.h"
#include "MetaDataViewer/EntityMetaDataGridModel.h"
#include "MetaDataViewer/EntityMetaDataViewerDisplays.h"
#include "MetaDataViewer/EntityMetaDataTreeModel.h"
#include "Styling/SlateTypes.h"
#include "UObject/GCObject.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STreeView.h"

class FActiveTimerHandle;
class FStructOnScope;
class IStructureDetailsView;
class ITableRow;
class SBox;
class SSearchBox;
class SVerticalBox;
class STableViewBase;
class UEntityWorldMetaData;
class UWorld;

namespace UE::EntityMetaData::Editor::Viewer
{
	class SEntityMetaDataGrid;

	/**
	 * Shows the entity metadata UEntityWorldMetaData holds for the editor world: the entity tree with each entity's class, package,
	 * storage (External, External children, From a save in this editor), state (Removed at <level>, Not saved by the map, Not created on load
	 * (<why>)) and metadata count, the
	 * selected entity's metadata, read-only, and the Events panel: what the store reacted to, from FEntityMetaDataEventLog. Follows the world's
	 * resolved entity tree (UEntityWorldMetaData::GetResolvedTree): each of the tree's change sets (once per frame, however many packages a Save All
	 * applies) updates the items it names and keeps every other item, so expansion and selection stay; the tree's rebuild (a Refresh) fills the
	 * tree again (Rebuild), keeping the expanded and selected entities by path; a map change empties it, then fills it again. New events rebuild the Events panel once, on the next
	 * tick.
	 *
	 * The tree lists what loading builds (FEntityMetaDataTreeModel: one item per node of the resolved entity tree); the Dump button writes the
	 * world's resolved tree with each entity's values (SceneGraph.EntityMetaData.Dump). Each
	 * entity's icon says whether its record says it was created at its own level or inherited from a prefab. The options are under the gear
	 * button: for the tree "Show prefab children the map does not save (N)" (the children a prefab's template has that no package of the map
	 * saves, which loading creates from the prefab; N, the number of those children, is shown either way; on by default) and "Show removed"
	 * (the child entities and components a level removed, greyed; on by default) and "Show entities loading does not create (N)" (the
	 * entities the store holds that loading does not create, with every entity the store holds under them, greyed; N, their number; off
	 * by default); for the grid "Show inherited fields" and "Auto-expand"
	 * (on by default, kept in the editor's per-user settings: every row of the grid opens). The tree's roots and children are sorted by name
	 * as the Outliner sorts entities (FEntityMetaDataTreeModel).
	 *
	 * Entity and level names show their unique suffix subdued, as the Outliner shows them (MakeObjectNameText): in the tree's Entity and State
	 * columns, the line over the grid, and the grid's level columns and rows.
	 *
	 * The side panel shows the selected entity as a grid (SEntityMetaDataGrid, FGridModel): the entity's values grouped by
	 * component, in the view picked above the grid (EGridView): Result (one column for the composed value, then one per inheritance level
	 * nearest first, each with its color and showing the value at that level, then the class defaults) or Saved records (one column per
	 * level, showing only what that level's own record saved; "Only this entity's level" keeps the entity's own record). Switching the view
	 * keeps the selected entity. The selected entity's level records (GetEntityLevelsReport) are read when the entity is selected, and again when a
	 * tree change set reaches it. The entity's other metadata (any struct its packages saved for it other than the record, which the grid shows) is shown under
	 * "Other metadata": a struct with a display (FViewerDisplays) decoded as text lines, every other struct in a read-only details view.
	 *
	 * An FGCObject: the side panel shows copies of the metadata (the level records' composed records hold class pointers), and the store
	 * does not keep the objects it references alive, so the viewer keeps the selected entity's referenced objects alive while the panel shows
	 * them, and lets them go when the world is cleaned up.
	 */
	class SEntityMetaDataViewer : public SCompoundWidget, public FGCObject
	{
	public:
		SLATE_BEGIN_ARGS(SEntityMetaDataViewer)
		{
		}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);
		virtual ~SEntityMetaDataViewer() override;

		/** Binds to the editor world's metadata and rebuilds the tree, keeping the expanded and selected entities. */
		void Rebuild();

		const FEntityMetaDataTreeModel& GetModel() const
		{
			return Model;
		}

		/** Selects an entity in the tree, expanding its ancestors; clears the filter when the filter hides the entity. */
		void SelectEntity(const FSoftObjectPath& InPath);

		/**
		 * Also lists the children a prefab's template has that no package of the map saves ("Show prefab children the map does not save (N)",
		 * on by default), and rebuilds the tree.
		 */
		void SetShowUnsavedPrefabChildren(bool bInShow);

		bool GetShowUnsavedPrefabChildren() const
		{
			return TreeOptions.bShowUnsavedPrefabChildren;
		}

		/**
		 * Keeps what a level removed ("Show removed", on by default): the removed child entities in the tree, the removed components in the
		 * grid, greyed. Rebuilds the tree and the grid.
		 */
		void SetShowRemoved(bool bInShow);

		bool GetShowRemoved() const
		{
			return GridOptions.bShowRemoved;
		}

		/**
		 * Also lists the store entities that loading does not create ("Show entities loading does not create (N)", off by default):
		 * a record the resolved tree leaves out, with every record saved under it, marked as such; and rebuilds the tree.
		 */
		void SetShowStoreEntitiesNotCreated(bool bInShow);

		bool GetShowStoreEntitiesNotCreated() const
		{
			return TreeOptions.bShowStoreEntitiesNotCreated;
		}

		/** Opens every row of the grid when an entity is selected ("Auto-expand"), kept in the editor's per-user settings; re-shows the grid. */
		void SetAutoExpand(bool bInAutoExpand);

		bool GetAutoExpand() const
		{
			return bAutoExpandGrid;
		}

		/** Adds every field of the metadata structs to the grid ("Show inherited fields"), and rebuilds the grid from the records already read. */
		void SetShowInheritedFields(bool bInShow);

		bool GetShowInheritedFields() const
		{
			return GridOptions.bShowInheritedFields;
		}

		/** Shows the grid in InView (the switch above the grid; Result by default), rebuilt from the records already read, the selection kept. */
		void SetGridView(EGridView InView);

		EGridView GetGridView() const
		{
			return GridOptions.View;
		}

		/**
		 * Saved records view: keeps only the entity's own level and what its record saved ("Only this entity's level", off by default), and
		 * rebuilds the grid from the records already read.
		 */
		void SetOnlyEntityLevel(bool bInOnly);

		bool GetOnlyEntityLevel() const
		{
			return GridOptions.bOnlyEntityLevel;
		}

		/** The level records of the selected entity, read when the entity was selected; empty when none is selected or the store is not composed. */
		const Read::FEntityInheritanceLevelsReport& GetEntityLevelsReport() const
		{
			return LevelsReport;
		}

		/** The grid the side panel shows for the selected entity. */
		const FGridModel& GetGridModel() const
		{
			return GridModel;
		}

		TSharedPtr<SEntityMetaDataGrid> GetGrid() const
		{
			return Grid;
		}

		/**
		 * The text lines "Other metadata" shows for the selected entity, as displays wrote them: per metadata struct shown decoded, a line
		 * naming the struct (depth 0), then the display's lines one deeper. A struct shown in a details view has only the line naming it; the
		 * saved record (FEntityMetaDataSavedRecord) has only its naming line, with the value "shown in the grid".
		 * For code that checks what the panel shows (tests, tools).
		 */
		const TArray<FDisplayLine>& GetDisplayedLines() const
		{
			return DisplayedLines;
		}

		/**
		 * The plain text lines the details show for the selected entity in place of its metadata (no selection, an entity removed, a prefab
		 * child the map does not save, an entity the tree does not list). For code that checks what the panel shows (tests, tools).
		 */
		const TArray<FText>& GetDetailsMessages() const
		{
			return DetailsMessages;
		}

		/** The line over the grid: the selected entity's name and read status, or why there is no grid. */
		FText GetGridHeaderText() const;

		/** The entity the side panel shows: kept while the tree's options hide it, so that the selection comes back with the entity. */
		const FSoftObjectPath& GetSelectedPath() const
		{
			return SelectedPath;
		}

		/**
		 * The selected item while the model lists it (a change set keeps the items of kept nodes and of records still not created); once it is
		 * made again or taken out, the item of the same store entity loading does not create, or else the item at the selected path; null when none,
		 * and null while an option hides the selected item: another item that has its path never stands in for it.
		 */
		TSharedPtr<FEntityMetaDataTreeItem> GetSelectedItem() const;

#if WITH_DEV_AUTOMATION_TESTS
		/**
		 * Shows InTree (a tree of a hand-made store) instead of the editor world's: bound to its events and the items built from it at once; null
		 * goes back to the editor world's tree. InTree must outlive the binding: set null before it goes.
		 */
		void SetTreeForTests(Read::FResolvedEntityTree* InTree);

		/**
		 * The widget the tree's row of InItem shows in the column InColumnId (Class, Package, Storage, State, Metadata), made as the tree view
		 * makes it. Not the Name column: the row is destroyed on return, and the Name cell's expander arrow reads its row through a weak pointer
		 * it does not check.
		 */
		TSharedRef<SWidget> MakeRowCellForTests(const TSharedPtr<FEntityMetaDataTreeItem>& InItem, FName InColumnId);

		/** Selects InItem in the tree, as a click does. */
		void SelectItemForTests(const TSharedPtr<FEntityMetaDataTreeItem>& InItem);

		/** How many times the side panel was filled (RefreshDetails) since the viewer was made. */
		int32 GetNumDetailsRefreshesForTests() const
		{
			return NumDetailsRefreshesForTests;
		}

		/**
		 * Tells the viewer of a change set of the store of the tree SetTreeForTests shows, as the world metadata's OnStoreChanged tells it of the
		 * editor world's store.
		 */
		void NotifyStoreChangedForTests(const FEntityMetaDataStore& InStore, const FEntityMetaDataChanges& InChanges);

		/** Shows the store changes the viewer was told of, as the viewer's next tick does. */
		void ApplyStoreChangesForTests();

		/** Whether the viewer was told of store changes it has not shown yet. */
		bool HasStoreChangesPendingForTests() const
		{
			return bStoreChangesPending;
		}
#endif

		//~ Begin FGCObject interface
		virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
		virtual FString GetReferencerName() const override;
		//~ End FGCObject interface

	private:
		using FItemPtr = TSharedPtr<FEntityMetaDataTreeItem>;

		/** An event of the log, or one of its lines (LineIndex set). */
		struct FEventItem
		{
			TSharedPtr<const FEntityMetaDataEvent> Event;
			int32 LineIndex = INDEX_NONE;
			TArray<TSharedPtr<FEventItem>> Lines;
		};
		using FEventItemPtr = TSharedPtr<FEventItem>;

		void Bind();
		void Unbind();

		/**
		 * The not-created item of the store entity InStoreEntityId remembered at InPath: by its id while the ids are the store's
		 * (bStoreEntityIdsStale unset) and the item is still at InPath, otherwise the not-created item listed at InPath. Null when neither.
		 */
		TSharedPtr<FEntityMetaDataTreeItem> FindNotCreatedItem(FEntityMetaDataId InStoreEntityId, const FSoftObjectPath& InPath) const;
		void OnMapChange(uint32 MapChangeFlags);
		void OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources);

		/**
		 * SceneGraph.EntityMetaData.Enabled changed (UE::EntityMetaData::OnEnabledChanged), which only a test does from code: the console
		 * cannot change it. Off: the viewer lets go of the tree and of everything it read from it (the items, the side panel, the levels
		 * report), before the subsystems go. On: bound again at the next tick, once every listener of the event has run (the tree already exists).
		 */
		void OnMetaDataEnabledChanged(bool bInEnabled);

		/** Lets go of the tree and of the items, the side panel and the levels report read from it. */
		void ReleaseTree();
		/**
		 * Applies the change set to the items, keeping every other item (and so the expansion and the selection); refreshes the side panel when it
		 * shows a changed entity.
		 */
		void OnTreeChanged(const Read::FResolvedEntityTree& InTree, const Read::FResolvedEntityTreeChanges& InChanges);

		/** The tree was rebuilt (a Refresh): every item is made again (Rebuild). */
		void OnTreeRebuilt(const Read::FResolvedEntityTree& InTree, const Read::FResolvedEntityTreeChanges& InChanges);

		/**
		 * The store changed (UEntityWorldMetaData::OnStoreChanged): the store entities of the change set are remembered until the tree's next
		 * change set shows them (OnTreeChanged), or until the next tick when the tree has no change set to give (ApplyStoreChanges). The tree
		 * broadcasts nothing for a store change that reaches no node, as a change to a store entity loading does not create.
		 */
		void OnStoreChanged(const FEntityMetaDataStore& InStore, const FEntityMetaDataChanges& InChanges);

		/**
		 * Shows the store changes received since the tree's last change set. The tree is flushed first: its change set, when it has one, shows
		 * them (OnTreeChanged). When it has none, the store entities loading does not create are listed again, and the side panel is refreshed
		 * when it shows one that changed. Returns false when the tree is updating: nothing was done, and the caller asks again later.
		 */
		bool ApplyStoreChanges();
		void OnEventsChanged();

		/** The editor world's resolved entity tree, built on first use; null without world metadata. The details read its store. */
		Read::FResolvedEntityTree* GetResolvedTree() const;

		/** Rebuilds the tree, the events, or both on the next tick; with neither, only makes sure the next tick shows the store changes (ApplyStoreChanges). */
		void RequestDeferredRebuild(bool bTree, bool bEvents);
		EActiveTimerReturnType OnDeferredRebuild(double InCurrentTime, float InDeltaTime);

		void OnFilterTextChanged(const FText& Text);
		FReply OnRefreshClicked();
		FReply OnDumpClicked();
		FText GetStatusText() const;

		TSharedRef<ITableRow> OnGenerateRow(FItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable);
		void OnGetChildren(FItemPtr Item, TArray<FItemPtr>& OutChildren);
		void OnSelectionChanged(FItemPtr InItem, ESelectInfo::Type InSelectInfo);
		TSharedPtr<SWidget> OnContextMenuOpening();
		void ExpandAll(const TArray<FItemPtr>& InItems);

		void CopyToClipboard(FString InText) const;
		void BrowseToPackage(FName InPackageName) const;

		/** Rebuilds the side panel for the selected item (GetSelectedItem), from its record: the grid (RefreshGrid), then "Other metadata". */
		void RefreshDetails();

		/** Reads the selected entity's level records again and rebuilds the grid. */
		void RefreshGrid();

		/** Rebuilds the grid from the level records already read, with GridOptions, and shows it again. */
		void RebuildGridFromLevelsReport();

		/** The gear button's menu: the tree's and the grid's options, as toggles. */
		TSharedRef<SWidget> MakeOptionsMenu();
		FText GetShowUnsavedPrefabChildrenText() const;
		FText GetShowStoreEntitiesNotCreatedText() const;

		/** Empties the details views beyond the first NumViewsUsed, so none keeps a copy of metadata the pane no longer shows. */
		void ReleaseDetails(int32 NumViewsUsed);

		/** The text lines of a display, as rows of label and value indented by depth. */
		TSharedRef<SWidget> MakeDisplayLinesWidget(TConstArrayView<FDisplayLine> InLines) const;

		TSharedRef<SWidget> MakeStorePanel();
		TSharedRef<SWidget> MakeEventsPanel();
		void RebuildEvents();
		void OnEventFilterTextChanged(const FText& Text);
		FReply OnClearEventsClicked();
		FText GetEventsStatusText() const;
		TSharedRef<ITableRow> OnGenerateEventRow(FEventItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable);
		void OnGetEventChildren(FEventItemPtr Item, TArray<FEventItemPtr>& OutChildren);
		void OnEventSelectionChanged(FEventItemPtr InItem, ESelectInfo::Type InSelectInfo);

		/** The world metadata bound to, which holds the world's resolved entity tree (GetResolvedTree). */
		TWeakObjectPtr<UEntityWorldMetaData> WorldMetaData;
		FDelegateHandle TreeChangedHandle;
		FDelegateHandle TreeRebuiltHandle;
		FDelegateHandle StoreChangedHandle;
		FDelegateHandle MapChangeHandle;

		FEntityMetaDataTreeModel Model;
		TSharedPtr<SSearchBox> SearchBox;
		TSharedPtr<STreeView<FItemPtr>> TreeView;
		TSharedPtr<SVerticalBox> DetailsBox;
		TSharedPtr<SEntityMetaDataGrid> Grid;

		/** What the details views show: the selected entity's record, then copies of its metadata, as the store's pool elements move as others are removed. */
		TArray<TSharedPtr<FStructOnScope>> DetailsStructs;
		/** Kept across selections and reused in order, so their column widths survive a selection change. */
		TArray<TSharedPtr<IStructureDetailsView>> DetailsViews;

		FSoftObjectPath SelectedPath;

		/** The item selected (GetSelectedItem), and its record when it is a store entity loading does not create (its path may be another item's). */
		TWeakPtr<FEntityMetaDataTreeItem> SelectedItem;
		FEntityMetaDataId SelectedStoreEntityNotCreated;

		/** Whether the selected item is a store entity loading does not create: kept when SelectedStoreEntityNotCreated is forgotten (a store change). */
		bool bSelectionNotCreated = false;

		/** Whether the selected item is a removed child, or a prefab child the map does not save: the kinds an option of the tree hides. */
		bool bSelectionRemoved = false;
		bool bSelectionUnsavedPrefabChild = false;

		/**
		 * Set when the store the items were made from changed (another tree bound, or a Refresh): its store entity ids name nothing in the new
		 * store, or another entity, so Rebuild finds the not-created items by path only. Cleared by Rebuild.
		 */
		bool bStoreEntityIdsStale = false;

		FTreeOptions TreeOptions;
		TArray<FDisplayLine> DisplayedLines;
		/** The plain text lines the details show (GetDetailsMessages). */
		TArray<FText> DetailsMessages;

		/** The selected entity's levels (GetEntityLevelsReport) and the grid built from them; the copies are reported to the garbage collector. */
		Read::FEntityInheritanceLevelsReport LevelsReport;
		FGridModel GridModel;
		FGridOptions GridOptions;
		/** "Auto-expand": every row of the grid opens when the grid is shown. */
		bool bAutoExpandGrid = true;
		/**
		 * The line over the grid: the selected entity's name (marked when it is a prefab child the map does not save) and read status, or why
		 * there is no grid.
		 */
		FText GridHeaderText;
		/**
		 * The names GridHeaderText shows, in order (the selected entity's, then the level that removed it), which the line shows as the
		 * Outliner shows an entity's name (MakeObjectNameText), in GridHeaderBox.
		 */
		TArray<FName> GridHeaderNames;
		TSharedPtr<SBox> GridHeaderBox;
		/** Set while Rebuild restores the selection, which then refreshes the details once itself. */
		bool bRestoringSelection = false;

		TSharedPtr<STreeView<FEventItemPtr>> EventsView;
		/** Newest first, filtered by EventFilterText. */
		TArray<FEventItemPtr> EventItems;
		FString EventFilterText;
		FDelegateHandle EventsChangedHandle;
		FDelegateHandle WorldCleanupHandle;
		FDelegateHandle EnabledChangedHandle;

		TWeakPtr<FActiveTimerHandle> DeferredRebuildTimer;
		bool bTreeRebuildPending = false;
		bool bEventsRebuildPending = false;

		/** The store entities of the store's change sets received since the tree's last change set (OnStoreChanged). */
		TSet<FEntityMetaDataId> StoreEntitiesChanged;
		/** Set by OnStoreChanged until ApplyStoreChanges or Rebuild showed the store changes. */
		bool bStoreChangesPending = false;

#if WITH_DEV_AUTOMATION_TESTS
		/** The tree SetTreeForTests shows instead of the editor world's. */
		Read::FResolvedEntityTree* TreeForTests = nullptr;
		int32 NumDetailsRefreshesForTests = 0;
#endif
	};

	/** The Entity Metadata nomad tab, under Tools > Debug. */
	struct FEntityMetaDataViewerTab
	{
		static const FName TabId;

		/** Starts the event log and registers the tab spawner; does nothing without Slate (commandlets). */
		static void Register();
		static void Unregister();

		/** The viewer of the open tab, or null when the tab is not open. */
		static TSharedPtr<SEntityMetaDataViewer> FindViewer();
	};
}
