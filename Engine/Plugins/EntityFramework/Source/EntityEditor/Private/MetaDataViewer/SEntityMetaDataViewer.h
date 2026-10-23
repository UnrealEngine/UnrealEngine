// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "MetaDataViewer/EntityMetaDataEventLog.h"
#include "MetaDataViewer/EntityMetaDataTreeModel.h"
#include "UObject/GCObject.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STreeView.h"

class FActiveTimerHandle;
class FStructOnScope;
class IStructureDetailsView;
class ITableRow;
class SSearchBox;
class SVerticalBox;
class STableViewBase;
class UEntityWorldMetaData;
class UWorld;

namespace UE::EntityMetaData::Editor
{
	/**
	 * Shows the entity metadata UEntityWorldMetaData holds for the editor world: the entity tree with each entity's class, package,
	 * flags and metadata count, the selected entity's metadata, read-only, and the Events panel: what the store reacted to, from
	 * FEntityMetaDataEventLog. Follows saved and deleted packages through OnStoreChanged; a rescan or a map change is picked up by
	 * Rebuild, which the Refresh button, a map change and activating the tab call. Store changes and new events rebuild once, on the
	 * next tick, however many arrive in between (a Save All applies one package at a time).
	 *
	 * An FGCObject: the details pane shows copies of the metadata, and the store does not keep the objects it references alive, so
	 * the viewer keeps those of the selected entity alive while it shows them, and lets them go when the world is cleaned up.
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
		void OnMapChange(uint32 MapChangeFlags);
		void OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources);
		void OnStoreChanged(const FEntityMetaDataStore& Store, const FEntityMetaDataChanges& Changes);
		void OnEventsChanged();

		/** Rebuilds the tree, the events, or both on the next tick. */
		void RequestDeferredRebuild(bool bTree, bool bEvents);
		EActiveTimerReturnType OnDeferredRebuild(double InCurrentTime, float InDeltaTime);

		void OnFilterTextChanged(const FText& Text);
		FReply OnRefreshClicked();
		FReply OnDumpClicked();
		FText GetStatusText() const;

		TSharedRef<ITableRow> OnGenerateRow(FItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable);
		void OnGetChildren(FItemPtr Item, TArray<FItemPtr>& OutChildren);
		void OnSelectionChanged(FItemPtr Item, ESelectInfo::Type SelectInfo);
		TSharedPtr<SWidget> OnContextMenuOpening();
		void ExpandAll(const TArray<FItemPtr>& Items);

		void CopyToClipboard(FString Text) const;
		void BrowseToPackage(FName PackageName) const;

		/** Rebuilds the details pane from the store for SelectedPath. */
		void RefreshDetails();

		/** Empties the details views beyond the first NumViewsUsed, so none keeps a copy of metadata the pane no longer shows. */
		void ReleaseDetails(int32 NumViewsUsed);

		/** Selects an entity in the tree, expanding its ancestors; clears the filter when it hides the entity. */
		void SelectEntity(const FSoftObjectPath& Path);

		TSharedRef<SWidget> MakeStorePanel();
		TSharedRef<SWidget> MakeEventsPanel();
		void RebuildEvents();
		void OnEventFilterTextChanged(const FText& Text);
		FReply OnClearEventsClicked();
		FText GetEventsStatusText() const;
		TSharedRef<ITableRow> OnGenerateEventRow(FEventItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable);
		void OnGetEventChildren(FEventItemPtr Item, TArray<FEventItemPtr>& OutChildren);
		void OnEventSelectionChanged(FEventItemPtr Item, ESelectInfo::Type SelectInfo);

		TWeakObjectPtr<UEntityWorldMetaData> WorldMetaData;
		FDelegateHandle StoreChangedHandle;
		FDelegateHandle MapChangeHandle;

		FEntityMetaDataTreeModel Model;
		TSharedPtr<SSearchBox> SearchBox;
		TSharedPtr<STreeView<FItemPtr>> TreeView;
		TSharedPtr<SVerticalBox> DetailsBox;

		/** What the details views show: the selected entity's record, then copies of its metadata, as the store's pool elements move as others are removed. */
		TArray<TSharedPtr<FStructOnScope>> DetailsStructs;
		/** Kept across selections and reused in order, so their column widths survive a selection change. */
		TArray<TSharedPtr<IStructureDetailsView>> DetailsViews;

		FSoftObjectPath SelectedPath;
		/** Set while Rebuild restores the selection, which then refreshes the details once itself. */
		bool bRestoringSelection = false;

		TSharedPtr<STreeView<FEventItemPtr>> EventsView;
		/** Newest first, filtered by EventFilterText. */
		TArray<FEventItemPtr> EventItems;
		FString EventFilterText;
		FDelegateHandle EventsChangedHandle;
		FDelegateHandle WorldCleanupHandle;

		TWeakPtr<FActiveTimerHandle> DeferredRebuildTimer;
		bool bTreeRebuildPending = false;
		bool bEventsRebuildPending = false;
	};

	/** The Entity Metadata nomad tab, under Tools > Debug. */
	struct FEntityMetaDataViewerTab
	{
		static const FName TabId;

		/** Starts the event log and registers the tab spawner; does nothing without Slate (commandlets). */
		static void Register();
		static void Unregister();
	};
}
