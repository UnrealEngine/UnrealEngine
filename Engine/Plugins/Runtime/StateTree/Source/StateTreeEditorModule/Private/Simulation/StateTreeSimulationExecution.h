// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameplayTagContainer.h"
#include "HAL/CriticalSection.h"
#include "HAL/Event.h"
#include "StateTreeDelegate.h"
#include "StateTreeExecutionContextTypes.h"
#include "StateTreeSimulationContext.h"
#include "StateTreeSimulationUtils.h"
#include "StateTreeTypes.h"
#include "StructUtils/StructView.h"
#include "Templates/Function.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Async/Future.h"
#include <atomic>

class UStateTree;
struct FStateTreeExecutionContext;
struct FStateTreeMinimalExecutionContext;
struct FStateTreeReadOnlyExecutionContext;

#if WITH_STATETREE_DEBUG
namespace UE::StateTree::Debug { struct FNodeDelegateArgs; }
#endif

namespace UE::StateTree::Editor::Simulation
{

/** Outcome of the current simulation thread state, used by the UI. */
enum class EActionStatus : uint8
{
	/** No simulation is running, or the thread is waiting for the next tick. */
	Completed,

	/** The thread is paused at a condition breakpoint; call ResumeCondition() to advance it. */
	Pending,

	/** The thread is stopped. */
	Stopped,
};

/** */
struct FActiveStatesChangedArgs
{
	/** Active frames (states per frame, no task status). */
	TArray<FActiveFrame> ActiveFrames;

	/** Per-state task completion status, as returned by FStateTreeReadOnlyExecutionContext::GetCompletionStatus(). */
	TArray<UE::StateTree::ExecutionContext::FStateCompletionInfo> CompletionStatus;

	/** Current execution context run status. */
	EStateTreeRunStatus RunStatus = EStateTreeRunStatus::Unset;

	/** Current thread lifecycle state. */
	EActionStatus Action = EActionStatus::Completed;

	/** When Action == Pending, the node pending the action. */
	TOptional<FActiveNode> PendingNode;
};

DECLARE_MULTICAST_DELEGATE_OneParam(FOnActiveStatesChanged, const FActiveStatesChangedArgs&);

/**
 * Owns the runtime of a single editor StateTree simulation: the transient instance data (USimulationContext) and the simulation thread that drives it.
 *
 * Threading model and synchronization:
 * - A single worker thread runs the execution context and processes commands sent by the UI thread.
 * - Public API functions push command to the worker thread and return immediately; the commands are processed asynchronously.
 * - `AnyThreadCS` protects members suffixed with `_AnyThread` that can be read/written from both the UI thread and the simulation thread.
 *   `CommandEvent` is used to wake the simulation when a new command is available or to resume from a debug breakpoint.
 * - OnActiveStatesChanged is triggered when the simulation reaches the `WaitingForTick` (tick processed) or `Pending` (paused on a condition breakpoint).
 */
class FSimulationExecution
{
public:
	/**
	 * Construct a simulation execution object for `InStateTree`. Call `Start()` to begin execution.
	 * @param InStateTree - The StateTree asset to simulate. Edits to the asset will cause the simulation to stop externally.
	 */
	explicit FSimulationExecution(TNotNull<const UStateTree*> InStateTree);
	/** Tears down the simulation thread and transient data. Blocks until the simulation has stopped. */
	~FSimulationExecution();

	FSimulationExecution(const FSimulationExecution&) = delete;
	FSimulationExecution& operator=(const FSimulationExecution&) = delete;

	/** @return true while the runtime holds valid instance data. */
	bool IsValid() const
	{
		return SimulationContext_ReadOnly.IsValid() && StateTree_ReadOnly.IsValid();
	}

	/**
	 * Starts the StateTree Execution Context.
	 * Creates the simulation thread (if not already started) and sends a Start command to the simulation thread.
	 * Returns immediately; The command is processed asynchronously and notifies via OnActiveStatesChanged.
	 */
	void Start();

	/**
	 * Ticks the StateTree Execution Context.
	 * Sends the Tick command to the simulation thread with the given `DeltaTime`.
	 * Returns immediately; The command is processed asynchronously and notifies via OnActiveStatesChanged.
	 * @param DeltaTime - Simulation time delta to apply for this tick.
	 */
	void Tick(float DeltaTime);

