// Copyright Epic Games, Inc. All Rights Reserved.

#include "UObject/RemoteExecutor.h"
#include "AutoRTFM.h"
#include "UObject/RemoteObject.h"

DEFINE_LOG_CATEGORY(LogRemoteExec);

int32 GRemoteExecutorForcedNetPumpIterationCount = 0;
static FAutoConsoleVariableRef CVarRemoteExecutorForcedNetPumpIterationCount(
	TEXT("remoteexecutor.ForcedNetPumpIterationCount"),
	GRemoteExecutorForcedNetPumpIterationCount,
	TEXT("How many execution pumps can we perform before we force pump the network? 0 = disabled"));

bool GRemoteExecutorNewNetPumpBehavior = true;
static FAutoConsoleVariableRef CVarRemoteExecutorNewNetPumpBehavior(
	TEXT("remoteexecutor.NewNetPumpBehavior"),
	GRemoteExecutorNewNetPumpBehavior,
	TEXT("Enable the 'new' net pump behavior"));

bool GRemoteExecutorAllowSpeculationMode = true;
static FAutoConsoleVariableRef CVarRemoteExecutorAllowSpeculationMode(
	TEXT("remoteexecutor.AllowSpeculationMode"),
	GRemoteExecutorAllowSpeculationMode,
	TEXT("Allow speculation mode (late abort) when transacting"));

namespace UE::RemoteExecutor
{
// Prevent us from having to match this definition to the declartion in the header just to initialize the delegate
#define DEFINE_REMOTE_EXECUTOR_DELEGATE(x) decltype(x) x
	DEFINE_REMOTE_EXECUTOR_DELEGATE(TickNetworkDelegate);
	DEFINE_REMOTE_EXECUTOR_DELEGATE(BeginMultiServerCommitDelegate);
	DEFINE_REMOTE_EXECUTOR_DELEGATE(ReadyMultiServerCommitDelegate);
	DEFINE_REMOTE_EXECUTOR_DELEGATE(AbandonMultiServerCommitDelegate);
	DEFINE_REMOTE_EXECUTOR_DELEGATE(EndMultiServerCommitDelegate);
	DEFINE_REMOTE_EXECUTOR_DELEGATE(ReadyRemoteMultiServerCommitDelegate);
	DEFINE_REMOTE_EXECUTOR_DELEGATE(AbortRemoteMultiServerCommitDelegate);
	DEFINE_REMOTE_EXECUTOR_DELEGATE(FetchNextDeferredRPCDelegate);

	DEFINE_REMOTE_EXECUTOR_DELEGATE(OnTransactionQueuedDelegate);
	DEFINE_REMOTE_EXECUTOR_DELEGATE(OnTransactionStartingDelegate);
	DEFINE_REMOTE_EXECUTOR_DELEGATE(OnTransactionCompletedDelegate);
	DEFINE_REMOTE_EXECUTOR_DELEGATE(OnTransactionAbortedDelegate);
	DEFINE_REMOTE_EXECUTOR_DELEGATE(OnTransactionReleasedDelegate);

	DEFINE_REMOTE_EXECUTOR_DELEGATE(OnRegionBeginDelegate);
	DEFINE_REMOTE_EXECUTOR_DELEGATE(OnRegionEndDelegate);
#undef DEFINE_REMOTE_EXECUTOR_DELEGATE

const TCHAR* EnumToString(ERemoteExecutorAbortReason AbortReason)
{
	switch (AbortReason)
	{
	case ERemoteExecutorAbortReason::Unspecified:
		return TEXT("Unspecified");
	case ERemoteExecutorAbortReason::RequiresDependencies:
		return TEXT("RequiresDependencies");
	case ERemoteExecutorAbortReason::AbandonWork:
		return TEXT("AbandonWork");
	default:
		checkf(false, TEXT("EnumToString: Unknown abort reason"));
		break;
	};
	return TEXT("");
}
}

FArchive& operator<<(FArchive& Ar, FRemoteTransactionId& Id)
{
	Ar << Id.Id;
	return Ar;
}

struct FRemoteExecutorWorkList
{
	// bWorking is false until the executor starts working on it
	bool bWorking = false;

	FName Name;
	FRemoteWorkPriority Priority;
	bool bIsTransactional = false;

	TArray<TUniqueFunction<void(void)>> PendingWork;

	void Reset()
	{
		bWorking = false;
		Name = FName{};
		Priority = FRemoteWorkPriority{};
		bIsTransactional = false;
		PendingWork.Empty();
	}
};

struct FRemoteExecutorWork
{
	FName Name;
	FRemoteTransactionId RequestId;
	FRemoteWorkPriority Priority;
	bool bIsTransactional = false;

	TUniqueFunction<void(void)> Work;

	TArray<void*> SubsystemRequests;
	bool bRequestCreated = false;
	
	uint32 ExecutionAttempts = 0;

	// If non-zero, then the current work will abort rather than commit
	uint32 NumAbortsRequested = 0;
	
	bool bRequiresMultiServerCommit = false;
	FString RequiresMultiServerCommitReason;

    // for work that belongs to a work list, this lets 
	// us find the worklist in order to enqueue the next item
	int32 WorkListIndex = INDEX_NONE;
};

class FRemoteExecutor
{
	TArray<FRemoteSubsystemBase*> Subsystems;

	uint32 NextTransactionRequestId = 0;

	TArray<FRemoteExecutorWork> PendingWorks;
	TArray<FRemoteExecutorWork> PendingMigrationWorks;
	TArray<FRemoteExecutorWorkList> PendingWorkLists;

	// GRemoteExecutorForcedNetPumpIterationCount controls how many iterations
	// we're allowed to go before we unconditionally try to pump the network
	// (to reduce latency of servicing requests of other servers)
	// Here we keep track of how many iterations it has been since the last
	// network pump happened.
	uint32 IterationsSinceNetworkPump = 0;

public:
	FRemoteExecutorWork* ExecutingWork = nullptr;

	// Pump the network next chance we get
	bool bShouldPumpNetwork = false;

	// These should only ever be accessed in an AUTORTFM_OPEN scope
	UE::RemoteExecutor::ERemoteExecutorAbortReason AbortReason = UE::RemoteExecutor::ERemoteExecutorAbortReason::Unspecified;
	FString AbortReasonDescription;

	// tracking data for servicing a remote multi-server commit
	FRemoteServerId ActiveRemoteMultiServerCommitServerId;
	FRemoteTransactionId ActiveRemoteMultiServerCommitRequestId;
	FRemoteWorkPriority ActiveRemoteMultiServerCommitPriority;
	TArray<TUniqueFunction<void()>> ActiveRemoteMultiServerCommitDeferredActions;
	bool bActiveRemoteMultiServerCommitReady = false;

	// tracking data for executing our local multi-server commit
	FRemoteTransactionId MultiServerCommitRequestId;
	TArray<FRemoteServerId> MultiServerCommitReadyServers;
	bool bMultiServerCommitRequiresAbort = false;

	void RegisterSubsystem(FRemoteSubsystemBase* Subsystem)
	{
		Subsystems.Add(Subsystem);
	}

