// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Set.h"
#include "EditorUndoClient.h"
#include "Framework/Docking/TabManager.h"
#include "IDetailsView.h"
#include "Misc/Guid.h"
#include "Misc/NotifyHook.h"
#include "Misc/Optional.h"
#include "Misc/TVariant.h"
#include "SSubsonicSelectActionMenu.h"
#include "SubsonicActionEventViewCustomization.h"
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

class FEditPropertyChain;
class FUICommandList;
class IPropertyHandle;
class SEditableTextBox;
struct FSoftObjectPath;
enum class ESubsonicActionEventViewMode : uint8;


namespace UE::Subsonic::Core::DataStoreNames
{
	struct FAudioHandleSlot;
} // namespace UE::Subsonic::Core::DataStoreNames

namespace UE::Subsonic
{
	namespace Editor
	{
		class FSubsonicPreviewScene;
		class FSubsonicSubmixAnalyzerRack;
		class SSubsonicCollectionReferences;
		class SSubsonicEventCollectionViewport;
		struct FSubsonicEventCollectionClipboardData;

		namespace AudioHandleTypes
		{
			using FAudioHandleSlot = Core::DataStoreNames::FAudioHandleSlot;
		} // namespace AudioHandleTypes

		// The parameter an edit of a parameter store changed, as PropertyChain names it: the first property past the store's
		// bag that the bag holds, since the Details panel puts the bag's Value node between them. NAME_None if the chain ends
		// at the bag or its Value, as a paste over the whole bag does, which can change any of them.
		FName FindEditedParameterName(const FEditPropertyChain& PropertyChain);

		/**
		 * Asset editor toolkit for a collection: tabs for the event tree, details, variables,
		 * references, a Content Browser (see SubsonicContentBrowserTab.h), preview viewport and
		 * submix analyzer, an audition transport, the auto-audition drop-down and the Content
		 * Browser preview controls (see SSubsonicAuditionControls.h), a cross-collection
		 * event picker, clipboard and edit commands, and per-row validation diagnostics.
		 *
		 * The event tree is an SListView of event cards, each owning a nested SListView of action
		 * rows, rather than an STreeView. Action-row handles are owned by their event handle so
		 * each nested list binds to an address the owning card keeps alive -- a rebuild allocates
		 * fresh handles while live cards retain their own, so no list ever reads freed storage.
		 *
		 * Transactions. Every mutation goes through TransactEvent or TransactEventCollection, which
		 * open an FScopedTransaction and call Modify on the collection UObject -- never on the
		 * definition struct, which has no transaction identity of its own. Reaching for
		 * GetMutableDefinition outside those helpers applies the edit, fails to dirty the package,
		 * and is skipped by undo. Handles are resolved before the transaction opens so a stale
		 * handle pushes nothing.
		 *
		 * Undo lands in two places: the asset's PostEditUndo (which re-runs the cycle guard, prunes
		 * stale bindings silently, and propagates to loaded descendants) and the toolkit's PostUndo
		 * (which dismisses menus, refreshes views, re-syncs the registry, and prunes favorites
		 * orphaned by a reverted rename or delete -- favorites are per-user preference outside the
		 * transaction buffer, so undo cannot restore one it dropped).
		 *
		 * A refresh reached from inside a property-change or ancestor-edit dispatch is deferred through
		 * FTSTicker, because rebuilding a details panel inside the dispatch that triggered it tears
		 * the panel down mid-walk. PostUndo is not one of those -- the transaction has already been
		 * applied and the collection has already re-materialized by the time it runs -- so it
		 * refreshes inline. Either way, anything that must observe a refreshed view waits a tick,
		 * which is why pending rename and selection are tracked as state rather than applied inline.
		 *
		 * Edit commands are mapped onto a widget-local command list that the lists route unhandled
		 * keys through, deliberately NOT the toolkit command list -- that would take Ctrl+C and
		 * Ctrl+V from the details panels, which have their own per-property copy and paste. The key
		 * handler is gated on one of the tree's lists holding focus, because keys bubble from
		 * inside a row and several chords are bare keys a text box leaves unhandled.
		 *
		 * Inherited rows are read-only. Their property handles bind into the authoring ancestor and
		 * render disabled, so an inherited row looks like a local one but is non-interactive; an
		 * override toggle on the event row or the parameter row copies the ancestor's entry into local
		 * storage, and reverting drops the local copy. Editing a parent dirties every loaded
		 * descendant, since their materialized inherited values must follow.
		 *
		 * Names. Adding an action, or changing its type, leaves a handle member (see SubsonicAudioHandleTypes.h) without a
		 * name unless the type change carries one over. The member's selector on the action's card then asks for the
		 * name, and leaving it without one undoes the add or the type change, so no action is left unnamed. That
		 * undo waits for the edit to be the latest; after another edit the action stays, unnamed, as undoing back to
		 * it would undo the other edit too.
		 */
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