	/**
	 * Stops the StateTree Execution Context.
	 * Sends the Stop command to the simulation thread and destroy the simulation thread after the command is processed.
	 * Returns immediately; The command is processed asynchronously and notifies via OnActiveStatesChanged.
	 */
	void Stop();

	/**
	 * Resume execution when the simulation is paused at a condition breakpoint.
	 * Sends the ResumeCondition command to the simulation thread.
	 * Returns immediately; The command is processed asynchronously and notifies via OnActiveStatesChanged.
	 */
	void ResumeCondition(FActiveNode ConditionNode, bool AcceptCondition);

	/**
	 * Injects an event into the StateTree Execution Context.
	 * Sends the SendEvent command to the simulation thread.
	 * Returns immediately; The command is processed asynchronously.
	 */
	void SendEvent(const FGameplayTag& Tag, FConstStructView Payload, FName Origin);

	/**
	 * Broadcasts a delegate dispatcher into the StateTree Execution Context.
	 * Sends the BroadcastDelegate command to the simulation thread.
	 * Returns immediately; The command is processed asynchronously.
	 */
	void BroadcastDelegate(TNotNull<const UStateTree*> StateTree, const FStateTreeDelegateDispatcher& Dispatcher);

	/**
	 * Finish a running task.
	 * Sends the FinishTask command to the simulation thread.
	 * Returns immediately; The command is processed asynchronously.
	 */
	void FinishTask(TNotNull<const UStateTree*> StateTree, FStateTreeIndex16 TaskIndex, EStateTreeFinishTaskType FinishType);

	/** Fired on the game thread each time ActiveStates_AnyThread is updated. */
	FOnActiveStatesChanged& GetOnActiveStatesChanged()
	{
		check(OnActiveStatesChangedDelegate.IsValid());
		return *OnActiveStatesChangedDelegate;
	}

	/**
	 * Blocks until the simulation thread has processed every command sent so far and waits for the next one, is paused at a condition,
	 * or has exited. For callers on the game thread that need each command's result before going on: OnActiveStatesChanged is
	 * broadcast on the game thread, so it cannot fire while such a caller waits. While the thread is paused at a condition, only
	 * ResumeCondition lets it go on: after any other command it stays paused with that command queued, and this times out.
	 * @return false if that did not happen within TimeoutSeconds.
	 */
	bool WaitUntilIdle(double TimeoutSeconds) const;

	/** @return the state the simulation thread reported last, the one OnActiveStatesChanged is broadcast with. */
	FActiveStatesChangedArgs GetLastReportedState() const;

	/**
	 * @return the last reported state with the tasks' status read from the instance data now, so it includes tasks finished since.
	 * Call it only after WaitUntilIdle. While the thread waits at a condition the reported state is returned as is: that thread
	 * holds the instance data, and no task can be finished until the condition is resolved.
	 */
	FActiveStatesChangedArgs GetCurrentState() const;

private:
	/**
	 * Internal simulation lifecycle states.
	 * These represent the coarse state of the simulation thread and are used to synchronise between the UI thread and the simulation.
	 */
	enum class EWorkerState : uint8
	{
		NotStarted,
		Processing,      // Actively running Start or Tick.
		WaitingForTick,  // Idle, ready for the next Tick or Stop command.
		Pending,         // Paused inside HandleTestCondition_SimulationThread at a condition breakpoint.
		Stopped,         // Thread has exited and ExecutionContext.Stop() has been called.
	};

	/**
	 * Commands that can be posted to the simulation from the UI thread.
	 * Each command is processed sequentially by the simulation in the main loop.
	 */
	enum class ECommand : uint8
	{
		Start = 0,	//Execute FStateTreeExecutionContext.Start().
		Tick = 1,	//Execute FStateTreeExecutionContext.Tick(DeltaTime).
		ResumeCondition = 2, //Resume the thread from a condition breakpoint.
		Stop = 3,	//Execute FStateTreeExecutionContext.Stop(), then exit.
		BroadcastDelegate = 4,	//Execute FStateTreeExecutionContext.BroadcastDelegate()
		FinishTask = 5,	//Execute FStateTreeExecutionContext.FinishTask()
		SendEvent = 6,	//Execute FStateTreeExecutionContext.SendEvent()
	};

