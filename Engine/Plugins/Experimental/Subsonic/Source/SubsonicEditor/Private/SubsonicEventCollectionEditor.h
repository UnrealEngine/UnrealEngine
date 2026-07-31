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
#include "SubsonicValidation.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "Toolkits/IToolkitHost.h"
#include "UObject/StrongObjectPtrTemplates.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

class FUICommandList;
class IPropertyHandle;
class SEditableTextBox;
struct FSoftObjectPath;


namespace UE::Subsonic
{
	namespace Editor
	{
		struct FSubsonicEventCollectionClipboardData;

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

			// One action's findings from the most recent validation pass: the worst severity recorded
			// against it, and the message text of each finding, joined when more than one carried text.
			struct FActionDiagnostic
			{
				// Seeded below every severity that can be recorded, so accumulating the worst is a plain
				// maximum that does not depend on which finding arrived first or whether it carried text.
				Core::Validation::ESeverity Severity = Core::Validation::ESeverity::Info;
				FText Message;
			};

			// Re-runs the collection's data validation, replacing the cached row diagnostics and the
			// has-findings state with what was last reported.
			void RefreshValidationDiagnostics();

			// Findings the last pass recorded against the action at the given handle, or nullptr when it
			// has none. Omission does not indicate validity. Info-severity findings are discarded outright,
			// and a Warning / Error finding the pass could not attribute to a specific event and action
			// index raises bHasValidationFindings without being recorded against any row.
			const FActionDiagnostic* FindActionDiagnostic(const Core::FActionHandle& ActionHandle) const;

			// Inserts action. If the handle variant points at an event, adds to end of event array.
			// If it points to an action, inserts before the given action.
			Core::FSubsonicEventActionDefinition* InsertAction(const FHandleVariant& InHandleVariant);

			// Appends a new action of the given concrete struct type to the end of the event's action
			// array, named from the event. Backs the event-level Add Action button's type menu.
			void AddActionOfType(const Core::FEventHandle EventHandle, const UScriptStruct* ActionStruct);

			// Inserts an independent copy of the action at the given handle immediately after it. Backs
			// the per-action-row duplicate button. Local rows only (the source is resolved local-first).
			void DuplicateAction(const Core::FActionHandle ActionHandle);

			// Adds an independent copy of the event under a unique name and drops it into inline rename.
			// Resolves the source from the effective set, so duplicating an inherited row yields a local
			// event rather than a second override.
			void DuplicateEvent(FName EventName);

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

			// Applies a committed event-name edit: re-keys the Events map through its key handle inside one
			// transaction, migrates the per-user favorite, and rebuilds the tree. Returns the event's name
			// after the attempt -- the new name once the rename takes, the current one when the edit was
			// empty, unchanged, over-length, or rejected as a duplicate.
			FName CommitEventRename(const TSharedRef<FHandleVariant>& HandleRef, const TSharedPtr<IPropertyHandle>& EventNameProperty, const FText& NewText);

			// Reselects the event row and returns keyboard focus to the event list, deferred one tick.
			// Needed once an inline rename commits: SEditableTextBox clears keyboard focus on commit, and a
			// rename that takes rebuilds the tree and drops the list's selection, so the tab is left with
			// nothing focused -- arrow navigation and every edit chord stay dead until a row is clicked.
			void RestoreEventTreeFocus(FName EventName);

			// Selects the action row at the given handle once the owning event card and its nested action
			// list are realized. Sibling of SelectEventInTree for action rows, which live in the per-card
			// nested lists rather than in the event list.
			void SelectActionInTree(const Core::FActionHandle& ActionHandle);

			// Moves an action to the position relative to TargetAction per the given DropZone.
			void MoveDroppedAction(const Core::FActionHandle& SourceAction, const FHandleVariant& HandleVariant, EItemDropZone DropZone);

			// Event Tree edit commands. Mapped onto EventTreeCommands, which the event list and every
			// nested action list route their unhandled key presses through, and which backs the
			// right-click menu so each entry renders its own chord. Deliberately not mapped onto the
			// toolkit command list: that would take Ctrl+C / Ctrl+V from the Inspector and Variables
			// details panels, which have their own per-property copy and paste.
			void BindEventTreeCommands();
			TSharedPtr<SWidget> BuildEventTreeContextMenu();
			FReply HandleEventTreeKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent) const;

