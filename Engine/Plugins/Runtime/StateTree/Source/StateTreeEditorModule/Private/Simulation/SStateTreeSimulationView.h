// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameplayTagContainer.h"
#include "Misc/FrameRate.h"
#include "Simulation/StateTreeSimulationUtils.h"
#include "Simulation/StateTreeSimulationExecution.h"
#include "StateTreeExecutionTypes.h"
#include "StateTreeTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/UniquePtr.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class FStateTreeViewModel;
class FStructOnScope;
class UStateTree;

namespace UE::StateTree::Editor::Simulation
{

class FSimulationExecution;
struct FActiveStatesChangedArgs;

/** One injectable event the active states can react to. */
struct FSimEventItem
{
	/** Event tag the active states listen for. */
	FGameplayTag Tag;

	/** Required payload struct type, or null if the event has no payload. */
	TObjectPtr<const UScriptStruct> PayloadStruct = nullptr;

	/** Editable FStateTreeEvent backing the payload popup (the source of truth). */
	FInstancedStruct EventData;

	/** Non-owning view of EventData handed to the structure details view. */
	TSharedPtr<FStructOnScope> EventScope;
};

/**
 * One row of the Task Completion list.
 * The list is categorised by state path: each distinct StatePath emits a header row (Task unset), followed by a row per task under it.
 */
struct FSimTaskListRow
{
	/** The task to display (valid only when IsHeader() is false). */
	UE::StateTree::ExecutionContext::FTaskCompletionInfo Task;

	/** StateTree asset that owns this task (used to call FinishTask). */
	TWeakObjectPtr<const UStateTree> TaskStateTree;

	/** Full path of the owning state, e.g. "Root/State1/Child". Non-empty for header rows only. */
	FString StatePath;

	/** Set when a finish request was sent; the value is the reported finish type. */
	TOptional<EStateTreeFinishTaskType> CachedFinishType;

	/** @return true if this row is a category header rather than a task. */
	bool IsHeader() const
	{
		return !StatePath.IsEmpty();
	}
};

/** One delegate dispatcher an active state is listening for. */
struct FSimDelegateItem
{
	/** Owner of the Dispatcher. */
	TWeakObjectPtr<const UStateTree> StateTree;

	/** Dispatcher that, when broadcast, can trigger an OnDelegate transition of an active state. */
	FStateTreeDelegateDispatcher Dispatcher;

	/** Human-readable name resolved from the editor data's compiled dispatchers. */
	FText DisplayName;
};

/**
 * Simulation tab content for the StateTree editor.
 * Simulation can only be started when the asset is successfully compiled and PIE is not running.
 * Starting PIE, compiling, or dirtying the asset stops any running simulation.
 */
class SSimulationView : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SSimulationView) {}
	SLATE_END_ARGS()

	SSimulationView();
	virtual ~SSimulationView() override;

	void Construct(const FArguments& InArgs, TSharedRef<FStateTreeViewModel> InStateTreeViewModel);

	//~ Begin SWidget interface
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	//~ End SWidget interface