	FRemoteTransactionId GenerateNextTransactionId()
	{
		uint32 RawRequestId = NextTransactionRequestId++;
		return FRemoteTransactionId((RawRequestId++ % 0x800000u) + 1000u);
	}

	void EnqueueWork(FName InWorkName, FRemoteWorkPriority InWorkPriority, bool bIsTransactional, int32 InWorkListIndex, TUniqueFunction<void(void)>&& InWork)
	{
		FRemoteExecutorWork& NewWork = InWorkPriority.GetWorkType() == ERemoteWorkType::Normal ? PendingWorks.Emplace_GetRef() : PendingMigrationWorks.Emplace_GetRef();
		NewWork.Name = InWorkName;
		NewWork.Priority = InWorkPriority;
		NewWork.Work = MoveTemp(InWork);
		NewWork.bIsTransactional = bIsTransactional;
		NewWork.RequestId = GenerateNextTransactionId();
		NewWork.WorkListIndex = InWorkListIndex;

		if (bIsTransactional)
		{
			UE::RemoteExecutor::OnTransactionQueuedDelegate.Broadcast(NewWork.RequestId, NewWork.Name);
		}
	}

	void EnqueueWorkList(FName WorkName, FRemoteWorkPriority InWorkPriority, bool bIsTransactional, TArray<TUniqueFunction<void(void)>>&& InWorkList)
	{
		FRemoteExecutorWorkList& NewWorkList = PendingWorkLists.Emplace_GetRef();

		NewWorkList.Name = WorkName;
		NewWorkList.Priority = InWorkPriority;
		NewWorkList.bIsTransactional = bIsTransactional;
		NewWorkList.PendingWork = MoveTemp(InWorkList);
	}

private:

	void EnqueueNextWorkFromList(int32 WorkListIndex)
	{
		if (WorkListIndex != INDEX_NONE)
		{
			FRemoteExecutorWorkList& WorkList = PendingWorkLists[WorkListIndex];
			check(WorkList.bWorking);

			if (WorkList.PendingWork.Num() > 0)
			{
				EnqueueWork(WorkList.Name, WorkList.Priority, WorkList.bIsTransactional, WorkListIndex, MoveTemp(WorkList.PendingWork[0]));
				WorkList.PendingWork.RemoveAt(0, EAllowShrinking::No);
			}
		}
	};

	void ConditionallyPumpNetwork(bool bForcePumpNetwork)
	{
		if (GRemoteExecutorNewNetPumpBehavior)
		{
			// Always pump if we're trying this transaction multiple times
			bool bUnconditionallyPumpNetwork = bForcePumpNetwork || bShouldPumpNetwork;

			// if GRemoteExecutorForcedNetPumpIterationCount is nonzero, we may need to unconditionally pump the network
			if (GRemoteExecutorForcedNetPumpIterationCount && !bUnconditionallyPumpNetwork)
			{
				IterationsSinceNetworkPump++;
				bUnconditionallyPumpNetwork = (IterationsSinceNetworkPump % GRemoteExecutorForcedNetPumpIterationCount) == 0;
			}

			if (bUnconditionallyPumpNetwork)
			{
				// pump the network, reset our state variables
				IterationsSinceNetworkPump = 0;
				bShouldPumpNetwork = false;
				UE::RemoteExecutor::TickNetworkDelegate.ExecuteIfBound();
			}
		}
	};

public:

	void ExecutePendingWork()
	{
		check(ExecutingWork == nullptr);

		if ((PendingWorks.Num() > 0) || (PendingWorkLists.Num() > 0) || (PendingMigrationWorks.Num() > 0))
		{
			UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ExecutePendingWork BEGIN with %d work items, %d migration items and %d work lists"), PendingWorks.Num(), PendingMigrationWorks.Num(), PendingWorkLists.Num());
		}

		auto EnqueueFirstWorkFromList = [this](int32 WorkListIndex) -> void
			{
				if (WorkListIndex != INDEX_NONE)
				{
					FRemoteExecutorWorkList& WorkList = PendingWorkLists[WorkListIndex];

					// is bWorking is already true then we already have work enqueued from this list
					if (!WorkList.bWorking)
					{
						WorkList.bWorking = true;

						if (WorkList.PendingWork.Num() > 0)
						{
							EnqueueWork(WorkList.Name, WorkList.Priority, WorkList.bIsTransactional, WorkListIndex, MoveTemp(WorkList.PendingWork[0]));
							WorkList.PendingWork.RemoveAt(0, EAllowShrinking::No);
						}
					}
				}
			};

		double LastStallPrintTime = FPlatformTime::Seconds();

		for (int32 LocalIterationNumber = 0; ; LocalIterationNumber++)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(ResumeExecutePendingWork)

			double Now = FPlatformTime::Seconds();
			bool bPrintStall = false;

#if !UE_BUILD_SHIPPING && !NO_LOGGING
			ELogVerbosity::Type InitialLogVerbosity = LogRemoteExec.GetVerbosity();
			ON_SCOPE_EXIT
			{
				LogRemoteExec.SetVerbosity(InitialLogVerbosity);
			};

			constexpr int32 MaxIterationsBeforeStall = 100000;
			if (LocalIterationNumber >= MaxIterationsBeforeStall && !(LocalIterationNumber % MaxIterationsBeforeStall))
			{
				bPrintStall = true;
				UE_SET_LOG_VERBOSITY(LogRemoteExec, VeryVerbose);
			}
#endif

			if ((Now - LastStallPrintTime) > 1.0)
			{
				LastStallPrintTime = Now;
				bPrintStall = true;
			}

			if (!GRemoteExecutorNewNetPumpBehavior)
			{
				// pump the network
				UE::RemoteExecutor::TickNetworkDelegate.ExecuteIfBound();
			}

			// check if we're actively servicing a remote multi-server commit
			if (ActiveRemoteMultiServerCommitRequestId.IsValid())
			{
				check(ActiveRemoteMultiServerCommitServerId.IsValid());
				check(ActiveRemoteMultiServerCommitPriority.IsValid());

				if (bPrintStall)
				{
					UE_LOG(LogRemoteExec, Verbose, TEXT("ExecutePendingWork[%d] Waiting on handling remote multi server commit %s %s"),
						LocalIterationNumber,
						*ActiveRemoteMultiServerCommitServerId.ToString(),
						*ActiveRemoteMultiServerCommitRequestId.ToString());
				}

				// if we have an active remote multi-server commit that we are servicing, we pump the network and 
				// pause executing any local work until that is complete
				if (GRemoteExecutorNewNetPumpBehavior)
				{
					IterationsSinceNetworkPump = 0;
					UE::RemoteExecutor::TickNetworkDelegate.ExecuteIfBound();
				}

				continue;
			}

			// enqueue the first work item from any new work lists
			for (int32 WorkListIndex = 0; WorkListIndex < PendingWorkLists.Num(); WorkListIndex++)
			{
				EnqueueFirstWorkFromList(WorkListIndex);
			}

			// subsystem ticking
			for (int32 SubsystemIndex = 0; SubsystemIndex < Subsystems.Num(); SubsystemIndex++)
			{
				FRemoteSubsystemBase* Subsystem = Subsystems[SubsystemIndex];
				Subsystem->TickSubsystem();
			}

			//
			// if we get here and there is no work pending, break out and finish
			//
			if (PendingWorks.Num() == 0 && PendingMigrationWorks.Num() == 0)
			{
				break;
			}

			// Maybe pump the network
			{
				const bool bForcePumpNetwork = (LocalIterationNumber > 0);
				ConditionallyPumpNetwork(bForcePumpNetwork);
			}

			ExecutePendingWork(PendingMigrationWorks, LocalIterationNumber, LastStallPrintTime);
			ExecutePendingWork(PendingWorks, LocalIterationNumber, LastStallPrintTime);
		}