			// Audition

			// Starts the audition, firing the auto-audition events, unless one runs.
			void StartAudition();

			void StopAudition();

			bool IsAuditioning() const;

			// Fires the event, starting the audition without auto-audition events when none runs.
			void ExecutePreviewEvent(const Core::FEventHandle& EventHandle);

			// The running audition's executor, or null.
			USubsonicEventCollectionExecutor* GetAuditionExecutor() const;

			// Sends a local action's authored values to the running audition, through the hook its consumer registration
			// names (see FSoundContainerConsumer::PushAuditionValues).
			void PushActionParametersToAudition(const Core::FActionHandle& ActionHandle);

		private:
			void TransactEvent(const Core::FEventHandle EventHandle, FText Description, TFunctionRef<void(FSubsonicEvent&)> TransactionFunc) const;
			void TransactEventCollection(FText Description, TFunctionRef<void(FSubsonicEventCollectionDefinition&)> TransactionFunc) const;

			TSharedRef<SWidget> InitEventTreeView();
			TSharedRef<SWidget> InitReferencesView();

			// The Variables tab's content: the Details view of the collection's parameters and audio objects (see
			// FCollectionVariablesDetailCustomization), where a click beside the rows drops the audio object selection.
			TSharedRef<SWidget> InitVariablesView();

			// Applies a rename made in the Variables tab's audio object rows (see AudioHandleTypes) as one undoable edit.
			void RenameAudioObject(const UScriptStruct& HandleType, FName OldName, FName NewName);

			// Undoes, on the next tick, an edit made in the Variables tab that gave a collection parameter the name of
			// an event, and says why. Parameters that held such a name before the edit, as when an inherited event takes
			// it later, are left to validation. Records the parameter names for the next edit.
			void RevertParameterNameClashes();

			// Runs RefreshAudioObjects on the next tick, once however often it is asked in one frame. Deferred because an
			// edit can come from one of the Variables tab's own rows, which the refresh can replace.
			void ScheduleAudioObjectsRefresh();

			// Rebuilds the Variables tab when what its audio object rows would show, or its parameter rows' findings, have
			// changed, and refreshes the Details panel while it shows an audio object. A selected name that no longer exists
			// hands the panel back to the Event Tree. The tab is not rebuilt otherwise, because a rebuild replaces every row,
			// the parameter field being edited among them. Also refreshes the Event Tree's findings.
			void RefreshAudioObjects();

			// Shows the audio object Name in the Details panel, taking the panel from the Event Tree's selection, or gives the
			// panel back to the Event Tree for NAME_None. The Variables tab reports its audio object selection here.
			void ShowAudioObjectInDetails(FName Name);

