// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StateTreeSimulationExecution.h"

#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "StateTree.h"
#include "StateTreeExecutionContext.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "Async/Async.h"

#if WITH_STATETREE_DEBUG
#include "Debugger/StateTreeDebug.h"
#include "StateTreeNodeBase.h"
#endif

namespace UE::StateTree::Editor::Simulation
{

FSimulationExecution::FSimulationExecution(TNotNull<const UStateTree*> InStateTree)
	: StateTree_ReadOnly(InStateTree)
{
#if WITH_STATETREE_DEBUG
	SimulationContext_ReadOnly = TStrongObjectPtr<USimulationContext>(NewObject<USimulationContext>(GetTransientPackage()));
	OnActiveStatesChangedDelegate = MakeShared<FOnActiveStatesChanged>();
#endif
}

FSimulationExecution::~FSimulationExecution()
{
#if WITH_STATETREE_DEBUG
	// Clear the delegate first so any AsyncTask already queued on the game thread becomes a no-op once it fires after this object is destroyed.
	//HandleActiveStatesChanged->DestroySimulation->~FSimulationExecution
	OnActiveStatesChangedDelegate.Reset();

	if (WorkerFuture.IsValid())
	{
		bTerminate = true;
		CommandEvent->Trigger();
		WorkerFuture.Wait();
	}
#endif
}

void FSimulationExecution::Start()
{
#if WITH_STATETREE_DEBUG
	if (!ensure(!WorkerFuture.IsValid()))
	{
		return;
	}

	{
		UE::TScopeLock _(AnyThreadCS);
		ensure(Commands_AnyThread.Num() == 0);
		// Add the command manually here instead of calling AddCommand_AnyThread() to avoid triggering the event before the thread is started.
		Commands_AnyThread.Add(FCommand(FCommand::FStart{}));
	}
	WorkerFuture = ::Async(EAsyncExecution::Thread, [this]()
	{
		ThreadWorker_SimulationThread();
	});
#endif
}

void FSimulationExecution::Tick(float DeltaTime)
{
#if WITH_STATETREE_DEBUG
	AddCommand_AnyThread(FCommand(FCommand::FTick{ .DeltaTime = DeltaTime }));
#endif
}

void FSimulationExecution::Stop()
{
#if WITH_STATETREE_DEBUG
	AddCommand_AnyThread(FCommand(FCommand::FStop{}));
#endif
}

void FSimulationExecution::ResumeCondition(FActiveNode ConditionNode, bool bConditionResult)
{
#if WITH_STATETREE_DEBUG
	AddCommand_AnyThread(FCommand(FCommand::FResumeCondition{ .ConditionNode = ConditionNode, .bConditionResult = bConditionResult  }));
#endif
}

void FSimulationExecution::SendEvent(const FGameplayTag& Tag, FConstStructView Payload, FName Origin)
{
#if WITH_STATETREE_DEBUG
	AddCommand_AnyThread(FCommand(FCommand::FSendEvent{ .Tag = Tag, .Payload = FInstancedStruct(Payload), .Origin = Origin }));
#endif
}

void FSimulationExecution::BroadcastDelegate(TNotNull<const UStateTree*> StateTree, const FStateTreeDelegateDispatcher& Dispatcher)
{
#if WITH_STATETREE_DEBUG
	AddCommand_AnyThread(FCommand(FCommand::FBroadcastDelegate{ .StateTree = TWeakObjectPtr<const UStateTree>(StateTree), .Dispatcher = Dispatcher }));
#endif
}

void FSimulationExecution::FinishTask(TNotNull<const UStateTree*> StateTree, FStateTreeIndex16 TaskIndex, EStateTreeFinishTaskType FinishType)
{
#if WITH_STATETREE_DEBUG
	AddCommand_AnyThread(FCommand(FCommand::FFinishTask{ .StateTree = TWeakObjectPtr<const UStateTree>(StateTree), .TaskIndex = TaskIndex, .FinishType = FinishType }));
#endif
}

bool FSimulationExecution::WaitUntilIdle(const double TimeoutSeconds) const
{
#if WITH_STATETREE_DEBUG
	const double EndTime = FPlatformTime::Seconds() + TimeoutSeconds;
	while (WorkerFuture.IsValid() && !WorkerFuture.IsReady())
	{
		{
			// The thread clears the waiting flag before it takes the next command, so an empty queue while it waits means every command was processed.
			UE::TScopeLock _(AnyThreadCS);
			if (Commands_AnyThread.IsEmpty() && bWaitingForCommand_AnyThread.load())
			{
				return true;
			}
		}
		if (FPlatformTime::Seconds() > EndTime)
		{
			return false;
		}
		FPlatformProcess::SleepNoStats(0.001f);
	}
#endif
	return true;
}

FActiveStatesChangedArgs FSimulationExecution::GetLastReportedState() const
{
	UE::TScopeLock _(AnyThreadCS);
	return LastReportedState_AnyThread;
}

FActiveStatesChangedArgs FSimulationExecution::GetCurrentState() const
{
	FActiveStatesChangedArgs Args = GetLastReportedState();
#if WITH_STATETREE_DEBUG
	// FinishTask and SendEvent change the instance data without a report. Read it only while the thread waits between commands: at a
	// condition it is inside a tick, whose execution context holds write access to the instance data.
	if (Args.Action == EActionStatus::Completed && WorkerFuture.IsValid() && !WorkerFuture.IsReady())
	{
		WithReadOnlyExecutionContext_SimulationThread([&Args](const FStateTreeReadOnlyExecutionContext& ExecutionContext)
			{
				Args.CompletionStatus = ExecutionContext.GetCompletionStatus();
			});
	}
#endif
	return Args;
}

void FSimulationExecution::WithMinimalExecutionContext_SimulationThread(TFunctionRef<void(FStateTreeMinimalExecutionContext&)> Func)
{
	const UStateTree* StateTreeObject = StateTree_ReadOnly.Get();
	USimulationContext* ContextObject = SimulationContext_ReadOnly.Get();
	if (!ensure(ContextObject) || !ensure(StateTreeObject != nullptr))
	{
		return;
	}

	FStateTreeMinimalExecutionContext ExecutionContext(ContextObject, StateTreeObject, ContextObject->InstanceData);
	Func(ExecutionContext);
}

void FSimulationExecution::WithMutableExecutionContext_SimulationThread(TFunctionRef<void(FStateTreeExecutionContext&)> Func)
{
	const UStateTree* StateTreeObject = StateTree_ReadOnly.Get();
	USimulationContext* ContextObject = SimulationContext_ReadOnly.Get();
	if (!ensure(ContextObject) || !ensure(StateTreeObject != nullptr))
	{
		return;
	}

	FStateTreeExecutionContext ExecutionContext(ContextObject, StateTreeObject, ContextObject->InstanceData);

#if WITH_STATETREE_DEBUG
	FStateTreeExecutionContext::FDebugOptions DebugOptions;
	DebugOptions.OnTestCondition.BindRaw(this, &FSimulationExecution::HandleTestCondition_SimulationThread);
	DebugOptions.bAllowCopyBindings = false;
	DebugOptions.bExecuteTasks = false;
	DebugOptions.bExecuteEvaluators = false;
	ExecutionContext.SetDebugOptions(DebugOptions);
#endif

	Func(ExecutionContext);
}

void FSimulationExecution::WithReadOnlyExecutionContext_SimulationThread(TFunctionRef<void(const FStateTreeReadOnlyExecutionContext&)> Func) const
{
	const UStateTree* StateTreeObject = StateTree_ReadOnly.Get();
	USimulationContext* ContextObject = SimulationContext_ReadOnly.Get();
	if (!ensure(ContextObject) || !ensure(StateTreeObject != nullptr))
	{
		return;
	}

	FStateTreeReadOnlyExecutionContext ExecutionContext(ContextObject, StateTreeObject, ContextObject->InstanceData);
	Func(ExecutionContext);
}

void FSimulationExecution::SetWorkerState_SimulationThread(EWorkerState State, TOptional<EStateTreeRunStatus> Status, TOptional<FActiveNode> PendingNode)
{
	WorkerState_AnyThread = State;

	if (bTerminate.load() == false)
	{
		FActiveStatesChangedArgs Args;
		// There is no active states when the execution is stopped. We can skip.
		WithReadOnlyExecutionContext_SimulationThread([&Args, &Status, &State](const FStateTreeReadOnlyExecutionContext& ExecutionContext)
			{
				Args.RunStatus = Status.Get(ExecutionContext.GetStateTreeRunStatus());

				if (State != EWorkerState::Stopped)
				{
					for (const FStateTreeExecutionFrame& Frame : ExecutionContext.GetActiveFrames())
					{
						FActiveFrame& ActiveFrame = Args.ActiveFrames.AddDefaulted_GetRef();
						ActiveFrame.FrameID = Frame.FrameID;
						ActiveFrame.StateTree = TWeakObjectPtr<const UStateTree>(Frame.StateTree);
						ActiveFrame.RootStateHandle = Frame.RootState;
						ActiveFrame.RootStateID = Frame.StateTree->GetStateIdFromHandle(Frame.RootState);

						for (int32 Index = 0; Index < Frame.ActiveStates.Num(); ++Index)
						{
							FActiveState& ActiveState = ActiveFrame.ActiveStates.AddDefaulted_GetRef();
							ActiveState.StateHandle = Frame.ActiveStates[Index];
							ActiveState.StateID = Frame.StateTree->GetStateIdFromHandle(Frame.ActiveStates[Index]);
						}
					}

					Args.CompletionStatus = ExecutionContext.GetCompletionStatus();
				}
			});

		switch(State)
		{
		case EWorkerState::Pending:
			Args.Action = EActionStatus::Pending;
			if (PendingNode.IsSet())
			{
				Args.PendingNode = PendingNode;
			}
			break;
		case EWorkerState::Stopped:
			Args.Action = EActionStatus::Stopped;
			break;
		default:
			Args.Action = EActionStatus::Completed;
			break;
		}

		{
			UE::TScopeLock _(AnyThreadCS);
			LastReportedState_AnyThread = Args;
		}

		AsyncTask(ENamedThreads::GameThread, [WeakDelegate = TWeakPtr<FOnActiveStatesChanged>(OnActiveStatesChangedDelegate), Args = MoveTemp(Args)]()
			{
				if (TSharedPtr<FOnActiveStatesChanged> Delegate = WeakDelegate.Pin())
				{
					Delegate->Broadcast(Args);
				}
			});
	}
}

void FSimulationExecution::AddCommand_AnyThread(FCommand Cmd)
{
	if (!ensure(WorkerFuture.IsValid()))
	{
		return;
	}
	{
		UE::TScopeLock _(AnyThreadCS);
		Commands_AnyThread.Add(MoveTemp(Cmd));
	}
	CommandEvent->Trigger();
}

void FSimulationExecution::ThreadWorker_SimulationThread()
{
	while (true)
	{
		if (bTerminate.load())
		{
			SetWorkerState_SimulationThread(EWorkerState::Stopped, {}, {});
			return;
		}

		TOptional<FCommand> Command;
		{
			UE::TScopeLock _(AnyThreadCS);
			if (!Commands_AnyThread.IsEmpty())
			{
				Command = MoveTempIfPossible(Commands_AnyThread[0]);
				Commands_AnyThread.RemoveAt(0);
			}
		}

		if (Command.IsSet())
		{
			switch (Command.GetValue().GetCommand())
			{
			case ECommand::Start:
			{
				EStateTreeRunStatus LocalRunStatus = EStateTreeRunStatus::Running;
				WithMutableExecutionContext_SimulationThread([&LocalRunStatus](FStateTreeExecutionContext& ExecutionContext)
					{
						LocalRunStatus = ExecutionContext.Start();
					});

				SetWorkerState_SimulationThread(EWorkerState::WaitingForTick, LocalRunStatus, {});
				break;
			}
			case ECommand::Tick:
			{
				EStateTreeRunStatus LocalRunStatus = EStateTreeRunStatus::Running;
				const float DeltaTime = Command.GetValue().Data.Get<FCommand::FTick>().DeltaTime;
				WithMutableExecutionContext_SimulationThread([&LocalRunStatus, DeltaTime](FStateTreeExecutionContext& ExecutionContext)
					{
						LocalRunStatus = ExecutionContext.Tick(DeltaTime);
					});

				SetWorkerState_SimulationThread(EWorkerState::WaitingForTick, LocalRunStatus, {});
				break;
			}
			case ECommand::ResumeCondition:
			{
				UE_LOGF(LogStateTree, Verbose, "Dropped command: ResumeCondition.");
				break;
			}
			case ECommand::Stop:
			{
				EStateTreeRunStatus LocalRunStatus = EStateTreeRunStatus::Running;
				WithMutableExecutionContext_SimulationThread([&LocalRunStatus](FStateTreeExecutionContext& ExecutionContext)
					{
						LocalRunStatus = ExecutionContext.Stop();
					});

				SetWorkerState_SimulationThread(EWorkerState::Stopped, LocalRunStatus, {});
				return; // exit now that the execution stopped
			}
			case ECommand::BroadcastDelegate:
			{
				const FCommand::FBroadcastDelegate& Payload = Command.GetValue().Data.Get<FCommand::FBroadcastDelegate>();
				if (const UStateTree* StateTree = Payload.StateTree.Get())
				{
					WithMinimalExecutionContext_SimulationThread([&Payload, StateTree](FStateTreeMinimalExecutionContext& ExecutionContext)
						{
							ExecutionContext.BroadcastDelegate(StateTree, Payload.Dispatcher);
						});
				}
				break;
			}
			case ECommand::FinishTask:
			{
				const FCommand::FFinishTask& Payload = Command.GetValue().Data.Get<FCommand::FFinishTask>();
				if (const UStateTree* StateTree = Payload.StateTree.Get())
				{
					WithMinimalExecutionContext_SimulationThread([&Payload, StateTree](FStateTreeMinimalExecutionContext& ExecutionContext)
						{
							ExecutionContext.FinishTask(StateTree, Payload.TaskIndex, Payload.FinishType);
						});
				}
				break;
			}
			case ECommand::SendEvent:
			{
				const FCommand::FSendEvent& Payload = Command.GetValue().Data.Get<FCommand::FSendEvent>();
				WithMinimalExecutionContext_SimulationThread([&Payload](FStateTreeMinimalExecutionContext& ExecutionContext)
					{
						ExecutionContext.SendEvent(Payload.Tag, Payload.Payload, Payload.Origin);
					});
				break;
			}
			default:
				check(false); // unknown command
				break;
			}
		}
		else
		{
			bWaitingForCommand_AnyThread = true;
			CommandEvent->Wait();
			bWaitingForCommand_AnyThread = false;
		}
	}
}

bool FSimulationExecution::HandleTestCondition_SimulationThread(const TNotNull<const UStateTree*> StateTree, const FStateTreeIndex16 NodeIndex)
{
	if (bTerminate.load())
	{
		SetWorkerState_SimulationThread(EWorkerState::Stopped, {}, {});
		return false;
	}

	while(true)
	{
		if (bTerminate.load())
		{
			SetWorkerState_SimulationThread(EWorkerState::Stopped, {}, {});
			return false;
		}

		const FGuid NodeID = StateTree->GetNodeIdFromIndex(NodeIndex);
		const FActiveNode PendingNode = FActiveNode{ .StateTree = StateTree, .NodeID = NodeID };
		SetWorkerState_SimulationThread(EWorkerState::Pending, {}, {PendingNode});
		bWaitingForCommand_AnyThread = true;
		CommandEvent->Wait();   // block until the main thread sends ResumeCondition or Stop
		bWaitingForCommand_AnyThread = false;

		if (bTerminate.load())
		{
			SetWorkerState_SimulationThread(EWorkerState::Stopped, {}, {});
			return false;
		}

		bool bConditionResult = false;
		{
			UE::TScopeLock _(AnyThreadCS);
			const int32 ResumeIndex = Commands_AnyThread.IndexOfByPredicate([PendingNode](const FCommand& Other)
				{
					const ECommand Cmd = Other.GetCommand();
					if (Cmd == ECommand::ResumeCondition)
					{
						const FCommand::FResumeCondition& Payload = Other.Data.Get<FCommand::FResumeCondition>();
						return Payload.ConditionNode == PendingNode;
					}
					return false;
				});

			if (Commands_AnyThread.IsValidIndex(ResumeIndex))
			{
				check(Commands_AnyThread[ResumeIndex].GetCommand() == ECommand::ResumeCondition);
				const FCommand::FResumeCondition& Payload = Commands_AnyThread[ResumeIndex].Data.Get<FCommand::FResumeCondition>();
				bConditionResult = Payload.bConditionResult;
				Commands_AnyThread.RemoveAt(ResumeIndex);

				return bConditionResult;
			}
			else
			{
				const bool bStopRequested = Commands_AnyThread.ContainsByPredicate([](const FCommand& Other)
					{
						const ECommand Cmd = Other.GetCommand();
						return Cmd == ECommand::Stop;
					});
				if (bStopRequested)
				{
					return false;
				}
			}
		}
	}
}

} // namespace UE::StateTree::Editor::Simulation