		PendingWorkLists.Empty();
		AbortReason = UE::RemoteExecutor::ERemoteExecutorAbortReason::Unspecified;
		AbortReasonDescription.Reset();
	}

private:

	void ExecutePendingWork(TArray<FRemoteExecutorWork>& WorksToExecute, int32 LocalIterationNumber, double& LastStallPrintTime)
	{
		for (int32 PendingWorkIndex = 0; PendingWorkIndex < WorksToExecute.Num(); PendingWorkIndex++)
		{
			FRemoteExecutorWork& PendingWork = WorksToExecute[PendingWorkIndex];

			UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ExecutePendingWork[%d] : PendingWork[%d] '%s' RequestId %s %s"),
				LocalIterationNumber,
				PendingWorkIndex,
				*PendingWork.Name.ToString(),
				*PendingWork.RequestId.ToString(),
				*PendingWork.Priority.ToString());
		}

		bool bPrintStall = false;

		// round robin through executing all pending work
		for (int32 PendingWorkIndex = 0; PendingWorkIndex < WorksToExecute.Num(); )
		{
			check(ExecutingWork == nullptr);
			TGuardValue<FRemoteExecutorWork*> ExecutingWorkSave(ExecutingWork, &WorksToExecute[PendingWorkIndex]);
			check(ExecutingWork);

			UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ExecutePendingWork[%d,%s] : Executing request %s %s --"),
				LocalIterationNumber,
				*ExecutingWork->RequestId.ToString(),
				*ExecutingWork->Name.ToString(),
				*ExecutingWork->Priority.ToString()); // -V522

			if (ExecutingWork->bIsTransactional)
			{
				if (!ExecutingWork->bRequestCreated)
				{
					// new request
					ExecutingWork->bRequestCreated = true;

					for (int32 SubsystemIndex = 0; SubsystemIndex < Subsystems.Num(); SubsystemIndex++)
					{
						FRemoteSubsystemBase* Subsystem = Subsystems[SubsystemIndex];
						UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ExecutePendingWork[%d,%s] : Creating request[%s]"),
							LocalIterationNumber,
							*ExecutingWork->RequestId.ToString(),
							Subsystem->NameForDebug());
						Subsystem->CreateRequest(ExecutingWork->RequestId, ExecutingWork->Priority);

						Subsystem->SetActiveRequest(ExecutingWork->RequestId);

						Subsystem->BeginRequest();
					}
				}
				else
				{
					for (int32 SubsystemIndex = 0; SubsystemIndex < Subsystems.Num(); SubsystemIndex++)
					{
						FRemoteSubsystemBase* Subsystem = Subsystems[SubsystemIndex];
						Subsystem->SetActiveRequest(ExecutingWork->RequestId);
					}
				}

				double Now = FPlatformTime::Seconds();
				if ((Now - LastStallPrintTime) > 1.0)
				{
					LastStallPrintTime = Now;
					bPrintStall = true;
				}

				// tick the subsystems
				for (int32 SubsystemIndex = 0; SubsystemIndex < Subsystems.Num(); SubsystemIndex++)
				{
					FRemoteSubsystemBase* Subsystem = Subsystems[SubsystemIndex];
					Subsystem->TickRequest();
				}

				int32 SubsystemReadyCount = 0;
				for (int32 SubsystemIndex = 0; SubsystemIndex < Subsystems.Num(); SubsystemIndex++)
				{
					FRemoteSubsystemBase* Subsystem = Subsystems[SubsystemIndex];
					if (Subsystem->AreDependenciesSatisfied())
					{
						SubsystemReadyCount++;
					}
					else
					{
						if (bPrintStall)
						{
							UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ExecutePendingWork[%d,%s] : subsystem %s not ready..."),
								LocalIterationNumber,
								*ExecutingWork->RequestId.ToString(),
								Subsystem->NameForDebug());
						}
					}
				}

				if (SubsystemReadyCount != Subsystems.Num())
				{
					if (bPrintStall)
					{
						UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ExecutePendingWork[%d,%s] : %d of %d subsystems not ready..."),
							LocalIterationNumber,
							*ExecutingWork->RequestId.ToString(),
							Subsystems.Num() - SubsystemReadyCount, Subsystems.Num());
					}

					PendingWorkIndex++;
					continue;
				}

				// all of the subsystems are ready, try to perform the work
				TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(ExecutingWork->Name)

					FRemoteTransactionId RequestId = ExecutingWork->RequestId;
				UE::RemoteExecutor::OnTransactionStartingDelegate.Broadcast(RequestId, ExecutingWork->Name);
				AutoRTFM::ETransactionResult WorkTransactResult =
					AutoRTFM::Transact(
						[this, LocalIterationNumber]()
						{
							UE_AUTORTFM_OPEN
							{
								AbortReason = UE::RemoteExecutor::ERemoteExecutorAbortReason::Unspecified;
								AbortReasonDescription.Reset();
								ExecutingWork->NumAbortsRequested = 0;

								ExecutingWork->ExecutionAttempts++;
							};

							// You can set a breakpoint inside the abort handler below to see what caused the abort,
							// or you can rely on the log output which only catches livelocks
							const uint32 ExecutionAttempts = ExecutingWork->ExecutionAttempts;
							UE_AUTORTFM_ONABORT(ExecutionAttempts, this)
							{
								UE_LOG(LogRemoteExec, VeryVerbose, TEXT("Transaction %s Aborted: %s: %s"), *ExecutingWork->Name.ToString(), EnumToString(AbortReason), *AbortReasonDescription);

								constexpr uint32 MaxExecutionAttemptsBeforeLivelockWarning = 500;
								if ((ExecutionAttempts >= MaxExecutionAttemptsBeforeLivelockWarning) && (ExecutionAttempts % MaxExecutionAttemptsBeforeLivelockWarning) == 0)
								{
									UE_LOG(LogRemoteExec, Display, TEXT("vvv Transaction Aborted %u Times. Dumping Callstack. vvv"), ExecutionAttempts);
									FDebug::DumpStackTraceToLog(ELogVerbosity::Display);
									UE_LOG(LogRemoteExec, Display, TEXT("^^^ Transaction Aborted %u Times ^^^"), ExecutionAttempts);
								}
							};

							ExecutingWork->Work();

							// Did we do something that should late-abort this transaction?
							if (ExecutingWork->NumAbortsRequested > 0)
							{
								UE_LOG(LogRemoteExec, Warning, TEXT("We ended a transaction marked for abort. We expected to abort before this point (%d abort requests)."), ExecutingWork->NumAbortsRequested);
								AutoRTFM::AbortTransaction();
							}
							else
							{
								ensureMsgf(AbortReason == UE::RemoteExecutor::ERemoteExecutorAbortReason::Unspecified && AbortReasonDescription.IsEmpty(), TEXT("RemoteExecutor: AbortReason %s specified during transaction without aborting"), *AbortReasonDescription);
							}

							if (ExecutingWork->bRequiresMultiServerCommit)
							{
								TRACE_CPUPROFILER_EVENT_SCOPE(MultiServerCommit)

									// we're done with the work and about to commit - 
									// first we need to send borrowed objects back
									// to their owner and ask them if they are ready
									// to commit or not...
									UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ExecutePendingWork[%d,%s] : STARTING multi-server commit because %s"),
										LocalIterationNumber,
										*ExecutingWork->RequestId.ToString(),
										*ExecutingWork->RequiresMultiServerCommitReason);

								check(!MultiServerCommitRequestId.IsValid());
								check(MultiServerCommitReadyServers.Num() == 0);
								check(bMultiServerCommitRequiresAbort == false);

								UE_AUTORTFM_OPEN
								{
									MultiServerCommitRequestId = ExecutingWork->RequestId;
									bMultiServerCommitRequiresAbort = false;
								};

								// first collect the list of servers that need to be involved
								TArray<FRemoteServerId> MultiServerCommitRemoteServers;
								for (int32 SubsystemIndex = 0; SubsystemIndex < Subsystems.Num(); SubsystemIndex++)
								{
									UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ExecutePendingWork[%d,%s] : BeginMultiServerCommit subsystem %d..."),
										LocalIterationNumber,
										*ExecutingWork->RequestId.ToString(),
										SubsystemIndex);

									FRemoteSubsystemBase* Subsystem = Subsystems[SubsystemIndex];
									Subsystem->BeginMultiServerCommit(MultiServerCommitRemoteServers);
								}

								UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ExecutePendingWork[%d,%s] : BeginMultiServerCommit DONE (%d servers)"),
									LocalIterationNumber,
									*ExecutingWork->RequestId.ToString(),
									MultiServerCommitRemoteServers.Num());

								for (FRemoteServerId ServerId : MultiServerCommitRemoteServers)
								{
									UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ExecutePendingWork[%d,%s] : BeginMultiServerCommit server %s"),
										LocalIterationNumber,
										*ExecutingWork->RequestId.ToString(),
										*ServerId.ToString());
								}

								// signal to the relevant servers that they need to help us do a multi-server commit
								UE_AUTORTFM_OPEN
								{
									UE::RemoteExecutor::BeginMultiServerCommitDelegate.ExecuteIfBound(ExecutingWork->RequestId, ExecutingWork->Priority, MultiServerCommitRemoteServers);
								};

								// ask each subsystem to send any necessary data as part of this commit
								for (int32 SubsystemIndex = 0; SubsystemIndex < Subsystems.Num(); SubsystemIndex++)
								{
									UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ExecutePendingWork[%d,%s] : ExecuteMultiServerCommit subsystem %d..."),
										LocalIterationNumber,
										*ExecutingWork->RequestId.ToString(),
										SubsystemIndex);

									FRemoteSubsystemBase* Subsystem = Subsystems[SubsystemIndex];
									Subsystem->ExecuteMultiServerCommit();
								}

								UE_AUTORTFM_OPEN
								{
									// tell each server that we're done sending commit data and we are waiting for them
									// to respond with whether they are ready or we need to abort and retry
									UE::RemoteExecutor::ReadyMultiServerCommitDelegate.ExecuteIfBound(ExecutingWork->RequestId, MultiServerCommitRemoteServers);
								};

								// tick the network until everything is ready
								double LastPrintTime = FPlatformTime::Seconds();

								for (;;)
								{
									double Now = FPlatformTime::Seconds();
									if ((Now - LastPrintTime) > 1.0)
									{
										LastPrintTime = Now;
										UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ExecutePendingWork[%d,%s] : WAITING for multi-server commit..."),
											LocalIterationNumber,
											*ExecutingWork->RequestId.ToString());
									}

									if (MultiServerCommitRemoteServers.Num() == MultiServerCommitReadyServers.Num())
									{
										// we got a response from each server, do a sanity check to ensure the list of ready
										// servers is the list we expected to have										
										UE_AUTORTFM_OPEN
										{
											MultiServerCommitRemoteServers.Sort();
											MultiServerCommitReadyServers.Sort();
										};

										for (int32 ServerIndex = 0; ServerIndex < MultiServerCommitRemoteServers.Num(); ServerIndex++)
										{
											FRemoteServerId ServerId = MultiServerCommitRemoteServers[ServerIndex];
											FRemoteServerId ReadyServerId = MultiServerCommitReadyServers[ServerIndex];

											if (ServerId != ReadyServerId)
											{
												UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ExecutePendingWork[%d,%s] : Multi-server commit expected server %s but got %s"),
													LocalIterationNumber,
													*ExecutingWork->RequestId.ToString(),
													*ServerId.ToString(),
													*ReadyServerId.ToString());
											}

											check(ServerId == ReadyServerId);
										}

										if (bMultiServerCommitRequiresAbort)
										{
											UE_LOG(LogRemoteExec, Verbose, TEXT("ExecutePendingWork[%d,%s] : Multi-server commit ALL servers READY, but we are flagged with ABORT"),
												LocalIterationNumber,
												*ExecutingWork->RequestId.ToString());

											UE_AUTORTFM_OPEN
											{
												for (int32 SubsystemIndex = 0; SubsystemIndex < Subsystems.Num(); SubsystemIndex++)
												{
													FRemoteSubsystemBase* Subsystem = Subsystems[SubsystemIndex];
													Subsystem->AbortMultiServerCommit();
												}

											// aborted, tell all servers to abandon this commit
											UE::RemoteExecutor::AbandonMultiServerCommitDelegate.ExecuteIfBound(ExecutingWork->RequestId, MultiServerCommitRemoteServers);

											MultiServerCommitRequestId = FRemoteTransactionId::Invalid();
											MultiServerCommitReadyServers.Reset();
											bMultiServerCommitRequiresAbort = false;
											};

											using namespace UE::RemoteExecutor;
											AbortCurrentTransaction(EAbortTransactionBehavior::Immediately, ERemoteExecutorAbortReason::RequiresDependencies, TEXT("bMultiServerCommitRequiresAbort"));

											return;
										}
										else
										{
											// the commit was accepted by every server, notify each subsystem that we are committing
											UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ExecutePendingWork[%d,%s] : Multi-server commit ALL servers READY, COMMITTING"),
												LocalIterationNumber,
												*ExecutingWork->RequestId.ToString());

											for (int32 SubsystemIndex = 0; SubsystemIndex < Subsystems.Num(); SubsystemIndex++)
											{
												FRemoteSubsystemBase* Subsystem = Subsystems[SubsystemIndex];
												Subsystem->CommitMultiServerCommit();
											}

											break;
										}
									}

									UE_AUTORTFM_OPEN
									{
										UE::RemoteExecutor::TickNetworkDelegate.ExecuteIfBound();
									};
								}

								UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ExecutePendingWork[%d,%s] : DONE with multi-server commit"),
									LocalIterationNumber,
									*ExecutingWork->RequestId.ToString());

								UE_AUTORTFM_OPEN
								{
									MultiServerCommitRequestId = FRemoteTransactionId::Invalid();
									MultiServerCommitReadyServers.Reset();
									bMultiServerCommitRequiresAbort = false;
								};

								UE_AUTORTFM_OPEN
								{
									// tell each server that we are committed and they should commit
									UE::RemoteExecutor::EndMultiServerCommitDelegate.ExecuteIfBound(ExecutingWork->RequestId, MultiServerCommitRemoteServers);
								};
							};
						});

				bool bWorkComplete = false;
				bool bWorkTransactionAborted = false;

				if (WorkTransactResult == AutoRTFM::ETransactionResult::AbortedByRequest)
				{
					using namespace UE::RemoteExecutor;

					bWorkTransactionAborted = true;

					OnTransactionAbortedDelegate.Broadcast(RequestId, ExecutingWork->ExecutionAttempts, AbortReasonDescription);

					if (AbortReason == ERemoteExecutorAbortReason::RequiresDependencies) // -V547
					{
						UE_LOG(LogRemoteExec, Verbose, TEXT("ExecutePendingWork[%d,%s] : Work ABORTED for required dependency '%s'"),
							LocalIterationNumber,
							*ExecutingWork->RequestId.ToString(),
							*AbortReasonDescription);
					}
					else if (AbortReason == ERemoteExecutorAbortReason::AbandonWork) // -V547
					{
						UE_LOG(LogRemoteExec, Verbose, TEXT("ExecutePendingWork[%d,%s] : Work ABORTED for ABANDONMENT '%s'"),
							LocalIterationNumber,
							*ExecutingWork->RequestId.ToString(),
							*AbortReasonDescription);
						bWorkComplete = true;
					}
					else
					{
						UE_LOG(LogRemoteExec, Verbose, TEXT("ExecutePendingWork[%d,%s] : Work ABORTED for unknown reason '%s'"),
							LocalIterationNumber,
							*ExecutingWork->RequestId.ToString(),
							*AbortReasonDescription);
					}

					if (!bWorkComplete)
					{
						for (int32 SubsystemIndex = 0; SubsystemIndex < Subsystems.Num(); SubsystemIndex++)
						{
							FRemoteSubsystemBase* Subsystem = Subsystems[SubsystemIndex];
							Subsystem->TickAbortedRequest();
						}
					}
				}
				else
				{
					check(AbortReason == UE::RemoteExecutor::ERemoteExecutorAbortReason::Unspecified);

					UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ExecutePendingWork[%d,%s] : Work COMPLETED after %u attempts"),
						LocalIterationNumber,
						*ExecutingWork->RequestId.ToString(),
						ExecutingWork->ExecutionAttempts);
					UE::RemoteExecutor::OnTransactionCompletedDelegate.Broadcast(RequestId, ExecutingWork->ExecutionAttempts);

					bWorkComplete = true;
				}

				if (bWorkComplete)
				{
					for (int32 SubsystemIndex = 0; SubsystemIndex < Subsystems.Num(); SubsystemIndex++)
					{
						FRemoteSubsystemBase* Subsystem = Subsystems[SubsystemIndex];
						UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ExecutePendingWork[%d,%s] : End request[%s]"),
							LocalIterationNumber,
							*ExecutingWork->RequestId.ToString(),
							Subsystem->NameForDebug());
						Subsystem->EndRequest(!bWorkTransactionAborted);
						Subsystem->ClearActiveRequest();
					}

					for (int32 SubsystemIndex = 0; SubsystemIndex < Subsystems.Num(); SubsystemIndex++)
					{
						FRemoteSubsystemBase* Subsystem = Subsystems[SubsystemIndex];
						Subsystem->DestroyRequest(ExecutingWork->RequestId);
					}

					UE::RemoteExecutor::OnTransactionReleasedDelegate.Broadcast(ExecutingWork->RequestId);

					// remove this work from the list and do not increment PendingWorkIndex
					EnqueueNextWorkFromList(ExecutingWork->WorkListIndex);
					WorksToExecute.RemoveAt(PendingWorkIndex, EAllowShrinking::No);
				}
				else
				{
					// we will revisit this later, move on to the next work
					PendingWorkIndex++;
				}
			}
			else
			{
				UE::RemoteExecutor::OnRegionBeginDelegate.ExecuteIfBound(ExecutingWork->Name);

				// execute non-transactional work
				ExecutingWork->Work();

				// remove this work from the list and do not increment PendingWorkIndex
				EnqueueNextWorkFromList(ExecutingWork->WorkListIndex);
				WorksToExecute.RemoveAt(PendingWorkIndex, EAllowShrinking::No);

				UE::RemoteExecutor::OnRegionEndDelegate.ExecuteIfBound(TEXT(""));
			}

			// it's possible this work ended with trying to perform a multi-server
			// commit that got aborted because a remote multi-server commit of higher
			// priority came in. if so, we need to break out of processing further work
			// so we can service the remote multi-server commit
			if (ActiveRemoteMultiServerCommitRequestId.IsValid())
			{
				break;
			}

			// Finally, see if we have any requests waiting that need servicing
			ConditionallyPumpNetwork(false);
		}
	}	
};