			// Reference mutation lives here rather than in the References tab so the toolkit keeps
			// ownership of the transaction, the cycle guard and the resulting refresh. Each mirrors what
			// USubsonicEventCollection::PostEditChangeChainProperty runs for a references edit made
			// through a details panel, which a bespoke widget never reaches.
			void AddCollectionReference(const FSoftObjectPath& CollectionPath);
			void RemoveCollectionReference(USubsonicEventCollection& Reference);

			// Republishes the collection's parent set to the editor registry and schedules the view
			// rebuild a reference edit implies.
			void HandleCollectionReferencesChanged();

			class FHandleVariant
			{
				TVariant<Core::FEventHandle, Core::FActionHandle> Handle;

				// Action-row handles shown under an event card. Owned by the event handle so each nested
				// action list view binds its ListItemsSource to a stable address the owning card keeps
				// alive: a tree rebuild allocates fresh handles while still-live cards retain their own,
				// so no list view ever reads freed storage. Empty for an action handle.
				TArray<TSharedPtr<FHandleVariant>> ActionRowHandles;

				// Inline event view for an action row whose struct registered one, resolved once per
				// rebuild; null for event handles and unregistered action types.
				TSharedPtr<ISubsonicActionEventViewCustomization> Customization;
				FActionEventViewContext CustomizationContext;

			public:
				const Core::FActionHandle& GetAction() const
				{
					checkf(IsAction(), TEXT("Must check that handle is action first"));
					return Handle.Get<Core::FActionHandle>();
				}

				const TSharedPtr<ISubsonicActionEventViewCustomization>& GetCustomization() const
				{
					return Customization;
				}

				const FActionEventViewContext& GetCustomizationContext() const
				{
					return CustomizationContext;
				}