private:
	/** True while a simulation is running (i.e. a runtime execution object exists). */
	bool IsSimulating() const
	{
		return SimulationExecution.IsValid();
	}

	/** Whether the asset can currently be simulated (compiled, not dirty, no PIE). */
	bool CanStartSimulation() const;

	bool IsSimulateButtonEnabled() const;
	FText GetSimulateButtonText() const;
	FReply OnSimulateClicked();
	FReply HandleStopClicked();

	void StartSimulation();
	void StopSimulation();
	void DestroySimulation();

	/** Selects the states currently active in the simulation so they are highlighted in the editor. */
	void HighlightActiveStates();

	//~ Section builders

	/** Builds the different action lists. */
	TSharedRef<SWidget> BuildActionSection();

	/** Builds the Event Injection list. */
	TSharedRef<SWidget> BuildEventInjectionSection();

	/** Builds the Task Completion list. */
	TSharedRef<SWidget> BuildTaskCompletionSection();

	/** Builds the Delegate Broadcast list. */
	TSharedRef<SWidget> BuildDelegateBroadcastSection();

	/** Builds the Tick split button + rate menu. */
	TSharedRef<SWidget> BuildActionToolbarSection();

	/** Visible while simulating, collapsed otherwise. */
	EVisibility GetSimulatingSectionVisibility() const;

	//~ Refresh
	void RefreshUI();

	/* Rebuilds all three simulation lists from the current active states. */
	void RefreshAllSimulationLists();
	void RefreshEventItems();
	void RefreshTaskItems();
	void RefreshDelegateItems();

	TSharedRef<ITableRow> GenerateEventRow(TSharedPtr<FSimEventItem> Item, const TSharedRef<STableViewBase>& OwnerTable);
	TSharedRef<ITableRow> GenerateTaskRow(TSharedPtr<FSimTaskListRow> Row, const TSharedRef<STableViewBase>& OwnerTable);
	TSharedRef<ITableRow> GenerateDelegateRow(TSharedPtr<FSimDelegateItem> Item, const TSharedRef<STableViewBase>& OwnerTable);

	/** Builds the widget for a single column of an event/delegate row. */
	TSharedRef<SWidget> MakeEventColumnWidget(const FName& ColumnName, TSharedPtr<FSimEventItem> Item);
	TSharedRef<SWidget> MakeDelegateColumnWidget(const FName& ColumnName, TSharedPtr<FSimDelegateItem> Item);

	//~ Event injection

	/** Builds the payload popup content: an FStateTreeEvent details view plus a Send button. */
	TSharedRef<SWidget> BuildEventPopupContent(TSharedPtr<FSimEventItem> Item);

	/** Injects the item's (edited) event into the running simulation and dismisses the popup. */
	void HandleSendEvent(TSharedPtr<FSimEventItem> Item);

	/** Broadcasts the item's dispatcher into the running simulation. */
	FReply HandleBroadcastDelegate(TSharedPtr<FSimDelegateItem> Item);

	/** Resolves a dispatcher to a display name using the editor data's compiled dispatchers. */
	FText ResolveDispatcherDisplayName(const FStateTreeDelegateDispatcher& Dispatcher) const;

	/** Marks the owning state of the task as completed. */
	FReply HandleMarkTaskStateCompleted(TSharedRef<FSimTaskListRow> Item, EStateTreeFinishTaskType FinishType);

	/** Advances the simulation by a single step using the configured tick rate. */
	FReply HandleTickClicked();

	/** Shown in the toolbar when a condition breakpoint is pending. */
	FText GetPendingConditionName() const;

	/** One-line description of the pending condition: state/transition + local index + node name. */
	FText GetPendingConditionDescription() const;

	/** Accepts the pending condition (evaluates to true) and hides the buttons until the next state change. */
	FReply HandleCondition(bool Accepted);

	/** False after the user has sent a condition response, until HandleActiveStatesChanged fires again. */
	bool IsConditionResponseEnabled() const;

	/** Get the text when the execution completed. */
	FText GetExecutionCompletedDescription() const;

	/** Active slot for the Tick/Condition SWidgetSwitcher. */
	int32 GetActionToolBarWidgetIndex() const;

	/** Builds the tick-rate dropdown menu (an SFrameRatePicker over the common frame rates). */
	TSharedRef<SWidget> BuildTickRateMenu();

	FFrameRate GetTickFrameRate() const
	{
		return TickFrameRate;
	}

	void SetTickFrameRate(FFrameRate InFrameRate);

	//~ Notifications

	/** PIE notifications. Starting PIE always cancels a running simulation. */
	void HandlePIEStarted(bool bIsSimulatingInEditor);

	/** Compiling any StateTree asset cancels a running simulation, since the compiled data may change. */
	void HandleStateTreeCompile(const UStateTree& StateTree);

	/** Editing the asset being simulated (e.g. undo/redo) cancels a running simulation. */
	void HandleAssetChanged();

	/** Fired on the game thread when the simulation's active states change. */
	void HandleActiveStatesChanged(const FActiveStatesChangedArgs& Args);

	TSharedPtr<FStateTreeViewModel> StateTreeViewModel;

	/** The simulation runtime. Non-null exactly while a simulation is running (see IsSimulating). */
	TUniquePtr<FSimulationExecution> SimulationExecution;

	/** Simulation state */
	FActiveStatesChangedArgs SimulationExecutionState;
	FText SimulationPendingConditionDescription;
	FText SimulationPendingConditionName;

	//~ Event Injection
	TArray<TSharedPtr<FSimEventItem>> EventItems;
	TSharedPtr<SListView<TSharedPtr<FSimEventItem>>> EventListView;
	/** Backing item for the free-form Send Event button; no preset tag or payload type. */
	TSharedPtr<FSimEventItem> CustomEventItem;

	//~ Task Completion (categorised by state path: header rows + task rows)
	TArray<TSharedPtr<FSimTaskListRow>> TaskItems;
	TSharedPtr<SListView<TSharedPtr<FSimTaskListRow>>> TaskListView;

	//~ Delegate Broadcast
	TArray<TSharedPtr<FSimDelegateItem>> DelegateItems;
	TSharedPtr<SListView<TSharedPtr<FSimDelegateItem>>> DelegateListView;

	//~ Tick/Condition switcher
	TSharedPtr<SWidgetSwitcher> ActionSectionWidgetSwitcher;
	TSharedPtr<SWidgetSwitcher> ActionToolbarWidgetSwitcher;

	/** True after either condition button is clicked; prevents double-sends until the next HandleActiveStatesChanged. */
	bool bConditionResponseSent = false;

	/** Frame rate applied per manual Tick click; its interval is the tick delta time. Defaults to 60 fps. */
	FFrameRate TickFrameRate = FFrameRate(60, 1);

	FDelegateHandle BeginPIEHandle;
	FDelegateHandle PostCompileHandle;
	FDelegateHandle AssetChangedHandle;
};
} //namespace UE::StateTree::Editor::Simulation