FRemoteExecutor GRemoteExecutor;

void ExecuteTransactionalInternal(FName WorkName, FRemoteWorkPriority InWorkPriority, const TFunctionRef<void(void)>& InWork)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	check(!AutoRTFM::IsClosed());

	GRemoteExecutor.EnqueueWork(WorkName, InWorkPriority, true, INDEX_NONE, [&InWork]() { InWork(); });
	UE::RemoteExecutor::ExecutePendingWork();
#else
	InWork();
#endif
}

namespace UE::RemoteExecutor
{
int32 SpeculationModeScopeCount = 0;

FSpeculationExecutionScope::FSpeculationExecutionScope()
{
	if (GRemoteExecutorAllowSpeculationMode)
	{
		++SpeculationModeScopeCount;
	}
}

FSpeculationExecutionScope::~FSpeculationExecutionScope()
{
	if (GRemoteExecutorAllowSpeculationMode)
	{
		--SpeculationModeScopeCount;
		check(SpeculationModeScopeCount >= 0);
	}
	else
	{
		SpeculationModeScopeCount = 0;
	}

#if UE_WITH_REMOTE_OBJECT_HANDLE
	if (SpeculationModeScopeCount == 0)
	{
		if (GRemoteExecutor.ExecutingWork && GRemoteExecutor.ExecutingWork->NumAbortsRequested)
		{
			AutoRTFM::AbortTransaction();
		}
	}
#endif
}

bool IsSpeculationMode()
{
	check(SpeculationModeScopeCount >= 0);
	return GRemoteExecutorAllowSpeculationMode && (SpeculationModeScopeCount > 0);
}

void RegisterRemoteSubsystem(FRemoteSubsystemBase* Subsystem)
{
	GRemoteExecutor.RegisterSubsystem(Subsystem);
}

void NotifyNetworkIsWaiting()
{
	GRemoteExecutor.bShouldPumpNetwork = true;
}

void AbortCurrentTransaction(EAbortTransactionBehavior AbortBehavior, ERemoteExecutorAbortReason AbortReason, FStringView AbortDescription)
{
	check(AutoRTFM::IsTransactional());

	UE_AUTORTFM_OPEN
	{
		GRemoteExecutor.AbortReason = AbortReason;
		GRemoteExecutor.AbortReasonDescription = AbortDescription;

		FRemoteExecutorWork* CurrentWorkItem = GRemoteExecutor.ExecutingWork;
		if (ensure(CurrentWorkItem))
		{
			CurrentWorkItem->NumAbortsRequested++;
		}
	};

	if (AutoRTFM::IsClosed())
	{
		if (AbortBehavior == EAbortTransactionBehavior::Immediately)
		{
			AutoRTFM::AbortTransaction();
		}
	}
}

void AbortTransactionRequiresDependencies(FStringView Description)
{
	EAbortTransactionBehavior AbortBehavior = IsSpeculationMode() ? EAbortTransactionBehavior::BeforeCommit : EAbortTransactionBehavior::Immediately;
	AbortCurrentTransaction(AbortBehavior, ERemoteExecutorAbortReason::RequiresDependencies, Description);
}

void AbortTransactionAndAbandonWork(FStringView Description)
{
	AbortCurrentTransaction(EAbortTransactionBehavior::Immediately, ERemoteExecutorAbortReason::AbandonWork, Description);
}

void TransactionRequiresMultiServerCommit(FStringView Description)
{
	if (GRemoteExecutor.ExecutingWork && !GRemoteExecutor.ExecutingWork->bRequiresMultiServerCommit)
	{
		GRemoteExecutor.ExecutingWork->bRequiresMultiServerCommit = true;
		GRemoteExecutor.ExecutingWork->RequiresMultiServerCommitReason = Description;

		UE_LOG(LogRemoteExec, VeryVerbose, TEXT("TransactionRequiresMultiServerCommit ACTIVATED because: %s"), *GRemoteExecutor.ExecutingWork->RequiresMultiServerCommitReason);
	}
}

void BeginRemoteMultiServerCommit(FRemoteServerId ServerId, FRemoteTransactionId RequestId, FRemoteWorkPriority RequestPriority)
{
	bool bAcceptRequest = false;
	bool bAbortLocalCommit = false;

	if (GRemoteExecutor.ActiveRemoteMultiServerCommitRequestId.IsValid())
	{
		if (GRemoteExecutor.bActiveRemoteMultiServerCommitReady)
		{
			// we already told the remote server that we are READY, so we are locked in for a moment until we finish
			UE_LOG(LogRemoteExec, VeryVerbose, TEXT("BeginRemoteMultiServerCommit %s from %s %s DENYING because we are already READY with remote multi-server commit %s %s"),
				*RequestId.ToString(),
				*ServerId.ToString(),
				*RequestPriority.ToString(),
				*GRemoteExecutor.ActiveRemoteMultiServerCommitRequestId.ToString(),
				*GRemoteExecutor.ActiveRemoteMultiServerCommitPriority.ToString());
		}
		else if (IsHigherPriority(RequestPriority, GRemoteExecutor.ActiveRemoteMultiServerCommitPriority))
		{
			UE_LOG(LogRemoteExec, VeryVerbose, TEXT("BeginRemoteMultiServerCommit %s from %s %s ACCEPTING because our remote multi-server commit %s is lower priority %s"),
				*RequestId.ToString(),
				*ServerId.ToString(),
				*RequestPriority.ToString(),
				*GRemoteExecutor.ActiveRemoteMultiServerCommitRequestId.ToString(),
				*GRemoteExecutor.ActiveRemoteMultiServerCommitPriority.ToString());

			bAcceptRequest = true;
		}
		else
		{
			UE_LOG(LogRemoteExec, VeryVerbose, TEXT("BeginRemoteMultiServerCommit %s from %s %s DENYING because we are servicing higher priority remote multi-server commit %s %s"),
				*RequestId.ToString(),
				*ServerId.ToString(),
				*RequestPriority.ToString(),
				*GRemoteExecutor.ActiveRemoteMultiServerCommitRequestId.ToString(),
				*GRemoteExecutor.ActiveRemoteMultiServerCommitPriority.ToString());
		}
	}
	else if (GRemoteExecutor.MultiServerCommitRequestId.IsValid())
	{
		// we are in a local multi-server commit - should we abort it in favor of this remote one?
		check(GRemoteExecutor.ExecutingWork);
		if (IsHigherPriority(RequestPriority, GRemoteExecutor.ExecutingWork->Priority))
		{
			UE_LOG(LogRemoteExec, VeryVerbose, TEXT("BeginRemoteMultiServerCommit %s from %s %s ACCEPTING because our local multi-server commit %s is lower priority %s"),
				*RequestId.ToString(),
				*ServerId.ToString(),
				*RequestPriority.ToString(),
				*GRemoteExecutor.MultiServerCommitRequestId.ToString(),
				*GRemoteExecutor.ExecutingWork->Priority.ToString());

			bAcceptRequest = true;
			bAbortLocalCommit = true;
		}
		else
		{
			UE_LOG(LogRemoteExec, VeryVerbose, TEXT("BeginRemoteMultiServerCommit %s from %s %s DENYING because we are locally in multi-server commit %s %s"),
				*RequestId.ToString(),
				*ServerId.ToString(),
				*RequestPriority.ToString(),
				*GRemoteExecutor.MultiServerCommitRequestId.ToString(),
				*GRemoteExecutor.ExecutingWork->Priority.ToString());
		}
	}
	else
	{
		// we aren't currently in a local multi-server commit, and we aren't
		// servicing a remote multi-server commit, so accept this
		UE_LOG(LogRemoteExec, VeryVerbose, TEXT("BeginRemoteMultiServerCommit %s %s from %s ACCEPTED"),
			*RequestId.ToString(),
			*RequestPriority.ToString(),
			*ServerId.ToString());

		bAcceptRequest = true;
	}

	if (bAcceptRequest)
	{
		// do we have to first abandon one we're working on?
		if (GRemoteExecutor.ActiveRemoteMultiServerCommitRequestId.IsValid())
		{
			AbortRemoteMultiServerCommitDelegate.Execute(GRemoteExecutor.ActiveRemoteMultiServerCommitRequestId, GRemoteExecutor.ActiveRemoteMultiServerCommitServerId);

			GRemoteExecutor.ActiveRemoteMultiServerCommitServerId = FRemoteServerId{};
			GRemoteExecutor.ActiveRemoteMultiServerCommitRequestId = FRemoteTransactionId::Invalid();
			GRemoteExecutor.ActiveRemoteMultiServerCommitPriority = FRemoteWorkPriority{};
			GRemoteExecutor.bActiveRemoteMultiServerCommitReady = false;
			GRemoteExecutor.ActiveRemoteMultiServerCommitDeferredActions.Reset();
		}

		check(!GRemoteExecutor.ActiveRemoteMultiServerCommitServerId.IsValid());
		check(!GRemoteExecutor.ActiveRemoteMultiServerCommitRequestId.IsValid());
		check(!GRemoteExecutor.ActiveRemoteMultiServerCommitPriority.IsValid());
		check(!GRemoteExecutor.bActiveRemoteMultiServerCommitReady);
		check(GRemoteExecutor.ActiveRemoteMultiServerCommitDeferredActions.Num() == 0);

		GRemoteExecutor.ActiveRemoteMultiServerCommitServerId = ServerId;
		GRemoteExecutor.ActiveRemoteMultiServerCommitRequestId = RequestId;
		GRemoteExecutor.ActiveRemoteMultiServerCommitPriority = RequestPriority;
	}
	else
	{
		AbortRemoteMultiServerCommitDelegate.Execute(RequestId, ServerId);
	}

	if (bAbortLocalCommit)
	{
		// we can't immediately abort the transaction, set this flag for it to properly shut down gracefully
		GRemoteExecutor.bMultiServerCommitRequiresAbort = true;
	}
}

void EndRemoteMultiServerCommit(FRemoteServerId ServerId, FRemoteTransactionId RequestId)
{
	UE_LOG(LogRemoteExec, VeryVerbose, TEXT("EndRemoteMultiServerCommit : %s %s"), *ServerId.ToString(), *RequestId.ToString());

	check(GRemoteExecutor.ActiveRemoteMultiServerCommitServerId == ServerId);
	check(GRemoteExecutor.ActiveRemoteMultiServerCommitRequestId == RequestId);

	for (TUniqueFunction<void()>& DeferredAction : GRemoteExecutor.ActiveRemoteMultiServerCommitDeferredActions)
	{
		DeferredAction();
	}

	GRemoteExecutor.ActiveRemoteMultiServerCommitServerId = FRemoteServerId{};
	GRemoteExecutor.ActiveRemoteMultiServerCommitRequestId = FRemoteTransactionId::Invalid();
	GRemoteExecutor.ActiveRemoteMultiServerCommitPriority = FRemoteWorkPriority{};
	GRemoteExecutor.bActiveRemoteMultiServerCommitReady = false;
	GRemoteExecutor.ActiveRemoteMultiServerCommitDeferredActions.Reset();
}

void AbandonRemoteMultiServerCommit(FRemoteServerId ServerId, FRemoteTransactionId RequestId)
{
	if ((GRemoteExecutor.ActiveRemoteMultiServerCommitServerId == ServerId) &&
		GRemoteExecutor.ActiveRemoteMultiServerCommitRequestId == RequestId)
	{
		UE_LOG(LogRemoteExec, VeryVerbose, TEXT("AbandonRemoteMultiServerCommit : %s %s"), *ServerId.ToString(), *RequestId.ToString());

		GRemoteExecutor.ActiveRemoteMultiServerCommitServerId = FRemoteServerId{};
		GRemoteExecutor.ActiveRemoteMultiServerCommitRequestId = FRemoteTransactionId::Invalid();
		GRemoteExecutor.ActiveRemoteMultiServerCommitPriority = FRemoteWorkPriority{};
		GRemoteExecutor.bActiveRemoteMultiServerCommitReady = false;
		GRemoteExecutor.ActiveRemoteMultiServerCommitDeferredActions.Reset();
	}
	else
	{
		UE_LOG(LogRemoteExec, VeryVerbose, TEXT("AbandonRemoteMultiServerCommit : %s %s IGNORING"), *ServerId.ToString(), *RequestId.ToString());
	}
}

void EnqueueRemoteMultiServerCommitAction(FRemoteServerId ServerId, FRemoteTransactionId RequestId, TUniqueFunction<void()>&& Action)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	// THIS has to sit in a holding pen...
	if ((GRemoteExecutor.ActiveRemoteMultiServerCommitServerId == ServerId) &&
		GRemoteExecutor.ActiveRemoteMultiServerCommitRequestId == RequestId)
	{
		UE_LOG(LogRemoteExec, Verbose, TEXT("EnqueueRemoteMultiServerCommitAction Enqueueing action from %s request %s"), *ServerId.ToString(), *RequestId.ToString());

		GRemoteExecutor.ActiveRemoteMultiServerCommitDeferredActions.Add(MoveTemp(Action));
	}
	else
	{
		// else we've received this message for a different multi-server commit that we no longer have active, so just abandon
		// since they would have been told previously that we were aborting it
		UE_LOG(LogRemoteExec, VeryVerbose, TEXT("EnqueueRemoteMultiServerCommitAction : IGNORING action from %s request %s"), *ServerId.ToString(), *RequestId.ToString());
	}
#endif
}