				void SetCustomization(TSharedPtr<ISubsonicActionEventViewCustomization> InCustomization, FActionEventViewContext InContext)
				{
					Customization = MoveTemp(InCustomization);
					CustomizationContext = MoveTemp(InContext);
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

			// Findings the last pass recorded against the action at the given handle, or nullptr when it has none.
			const FActionDiagnostic* FindActionDiagnostic(const Core::FActionHandle& ActionHandle) const;

			// Findings the last pass recorded against the event but no action of it, such as a name it shares with a
			// collection parameter, or nullptr when it has none.
			const FActionDiagnostic* FindEventDiagnostic(FName EventName) const;

			Core::FSubsonicEventActionDefinition* InsertAction(const FHandleVariant& InHandleVariant);

			// Appends an action of ActionStruct to the event, and asks for its name when it has a handle member (see
			// BeginActionNameRequest).
			void AddActionOfType(const Core::FEventHandle EventHandle, const UScriptStruct* ActionStruct);

			// Asks for a name for the first handle member of the action at ActionHandle that holds none, on the action's
			// card, and expands the card so it shows. The latest transaction is taken as the edit to undo when no name
			// is given, so this belongs right after the edit that added or retyped the action. Returns whether a member
			// was without a name.
			bool BeginActionNameRequest(const Core::FActionHandle& ActionHandle);

			// Whether the handle member PropertyName of the action at ActionHandle is the one being asked for.
			bool IsActionNameRequested(const Core::FActionHandle& ActionHandle, FName PropertyName) const;

			// Ends the request for PropertyName of the action at ActionHandle without a name, and on the next tick undoes
			// the edit that began it, unless another edit has followed.
			void DeclineActionNameRequest(const Core::FActionHandle& ActionHandle, FName PropertyName);

			// Sets the handle member PropertyName of the action at ActionHandle to NewName, as one undoable edit that
			// rebinds and propagates like a Details edit.
			void SetActionName(const Core::FActionHandle& ActionHandle, FName PropertyName, FName NewName);

			// Inserts an independent copy of the action at the given handle immediately after it.
			void DuplicateAction(const Core::FActionHandle ActionHandle);

			// Adds an independent copy of the event under a unique name and drops it into inline rename.
			void DuplicateEvent(FName EventName);

			// Adds a new event under a unique "NewEvent_N" name, refreshes the editor, and selecting the new
			// row. Focuses and selects the event's name so the user can immediately perform an edit.
			void AddEvent();

			// Inserts a deep copy of a picked event (bindings scrubbed for cross-collection use) from
			// the "Add Existing Event" flow under a unique name, then drops it into inline rename.
			void HandlePickEvent(FName EventName, const FSoftObjectPath& SourceCollection);

			// Returns an event name unique within the effective set: a named base used as-is when free, else
			// suffixed "_N"; an unnamed base yields "NewEvent_N". A name a collection parameter holds is not free,
			// since events and collection parameters share one namespace, and neither is one of ReservedNames, such as
			// the handle names a pasted event's actions bind.
			FName GenerateUniqueEventName(FName BaseName = NAME_None, TConstArrayView<FName> ReservedNames = {}) const;

			// Why Text cannot rename the event OldName, or empty text when nothing is wrong with it: too long, or a
			// name a collection parameter, names included, already holds.
			FText GetEventRenameError(const FString& Text, FName OldName) const;

			// Selects a freshly added event and drops its name box into inline rename once the row realizes.
			void BeginInlineRename(FName EventName);

			// Applies a committed event-name edit
			FName CommitEventRename(const TSharedRef<FHandleVariant>& HandleRef, const TSharedPtr<IPropertyHandle>& EventNameProperty, const FText& NewText);

			// Reselects the event row and returns keyboard focus to the event list, deferred one tick.
			void RestoreEventTreeFocus(FName EventName);

			// Points the Inspector at the action with the given handle, expands its card, and selects its row in the Event Tab,
			// giving the row's list keyboard focus when bTakeKeyboardFocus is set.
			void SelectActionInTree(const Core::FActionHandle& ActionHandle, bool bTakeKeyboardFocus = true);

			// Selects PendingActionSelection's row once its card and nested list are realized, giving up
			// after two seconds.
			void SelectPendingActionWhenRealized(bool bTakeKeyboardFocus);

			// Whether the user's view mode for the action's struct is Simple (the default). False when the
			// handle resolves no action type.
			bool IsActionEventViewSimple(const Core::FActionHandle& ActionHandle) const;

			// Whether the row renders its inline event view: an action row with a customization, in Simple mode.
			bool IsActionEventViewActive(const FHandleVariant& HandleVariant) const;

			// Whether the row has a body to expand or collapse: the view is active, and the customization shows one
			// for the action as it stands.
			bool HasActionBody(const FHandleVariant& HandleVariant) const;

			// Whether the row's body shows: the row has one, and the user's toggle (or, absent one, the
			// customization's default) has it expanded.
			bool IsActionBodyVisible(const FHandleVariant& HandleVariant) const;

			// The row's ActionBodyExpansionOverrides key. Null when the handle resolves no action.
			const Core::FSubsonicEventActionBase* GetActionBodyExpansionKey(const FHandleVariant& HandleVariant) const;

			void SetActionEventViewMode(FName ActionStructName, ESubsonicActionEventViewMode Mode);

			// The mutation policy for writes made through an inline event view. Runs inside the edit's
			// transaction, so everything it touches lands in the same undo entry.
			void HandleActionEventViewMutated(const Core::FActionHandle& ActionHandle, EActionEventViewMutation Mutation);


			// Runs the edited local action's OnPostEditChange, rebuilding its rows when the action asks.
			void NotifyActionEdited(const Core::FActionHandle& ActionHandle, bool bIsInteractive);

			// Selects the row without foregrounding the Details tab, so the Inspector follows the card.
			// Skips an already-selected row: reselecting would re-run the Inspector's synchronous refresh.
			void SelectActionRowInList(TWeakPtr<FHandleVariant> WeakHandle);

			// Rebuilds the tree and refreshes the Inspector on the next tick, restoring the inspected
			// action row's highlight without taking keyboard focus.
			void RequestActionEventViewRefresh();

			// Moves an action into TargetHandle's event: an action handle inserts on the side of that
			// action described (EItemDropZone::OntoItem is treated as before), an event handle appends.
			void MoveDroppedAction(const Core::FActionHandle& SourceAction, const FHandleVariant& TargetHandle, EItemDropZone DropZone);

			void BindEventTreeCommands();
			TSharedPtr<SWidget> BuildEventTreeContextMenu();
			FReply HandleEventTreeKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent) const;

