// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "EditorUndoClient.h"
#include "Framework/Docking/TabManager.h"
#include "IDetailsView.h"
#include "Misc/NotifyHook.h"
#include "Misc/TVariant.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicEventCollectionViews.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "Toolkits/IToolkitHost.h"
#include "UObject/StrongObjectPtrTemplates.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

class SEditableTextBox;
struct FSoftObjectPath;


namespace UE::Subsonic
{
	namespace Editor
	{
		class FEventCollectionEditor : public FAssetEditorToolkit, public FNotifyHook, public FEditorUndoClient
		{
		public:
			using FActionHandle = Core::FActionHandle;
			using FEventHandle = Core::FEventHandle;
			using FCollectionHandle = Core::FCollectionHandle;

			using FSubsonicEvent = Core::FSubsonicEvent;
			using FSubsonicEventActionDefinition = Core::FSubsonicEventActionDefinition;
			using FSubsonicEventCollectionDefinition = Core::FSubsonicEventCollectionDefinition;

			static const FName EditorName;

			FEventCollectionEditor() = default;
			virtual ~FEventCollectionEditor();

			virtual void RegisterTabSpawners(const TSharedRef<FTabManager>& TabManager) override;
			virtual void UnregisterTabSpawners(const TSharedRef<FTabManager>& TabManager) override;

			void Init(const EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& InitToolkitHost, USubsonicEventCollection& EventCollection);

			USubsonicEventCollection* GetEventCollection() const;

			// Selects the event row (not an action row) in the event tree for the given event name.
			void SelectEventInTree(FName EventName);

			void TryInvokeTab(FName TabName) const;

			/** IToolkit Interface */
			virtual FName GetToolkitFName() const override;
			virtual FText GetBaseToolkitName() const override;
			virtual FString GetWorldCentricTabPrefix() const override;
			virtual FLinearColor GetWorldCentricTabColorScale() const override;
			virtual const FSlateBrush* GetDefaultTabIcon() const override;
			virtual FLinearColor GetDefaultTabColor() const override;

			/** IAssetEditorInstance Interface */
			virtual FName GetEditorName() const override;

			/** FEditorUndoClient Interface */
			virtual void PostUndo(bool bSuccess) override;
			virtual void PostRedo(bool bSuccess) override { PostUndo(bSuccess); }

			/** FNotifyHook Interface */
			virtual void NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged) override;
			virtual void NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FEditPropertyChain* PropertyThatChanged) override;

		private:
			void TransactEvent(const Core::FEventHandle EventHandle, FText Description, TFunctionRef<void(FSubsonicEvent&)> TransactionFunc) const;
			void TransactEventCollection(FText Description, TFunctionRef<void(FSubsonicEventCollectionDefinition&)> TransactionFunc) const;

			TSharedRef<SWidget> InitEventTreeView();

			class FHandleVariant
			{
				TVariant<Core::FEventHandle, Core::FActionHandle> Handle;

				// Action-row handles shown under an event card. Owned by the event handle so each nested
				// action list view binds its ListItemsSource to a stable address the owning card keeps
				// alive: a tree rebuild allocates fresh handles while still-live cards retain their own,
				// so no list view ever reads freed storage. Empty for an action handle.
				TArray<TSharedPtr<FHandleVariant>> ActionRowHandles;

			public:
				const Core::FActionHandle& GetAction() const
				{
					checkf(IsAction(), TEXT("Must check that handle is action first"));
					return Handle.Get<Core::FActionHandle>();
				}

				TArray<TSharedPtr<FHandleVariant>>& GetActionRowHandles()
				{
					return ActionRowHandles;
				}

				const TArray<TSharedPtr<FHandleVariant>>& GetActionRowHandles() const
				{
					return ActionRowHandles;
				}

				const Core::FEventHandle& GetEvent() const
				{
					return Handle.IsType<Core::FActionHandle>()
						? Handle.Get<Core::FActionHandle>().Event
						: Handle.Get<Core::FEventHandle>();
				}

				bool IsAction() const
				{
					return Handle.IsType<Core::FActionHandle>();
				}