void ReadyMultiServerCommitResponse(FRemoteServerId ServerId, FRemoteTransactionId RequestId)
{
	if (GRemoteExecutor.MultiServerCommitRequestId == RequestId)
	{
		UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ReadyMultiServerCommitResponse got ready server: %s"), *ServerId.ToString());
		GRemoteExecutor.MultiServerCommitReadyServers.Add(ServerId);
	}
	else
	{
		UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ReadyMultiServerCommitResponse ignoring %s because we are working on %s"), *RequestId.ToString(), *GRemoteExecutor.MultiServerCommitRequestId.ToString());
	}
}

void AbortMultiServerCommit(FRemoteServerId ServerId, FRemoteTransactionId RequestId)
{
	if (GRemoteExecutor.MultiServerCommitRequestId == RequestId)
	{
		UE_LOG(LogRemoteExec, VeryVerbose, TEXT("AbortMultiServerCommit got valid: %s"), *RequestId.ToString());
		GRemoteExecutor.bMultiServerCommitRequiresAbort = true;
		GRemoteExecutor.MultiServerCommitReadyServers.Add(ServerId);
	}
	else
	{
		UE_LOG(LogRemoteExec, VeryVerbose, TEXT("AbortMultiServerCommit ignoring %s because we are working on %s"), *RequestId.ToString(), *GRemoteExecutor.MultiServerCommitRequestId.ToString());
	}
}