			// Whether one of the tree's own list views holds keyboard focus, as opposed to a control inside a row.
			bool IsEventTreeListFocused() const;

			// Returns handle to selected event or row.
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

			// Inserts every clipboard action into the event at InsertIndex (appending when the index is past the end)
			void PasteActions(const FSubsonicEventCollectionClipboardData& ClipboardData, const Core::FEventHandle& EventHandle, int32 InsertIndex);

			void BuildTransport();

			// The Auto-Audition Events drop-down's menu, after the transport (see SSubsonicAuditionControls.h).
			TSharedRef<SWidget> BuildAutoAuditionMenu();

			// The Preview Event drop-down's menu, after the separator past the auto-audition drop-down.
			TSharedRef<SWidget> BuildPreviewEventMenu();

			void InitBindings();

			using SHandleVariantTableRow = STableRow<TSharedPtr<FHandleVariant>>;

			// Currently, only supports actions. Could support dragging and ordering events in specialized view sorted by user-defined index in the future.
			TSharedRef<SHandleVariantTableRow> InitDraggableEventRow(TSharedPtr<FHandleVariant> HandleVariant, const TSharedRef<STableViewBase>& TableView);

			TOptional<EItemDropZone> HandleRow_CanAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone InitZone, TSharedPtr<FHandleVariant> TargetVariant) const;
			FReply HandleRow_AcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone, TSharedPtr<FHandleVariant> TargetVariant);

			// Surfaces an already-open tab in its stack. Unlike TryInvokeTab this never reopens a tab
			// the user closed, and never takes keyboard focus.
			void ForegroundTab(FName TabName) const;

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

			// Event-level Add Action control, above the card's action list: a green-plus button whose dropdown
			// (SSubsonicSelectActionMenu) lists the available action struct types by group, with a search box;
			// picking one appends an instance. An action row's type picker opens the same menu on the action's
			// own type, and picking another replaces the action with a default instance of it.
			TSharedRef<SWidget> BuildAddActionButton(const TSharedRef<FHandleVariant>& EventHandleRef);
			TSharedRef<SWidget> BuildActionTypeMenu(const UScriptStruct* SelectedActionStruct, SSubsonicSelectActionMenu::FOnActionStructPicked OnPicked);

			// The action row's header: the sentence of its header format (see SubsonicActionHeader.h), which places
			// TypePicker, handle selectors and asset pickers among its words.
			TSharedRef<SWidget> BuildActionHeader(const TSharedRef<FHandleVariant>& ActionHandleRef, const TSharedRef<SWidget>& TypePicker);

			// The selector of the action row's handle member Slot.
			TSharedRef<SWidget> BuildActionHandleSelector(const TSharedRef<FHandleVariant>& ActionHandleRef, const AudioHandleTypes::FAudioHandleSlot& Slot);

			// An edit context for the action at ActionHandle, whose writes follow the mutation policy of a card edit.
			FActionEventViewContext MakeActionEditContext(const Core::FActionHandle& ActionHandle);

			TSharedRef<ITableRow> OnEventList_GenerateCard(TSharedPtr<FHandleVariant> EventHandle, const TSharedRef<STableViewBase>& TableView);
			void OnEventList_SelectionChanged(TSharedPtr<FHandleVariant> EventHandle, ESelectInfo::Type SelectInfo);
			void OnActionList_SelectionChanged(TSharedPtr<FHandleVariant> ActionHandle, ESelectInfo::Type SelectInfo);