	/** Represents a queued command for the simulation thread. */
	struct FCommand
	{
		//~ Per-command payload types.
		//~The variant index maps 1:1 to ECommand:
		struct FStart {};
		struct FTick
		{
			float DeltaTime = 0.0f;
		};
		struct FResumeCondition
		{
			FActiveNode ConditionNode;
			bool bConditionResult = true;
		};
		struct FStop {};
		struct FBroadcastDelegate
		{
			TWeakObjectPtr<const UStateTree> StateTree;
			FStateTreeDelegateDispatcher Dispatcher;
		};
		struct FFinishTask
		{
			TWeakObjectPtr<const UStateTree> StateTree;
			FStateTreeIndex16 TaskIndex;
			EStateTreeFinishTaskType FinishType;
		};
		struct FSendEvent
		{
			FGameplayTag Tag;
			FInstancedStruct Payload;
			FName Origin;
		};

		using FData = TVariant<FStart, FTick, FResumeCondition, FStop, FBroadcastDelegate, FFinishTask, FSendEvent>;

		FCommand() = default;

		template <typename T>
		explicit FCommand(T InData)
		{
			Data.Set<T>(MoveTemp(InData));
		}

		ECommand GetCommand() const
		{
			return static_cast<ECommand>(Data.GetIndex());
		}

		FData Data;
	};

	/** Runs a function on a minimal execution context. */
	void WithMinimalExecutionContext_SimulationThread(TFunctionRef<void(FStateTreeMinimalExecutionContext&)> Func);

	 /** Runs a function on a normal execution context. */
	void WithMutableExecutionContext_SimulationThread(TFunctionRef<void(FStateTreeExecutionContext&)> Func);

	/** Runs a function on a read only execution context. */
	void WithReadOnlyExecutionContext_SimulationThread(TFunctionRef<void(const FStateTreeReadOnlyExecutionContext&)> Func) const;

	/** Main loop running on the simulation thread: processes Tick commands until a Stop or exit is requested. */
	void ThreadWorker_SimulationThread();

	/** Posts a command for the simulation thread to process and wakes it. */
	void AddCommand_AnyThread(FCommand Cmd);

	/** Set the simulation state from the command thread and optionally update the run status and pending condition name. */
	void SetWorkerState_SimulationThread(EWorkerState State, TOptional<EStateTreeRunStatus> Status, TOptional<FActiveNode> PendingNode);

	/**
	 * Debug callback fired on the simulation thread before a condition is tested.
	 * When a condition breakpoint is hit this will block the simulation thread until `Resume()` or `Stop()` is called from the main thread.
	 */
	bool HandleTestCondition_SimulationThread(TNotNull<const UStateTree*> StateTree, FStateTreeIndex16 NodeIndex);

private:
	/** The asset being simulated. Weak: editing/compiling it dirties it and SSimulationView stops the run. */
	TWeakObjectPtr<const UStateTree> StateTree_ReadOnly;

	/** Transient object holding the instance data the execution context runs against. */
	TStrongObjectPtr<USimulationContext> SimulationContext_ReadOnly;

	/** The simulation thread future; valid while the thread is alive. */
	TFuture<void> WorkerFuture;

	/**
	 * Triggered by the main thread to wake the simulation at its command wait point (outer loop when WaitingForTick, or inside HandleTestCondition_SimulationThread when Pending).
	 * Auto-reset: each Trigger() releases exactly one Wait().
	 */
	FEventRef CommandEvent;

	/** Guards the _AnyThread. */
	mutable FCriticalSection AnyThreadCS;

	/** Terminate the thread immediatly. */
	std::atomic<bool> bTerminate { false };

	/** Current run status of the execution context, updated by the simulation thread. */
	std::atomic<EWorkerState> WorkerState_AnyThread{ EWorkerState::NotStarted };

	/** Current command to be processed by the simulation thread. */
	TArray<FCommand, TInlineAllocator<2>> Commands_AnyThread;

	/** Set while the simulation thread waits on CommandEvent, in the main loop or at a condition. */
	std::atomic<bool> bWaitingForCommand_AnyThread { false };

	/** Copy of the arguments of the last OnActiveStatesChanged broadcast the simulation thread queued. */
	FActiveStatesChangedArgs LastReportedState_AnyThread;

	/**
	 * Shared so the AsyncTask lambda dispatched from the simulation thread.
	 */
	TSharedPtr<FOnActiveStatesChanged> OnActiveStatesChangedDelegate;
};

} // namespace UE::StateTree::Editor::Simulation