void ReadyRemoteMultiServerCommit(FRemoteServerId ServerId, FRemoteTransactionId RequestId)
{
	if ((GRemoteExecutor.ActiveRemoteMultiServerCommitServerId == ServerId) &&
		(GRemoteExecutor.ActiveRemoteMultiServerCommitRequestId == RequestId))
	{
		UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ReadyRemoteMultiServerCommit %s from %s"), *RequestId.ToString(), *ServerId.ToString());

		check(!GRemoteExecutor.bActiveRemoteMultiServerCommitReady);
		GRemoteExecutor.bActiveRemoteMultiServerCommitReady = true;

		// if everything passed OK we need to send a message back saying we're ready
		// TODO: this is where we'll need to hook code in that verifies everything
		// we received is able to be accepted
		ReadyRemoteMultiServerCommitDelegate.Execute(RequestId, ServerId);
	}
}

FRemoteWorkPriority CreateRootWorkPriority()
{
	FRemoteWorkPriority RootWorkPriority = FRemoteWorkPriority::CreateRootWorkPriority(FRemoteServerId::GetLocalServerId(), GRemoteExecutor.GenerateNextTransactionId());
	return RootWorkPriority;
}

void ExecutePendingWork()
{
	GRemoteExecutor.ExecutePendingWork();
}