			// Whether one of the tree's own list views holds keyboard focus, as opposed to a control inside
			// a row. Gates the key handler: keys bubble up the focus path, so a press inside a row's event
			// name box reaches the list too, and several of the chords are bare keys that a text box leaves
			// unhandled on key-down.
			bool IsEventTreeListFocused() const;

			// The one selected row across the event list and every nested action list, or null when
			// nothing is selected. Every list is single-selection and the selection handlers keep at most
			// one row selected across all of them.
			TSharedPtr<FHandleVariant> GetSelectedHandle() const;

			void CopySelection() const;
			bool CanCopySelection() const;

			void CutSelection();
			bool CanCutSelection() const;

			// Removes the row at the given handle, dropping a deleted event's per-user favorite. Backs both
			// the per-row trash button (which targets its own row, hovered or not) and the Delete command
			// (which targets the selection).
			void DeleteHandle(const FHandleVariant& HandleVariant);
			void DeleteSelection();
			bool CanDeleteSelection() const;

			void DuplicateSelection();
			bool CanDuplicateSelection() const;

			void PasteFromClipboard();
			bool CanPasteFromClipboard() const;

			void RenameSelection();
			bool CanRenameSelection() const;

			// Adds every clipboard event under a unique name, then drops the first into inline rename.
			void PasteEvents(const FSubsonicEventCollectionClipboardData& ClipboardData);

			// Inserts every clipboard action into the event at InsertIndex (appending when the index is
			// past the end), rebuilds the pasted actions' transient editor state, and drops any binding
			// the destination cannot resolve.
			void PasteActions(const FSubsonicEventCollectionClipboardData& ClipboardData, const Core::FEventHandle& EventHandle, int32 InsertIndex);

			void BuildTransport();

			void ExecutePreviewEvent(const Core::FEventHandle& EventHandle);

			void InitBindings();

			using SHandleVariantTableRow = STableRow<TSharedPtr<FHandleVariant>>;

			// Currently, only supports actions. Could support dragging and ordering events in specialized view sorted by user-defined index in the future.
			TSharedRef<SHandleVariantTableRow> InitDraggableEventRow(TSharedPtr<FHandleVariant> HandleVariant, const TSharedRef<STableViewBase>& TableView);

			TSharedRef<ITableRow> OnEventTree_GenerateRow(TSharedPtr<FHandleVariant> HandleVariant, const TSharedRef<STableViewBase>& TableView);
			void OnEventTree_RowSelected(TSharedPtr<FHandleVariant> HandleVariant, ESelectInfo::Type SelectInfo);

			// Builds the widget content shared by an action row and an event card header (name widget,
			// the event buttons, and the trailing add/remove controls). IsHovered drives visibility of
			// hover-revealed controls.
			TSharedRef<SWidget> BuildRowContent(const TSharedRef<FHandleVariant>& HandleRef, bool bIsInherited, bool bIsOverridden, TFunction<bool()> IsHovered);
			TSharedRef<SWidget> BuildEventCardHeader(const TSharedRef<FHandleVariant>& EventHandleRef, const TSharedRef<SWidget>& ParentRow);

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

			// Each event card's nested action list, keyed by the event it renders, so a single action row
			// can be reached without scanning every card. Rebuilt as the cards regenerate; entries whose
			// card has been released pin to null.
			TMap<FName, TWeakPtr<SListView<TSharedPtr<FHandleVariant>>>> ActionListViews;
			TSet<FName> CollapsedEventNames;
			bool bIsSyncingSelection = false;
			FString EventViewFilter;

			FName PendingRenameEventName;
			TWeakPtr<SEditableTextBox> PendingRenameTextBox;

			// Action row awaiting selection once its card and nested list are realized. An index of
			// INDEX_NONE means nothing is pending.
			Core::FActionHandle PendingActionSelection;

			TSharedPtr<FUICommandList> EventTreeCommands;

			TSet<FName> InheritedEventNames;
			TSet<FName> OverriddenEventNames;

			TArray<TSharedPtr<FString>> ActionComboValues;

			TSharedPtr<ISinglePropertyView> CollectionView;

			FDelegateHandle AncestorSignatureChangedHandle;
			FDelegateHandle StaleBindingsDelegateHandle;

			TMap<FName, double> EventExecuteLerpTimes;
			TMap<Core::FActionHandle, FActionDiagnostic> ActionDiagnostics;

			bool bHasValidationFindings = false;
		};
	} // namespace Editor
} // namespace UE::Subsonic