			// Drops the tree's selection whichever of its lists holds it, and points the Details tab at
			// nothing. A user's clear also makes the analyzer tab the foreground tab to ensure it is above
			// the details tab (as they share the same default stack); a Direct one leaves the tabs alone.
			void ClearEventTreeSelection(ESelectInfo::Type SelectInfo = ESelectInfo::OnMouseClick);

			void ExpandAllEvents();
			void CollapseAllEvents();

			// Re-measures the event list after a card height change, so its scrollbar updates.
			void RefreshEventListLayout();

			// A card's action list generated its rows, so the cards are re-measured at their real height.
			void OnActionListRowsGenerated();

			// Drops PendingEventListScrollOffset once the list holds a scroll offset of its own.
			void OnEventListRowsGenerated();

			void RebuildEventTree(bool bRebuildListView = false);

			// Rebuilds the event tree and force-refreshes the Variables, Details and References views so
			// all four re-derive their rows from the collection's current (effective) data.
			void RefreshAllViews();

			// Resolves the authoring-collection path a favorite for EventName keys against: this collection
			// for local / overridden events, the authoring ancestor for inherited events.
			FSoftObjectPath GetFavoriteCollectionForEvent(FName EventName) const;

			// Per-user favorite state for an event, resolved through the editor subsystem.
			bool IsEventFavorited(FName EventName) const;
			void ToggleEventFavorite(FName EventName);

			// Pushes the edited collection's local events, parameters, and references into the editor picker registry.
			void SyncCollectionToRegistry() const;

			// Refreshes the views after the collection is edited outside this editor, such as from a script.
			void HandleCollectionEdited(const USubsonicEventCollection& EditedCollection);

			// Rebuilds every view on the next tick, once however many requests arrive before it.
			void RequestRefreshAllViews();

			// Selects the Inspector's target in the event tree again, after a rebuild dropped the row highlight.
			void RestoreSelectionFromInspector();

			// Whether the private local event EventName overrides one its parent has private, so it can't be made public.
			bool IsEventPromotionBlocked(FName EventName) const;

			void RestartAudition(bool bAutoEventsEnabled = true);
			void ToggleAudition();

			// Called before a parameter binding is added, changed or removed. While an audition is running, asks
			// whether to stop it and go ahead, and stops it if the user agrees. Returns whether the edit may go ahead.
			bool ConfirmBindingEdit();

			// Stands up the preview scene and its audio device on first use rather than on open. Any of
			// the Viewport tab, the Output tab or an audition is a first use, and the default layout
			// spawns both tabs, so a device is only avoided by a layout that has closed them.
			TSharedRef<FSubsonicPreviewScene> GetOrCreatePreviewScene();

			// Null when the preview device could not be created, in which case there is nothing to
			// analyze and the tab is left empty.
			TSharedPtr<FSubsonicSubmixAnalyzerRack> GetOrCreateSubmixAnalyzerRack();

			// Silences the preview device while the editor is unfocused, unless the level editor's
			// background audio setting says otherwise. Preview sounds ignore the engine's own focus
			// ducking, so audition would otherwise keep playing into another application.
			void HandleApplicationActivationChanged(bool bIsActive);

			// Swaps the preview scene onto a new audio device once a PIE session has finished, a session
			// having left the previous one unable to start a source. The scene, its emitter and the
			// viewport watching them are kept, so camera framing and emitter placement survive.
			// Workaround -- the underlying fault is in the editor's PIE teardown.
			void HandleEndPIE(const bool bIsSimulatingInEditor);

			TStrongObjectPtr<USubsonicEventCollectionExecutor> PreviewExecutor;

			TSharedPtr<FSubsonicPreviewScene> PreviewScene;
			TSharedPtr<FSubsonicSubmixAnalyzerRack> SubmixAnalyzerRack;
			TSharedPtr<SSubsonicEventCollectionViewport> ViewportWidget;
			FDelegateHandle ApplicationActivationHandle;
			FDelegateHandle EndPIEHandle;