void ExecuteTransactionalWithExplicitPriority(FName WorkName, FRemoteWorkPriority WorkPriority, const TFunctionRef<void(void)>& Work)
{
	ExecuteTransactionalInternal(WorkName, WorkPriority, Work);
}

void ExecuteTransactional(FName WorkName, const TFunctionRef<void(void)>& Work)
{
	FRemoteWorkPriority RootWorkPriority = FRemoteWorkPriority::CreateRootWorkPriority(FRemoteServerId::GetLocalServerId(), GRemoteExecutor.GenerateNextTransactionId());
	ExecuteTransactionalWithExplicitPriority(WorkName, RootWorkPriority, Work);
}

void EnqueueWorkWithExplicitPriority(FName WorkName, FRemoteWorkPriority WorkPriority, bool bIsTransactional, TUniqueFunction<void(void)>&& InWork)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE && UE_AUTORTFM
	GRemoteExecutor.EnqueueWork(WorkName, WorkPriority, bIsTransactional, INDEX_NONE, MoveTemp(InWork));
#else
	InWork();
#endif
}

void EnqueueWork(FName WorkName, bool bIsTransactional, TUniqueFunction<void(void)>&& InWork)
{
	FRemoteWorkPriority RootWorkPriority = FRemoteWorkPriority::CreateRootWorkPriority(FRemoteServerId::GetLocalServerId(), GRemoteExecutor.GenerateNextTransactionId());
	EnqueueWorkWithExplicitPriority(WorkName, RootWorkPriority, bIsTransactional, MoveTemp(InWork));
}