				bool IsEvent() const
				{
					return Handle.IsType<Core::FEventHandle>();
				}

				template <typename HandleType>
				void Set(HandleType NewHandle)
				{
					Handle.Set<HandleType>(MoveTemp(NewHandle));
				}
			};

			// Inserts action. If the handle variant points at an event, adds to end of event array.
			// If it points to an action, inserts before the given action.
			Core::FSubsonicEventActionDefinition* InsertAction(const FHandleVariant& InHandleVariant);

			// Appends a new action of the given concrete struct type to the end of the event's action
			// array, named from the event. Backs the event-level Add Action button's type menu.
			void AddActionOfType(const Core::FEventHandle EventHandle, const UScriptStruct* ActionStruct);

			// Inserts an independent copy of the action at the given handle immediately after it. Backs
			// the per-action-row duplicate button. Local rows only (the source is resolved local-first).
			void DuplicateAction(const Core::FActionHandle ActionHandle);

			// Adds a new event under a unique "NewEvent_N" name, refreshes the tree, selects the new row,
			// and drops its name text box into rename mode (focused, text selected) so the user can rename
			// it immediately. Backs the Add Event button.
			void AddEvent();

			// Inserts a deep copy of a picked event (bindings scrubbed for cross-collection use) under a
			// unique name, then drops it into inline rename. Backs the Add Event picker dropdown.
			void HandlePickEvent(FName EventName, const FSoftObjectPath& SourceCollection);

			// Returns an event name unique within the effective set: a named base used as-is when free, else
			// suffixed "_N"; an unnamed base yields "NewEvent_N".
			FName GenerateUniqueEventName(FName BaseName = NAME_None) const;

			// Selects a freshly added event and drops its name box into inline rename once the row realizes.
			void BeginInlineRename(FName EventName);

			// Moves an action to the position relative to TargetAction per the given DropZone.
			void MoveDroppedAction(const Core::FActionHandle& SourceAction, const FHandleVariant& HandleVariant, EItemDropZone DropZone);

			void BuildTransport();

			void ExecutePreviewEvent(const Core::FEventHandle& EventHandle);

			void InitBindings();

			using SHandleVariantTableRow = STableRow<TSharedPtr<FHandleVariant>>;

			// Currently, only supports actions. Could support dragging and ordering events in specialized view sorted by user-defined index in the future.
			TSharedRef<SHandleVariantTableRow> InitDraggableEventRow(TSharedPtr<FHandleVariant> HandleVariant, const TSharedRef<STableViewBase>& TableView);

			TSharedRef<ITableRow> OnEventTree_GenerateRow(TSharedPtr<FHandleVariant> HandleVariant, const TSharedRef<STableViewBase>& TableView);
			void OnEventTree_RowSelected(TSharedPtr<FHandleVariant> HandleVariant, ESelectInfo::Type SelectInfo);

			// Builds the widget content shared by an action row and an event card header (name widget,
			// the event buttons, and the trailing add/remove controls). IsHovered drives hover-revealed
			// controls; an event card header passes a predicate that is always true.
			TSharedRef<SWidget> BuildRowContent(const TSharedRef<FHandleVariant>& HandleRef, bool bIsInherited, bool bIsOverridden, TFunction<bool()> IsHovered);
			TSharedRef<SWidget> BuildEventCardHeader(const TSharedRef<FHandleVariant>& EventHandleRef);

			// Event card 3-dot overflow menu. Currently the favorite toggle item; room for future
			// per-event card actions.
			TSharedRef<SWidget> BuildEventOverflowMenu(FName EventName);

			// Event-level Add Action control: a green-plus button whose dropdown lists the available
			// action struct types (each with its editor icon); selecting one appends an instance.
			TSharedRef<SWidget> BuildAddActionButton(const TSharedRef<FHandleVariant>& EventHandleRef);
			TSharedRef<SWidget> BuildAddActionMenu(const Core::FEventHandle EventHandle);