			TSharedPtr<IDetailsView> EventTreeInspectorView;
			TStrongObjectPtr<USubsonicEventTreeDetailsView> TreeDetailsView;

			// What the Details panel shows while an audio object is selected, in place of TreeDetailsView.
			TStrongObjectPtr<USubsonicAudioObjectDetailsView> AudioObjectDetailsView;
			bool bIsInspectingAudioObject = false;

			TSharedPtr<IDetailsView> VariablesDetailsView;
			TStrongObjectPtr<USubsonicCollectionVariablesView> VariablesView;

			TSharedPtr<SSubsonicCollectionReferences> ReferencesWidget;

			bool bIsAudioObjectsRefreshScheduled = false;

			// The collection's own parameter names after its last edit, so RevertParameterNameClashes can tell a
			// parameter an edit renamed or added from one that held its name before.
			TSet<FName> KnownParameterNames;

			TArray<TSharedPtr<FHandleVariant>> EventTreeRootHandles;
			TSharedPtr<SListView<TSharedPtr<FHandleVariant>>> EventListView;

			// Each event card's nested action list, keyed by the event it renders, so a single action row
			// can be reached without scanning every card. Rebuilt as the cards regenerate; entries whose
			// card has been released pin to null.
			TMap<FName, TWeakPtr<SListView<TSharedPtr<FHandleVariant>>>> ActionListViews;
			TSet<FName> CollapsedEventNames;

			// Per-row body expansion the user chose with the chevron, Expand / Collapse All, or a header
			// drop, keyed by the action's instanced-struct memory: a reorder, insert or delete relocates an
			// action without reallocating it, so the choice follows the action rather than its index, while a
			// duplicate or paste allocates anew and starts at the default. Pruned to live addresses on every
			// rebuild and emptied on undo / redo, which reallocate every action and can reuse a freed address
			// for a different one. Transient; an absent row uses its customization's default.
			TMap<const Core::FSubsonicEventActionBase*, bool> ActionBodyExpansionOverrides;

			// Collapses every refresh request made before the next tick into one rebuild.
			bool bIsActionEventViewRefreshPending = false;
			bool bIsSyncingSelection = false;
			FString EventViewFilter;

			FName PendingRenameEventName;
			TWeakPtr<SEditableTextBox> PendingRenameTextBox;

			// Action row awaiting selection once its card and nested list are realized. An index of
			// INDEX_NONE means nothing is pending.
			Core::FActionHandle PendingActionSelection;

			// The handle member being asked for, and the edit to undo when no name is given (see BeginActionNameRequest).
			struct FActionNameRequest
			{
				Core::FActionHandle Action;
				FName PropertyName;
				FGuid TransactionId;
			};

			// Unset while no name is being asked for.
			TOptional<FActionNameRequest> ActionNameRequest;

			// The scroll offset from before a rebuild, restored if the under-sized first pass snapped the list to the top.
			TOptional<float> PendingEventListScrollOffset;

			TSharedPtr<FUICommandList> EventTreeCommands;

			TSet<FName> InheritedEventNames;
			TSet<FName> OverriddenEventNames;


			TSharedPtr<ISinglePropertyView> CollectionView;

			FDelegateHandle AncestorSignatureChangedHandle;
			FDelegateHandle CollectionEditedHandle;
			bool bIsRefreshAllViewsPending = false;
			bool bIsSelectionRestorePending = false;
			FDelegateHandle StaleBindingsDelegateHandle;

			TMap<FName, double> EventExecuteLerpTimes;
			TMap<Core::FActionHandle, FActionDiagnostic> ActionDiagnostics;
			TMap<FName, FActionDiagnostic> EventDiagnostics;

			bool bHasValidationFindings = false;
		};
	} // namespace Editor
} // namespace UE::Subsonic