void EnqueueMigrationWork(FName WorkName, TUniqueFunction<void(void)>&& InWork)
{
	FRemoteWorkPriority RootWorkPriority = FRemoteWorkPriority::CreateRootWorkPriority(FRemoteServerId::GetLocalServerId(), GRemoteExecutor.GenerateNextTransactionId(), ERemoteWorkType::Migration);
	EnqueueWorkWithExplicitPriority(WorkName, RootWorkPriority, /*bIsTransactional=*/ true, MoveTemp(InWork));
}


void EnqueueWorkListWithExplicitPriority(FName WorkName, FRemoteWorkPriority WorkPriority, bool bIsTransactional, TArray<TUniqueFunction<void(void)>>&& InWorkList)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	GRemoteExecutor.EnqueueWorkList(WorkName, WorkPriority, bIsTransactional, MoveTemp(InWorkList));
#else
	for(int32 WorkIndex = 0; WorkIndex < InWorkList.Num(); WorkIndex++)
	{
		const TUniqueFunction<void(void)>& Work = InWorkList[WorkIndex];
		Work();
	}
#endif
}

void EnqueueWorkList(FName WorkName, bool bIsTransactional, TArray<TUniqueFunction<void(void)>>&& InWorkList)
{
	FRemoteWorkPriority RootWorkPriority = FRemoteWorkPriority::CreateRootWorkPriority(FRemoteServerId::GetLocalServerId(), GRemoteExecutor.GenerateNextTransactionId());
	EnqueueWorkListWithExplicitPriority(WorkName, RootWorkPriority, bIsTransactional, MoveTemp(InWorkList));
}

} // namespace UE::RemoteExecutor

const TCHAR* EnumToString(ERemoteWorkType WorkType)
{
	switch (WorkType)
	{
	case ERemoteWorkType::Migration:
		return TEXT("Migration");
	case ERemoteWorkType::Normal:
		return TEXT("Normal");
	default:
		checkf(false, TEXT("Unknown ERemoteWorkType %d"), (int32)WorkType);
		break;
	}
	return TEXT("");
}

FString FRemoteWorkPriority::ToString() const
{
	return FString::Format(TEXT("[pri: rsi {0} depth {1} id {2} type {3}]"),
		{ *GetRootServerId().ToString(),
		GetWorkDepth(),
		*GetRootWorkTransactionId().ToString(),
		EnumToString(GetWorkType()) });
}

FRemoteWorkPriority FRemoteWorkPriority::CreateRootWorkPriority(FRemoteServerId ServerId, FRemoteTransactionId TransactionId, ERemoteWorkType WorkType /*= ERemoteWorkType::Normal*/)
{
	FRemoteWorkPriority Result(WorkType);

	uint32 RawServerId = ServerId.GetIdNumber();

	uint32 RawTransactionId = 0;
	FMemory::Memcpy(&RawTransactionId, &TransactionId, sizeof(FRemoteTransactionId));

	constexpr uint64 RootWorkDepth = 0xFFull;

	Result.PackedData |= (static_cast<uint64>(RawServerId & 0x7FFFFFFFu) << 32);
	Result.PackedData |= (RootWorkDepth << 24);
	Result.PackedData |= (RawTransactionId & 0xFFFFFFu);

	checkf(WorkType == Result.GetWorkType(), TEXT("Work type (%u) was not properly encoded (%d)"), (uint32)WorkType, (uint32)Result.GetWorkType());
	checkf(ServerId == Result.GetRootServerId(), TEXT("Server id (%s) was not properly encoded (%s)"), *ServerId.ToString(), *Result.GetRootServerId().ToString());
	checkf(RootWorkDepth == Result.GetWorkDepth(), TEXT("Work depth (%llu) was not properly encoded (%u)"), RootWorkDepth, Result.GetWorkDepth());
	checkf(TransactionId == Result.GetRootWorkTransactionId(), TEXT("Transaction id (%u) was not properly encoded (%u)"), TransactionId.GetIdNumber(), Result.GetRootWorkTransactionId().GetIdNumber());

	return Result;
}

FRemoteWorkPriority FRemoteWorkPriority::CreateDependentWorkPriority() const
{
	FRemoteWorkPriority Result = *this;
	Result.PackedData &= 0xFFFFFFFF00FFFFFFull;

	// work depth must be non-zero else we would wrap back around
	check(GetWorkDepth() > 0);

	Result.PackedData |= static_cast<uint64>(GetWorkDepth() - 1) << 24;

	checkf(GetWorkType() == Result.GetWorkType(), TEXT("Work type (%u) changed when creating dependent work priority (%d)"), (uint32)GetWorkType(), (uint32)Result.GetWorkType());

	return Result;
}

// returns if Lhs is higher priority than Rhs
bool IsHigherPriority(FRemoteWorkPriority Lhs, FRemoteWorkPriority Rhs)
{
	return Lhs.PackedData < Rhs.PackedData;
}

bool IsEqualPriority(FRemoteWorkPriority Lhs, FRemoteWorkPriority Rhs)
{
	// they're equal if neither is higher than the other
	return !IsHigherPriority(Lhs, Rhs) && !IsHigherPriority(Rhs, Lhs);
}

bool IsHigherOrEqualPriority(FRemoteWorkPriority Lhs, FRemoteWorkPriority Rhs)
{
	return IsHigherPriority(Lhs, Rhs) || IsEqualPriority(Lhs, Rhs);
}

bool operator==(FRemoteWorkPriority Lhs, FRemoteWorkPriority Rhs)
{
	return Lhs.PackedData == Rhs.PackedData;
}

FArchive& operator<<(FArchive& Ar, FRemoteWorkPriority& Priority)
{
	Ar << Priority.PackedData;
	return Ar;
}