			TSharedRef<ITableRow> OnEventList_GenerateCard(TSharedPtr<FHandleVariant> EventHandle, const TSharedRef<STableViewBase>& TableView);
			void OnEventList_SelectionChanged(TSharedPtr<FHandleVariant> EventHandle, ESelectInfo::Type SelectInfo);
			void OnActionList_SelectionChanged(TSharedPtr<FHandleVariant> ActionHandle, ESelectInfo::Type SelectInfo);

			void ExpandAllEvents();
			void CollapseAllEvents();

			void RebuildEventTree(bool bRebuildListView = false);

			// Rebuilds the event tree and force-refreshes the Variables and Inspector views so all three
			// re-derive their rows from the collection's current (effective) data. Shared by the
			// references-change path, undo, and the ancestor-change handler.
			void RefreshAllViews();

			// Resolves the authoring-collection path a favorite for EventName keys against: this collection
			// for local / overridden events, the authoring ancestor for inherited events.
			FSoftObjectPath GetFavoriteCollectionForEvent(FName EventName) const;

			// Per-user favorite state for an event, resolved through the editor subsystem.
			bool IsEventFavorited(FName EventName) const;
			void ToggleEventFavorite(FName EventName);

			// Pushes the edited collection's live events and references into the editor picker registry.
			void SyncCollectionToRegistry() const;

			void RestartAudition(bool bAutoEventsEnabled = true);
			void StartAudition();
			void StopAudition();
			void ToggleAudition();

			TStrongObjectPtr<USubsonicEventCollectionExecutor> PreviewExecutor;

			TSharedPtr<IDetailsView> EventTreeInspectorView;
			TSharedPtr<FTabManager::FStack> DetailsStack;
			TStrongObjectPtr<USubsonicEventTreeDetailsView> TreeDetailsView;

			TSharedPtr<FTabManager::FStack> EventTreeStack;

			TSharedPtr<IDetailsView> VariablesDetailsView;
			TSharedPtr<FTabManager::FStack> VariablesStack;
			TStrongObjectPtr<USubsonicCollectionVariablesView> VariablesView;

			TArray<TSharedPtr<FHandleVariant>> EventTreeRootHandles;
			TSharedPtr<SListView<TSharedPtr<FHandleVariant>>> EventListView;
			TArray<TWeakPtr<SListView<TSharedPtr<FHandleVariant>>>> ActionListViews;
			TSet<FName> CollapsedEventNames;
			bool bIsSyncingSelection = false;
			FString EventViewFilter;

			// When set, a freshly added event (AddEvent) should drop straight into rename mode. The row
			// generator stores the matching row's name text box in PendingRenameTextBox as it is built;
			// a polling timer started by AddEvent focuses that box and selects its text once realized,
			// then clears both fields. Decoupling the focus from row generation avoids registering a
			// timer mid-generation and survives row re-generation (virtualization / re-measure passes).
			FName PendingRenameEventName;
			TWeakPtr<SEditableTextBox> PendingRenameTextBox;

			// Event-tree inheritance state, rebuilt each RebuildEventTree. An event name is in
			// InheritedEventNames when it is contributed solely by an ancestor (no local entry); it is in
			// OverriddenEventNames when a local entry shadows an ancestor entry of the same name. Local-only
			// events appear in neither. The row generator reads these to render inherited rows disabled and
			// to drive the lock (override) / unlock (revert) toggle in the trash-icon slot.
			TSet<FName> InheritedEventNames;
			TSet<FName> OverriddenEventNames;

			// Value names of selectable actions in event tree view
			TArray<TSharedPtr<FString>> ActionComboValues;

			// Single property view of collection for use to capture bespoke property handles
			// for visualization in contexts outside of a contextual details layout/panel
			TSharedPtr<ISinglePropertyView> CollectionView;

			FDelegateHandle StaleBindingsDelegateHandle;

			// Subscription to this editor's own collection's OnAncestorSignatureChanged, fired when an
			// ancestor edit re-materializes this collection's inherited content. Refreshes the views.
			FDelegateHandle AncestorSignatureChangedHandle;

			// Tracks the last time each event was test-executed via the play button,
			// used to Lerp the button green and fade back to white.
			TMap<FName, double> EventExecuteLerpTimes;
		};
	} // namespace Editor
} // namespace UE::Subsonic