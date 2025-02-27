// Copyright Epic Games, Inc. All Rights Reserved.

#include "UObject/RemoteExecutor.h"
#include "AutoRTFM/AutoRTFM.h"
#include "UObject/RemoteObject.h"

DEFINE_LOG_CATEGORY(LogRemoteExec);

namespace UE::RemoteExecutor
{
TDelegate<void()> TickNetworkDelegate;
TDelegate<TTuple<FName, FRemoteWorkPriority, TFunction<void(void)>>(void)> FetchNextDeferredRPCDelegate;

TMulticastDelegate<void(FRemoteTransactionId, FName)> OnTransactionStartingDelegate;
TMulticastDelegate<void(FRemoteTransactionId)> OnTransactionCompletedDelegate;
TMulticastDelegate<void(FRemoteTransactionId)> OnTransactionAbortedDelegate;
}

enum class ERemoteExecutorAbortReason : uint8
{
	Unspecified,
	RequiresDependencies,
	AbandonWork
};

FArchive& operator<<(FArchive& Ar, FRemoteTransactionId& Id)
{
	Ar << Id.Id;
	return Ar;
}

struct FRemoteExecutorWork
{
	FName Name;
	FRemoteTransactionId RequestId;
	FRemoteWorkPriority Priority;
	TFunction<void(void)> Work;
	TArray<void*> SubsystemRequests;
	uint32 ExecutionAttempts = 0;
};

class FRemoteExecutor
{
	TArray<FRemoteSubsystemBase*> Subsystems;

	uint32 NextTransactionRequestId = 0;

	TArray<FRemoteExecutorWork> PendingWorks;

public:
	ERemoteExecutorAbortReason AbortReason = ERemoteExecutorAbortReason::Unspecified;
	FString AbortReasonDescription;

	void RegisterSubsystem(FRemoteSubsystemBase* Subsystem)
	{
		Subsystems.Add(Subsystem);
	}

	FRemoteTransactionId GenerateNextTransactionId()
	{
		uint32 RawRequestId = NextTransactionRequestId++;
		return FRemoteTransactionId((RawRequestId++ % 0x800000u) + 1000u);
	}

	void EnqueueWork(FName WorkName, FRemoteWorkPriority InWorkPriority, const TFunction<void(void)>& InWork)
	{
		FRemoteExecutorWork& NewWork = PendingWorks.Emplace_GetRef();
		NewWork.Name = WorkName;
		NewWork.Priority = InWorkPriority;
		NewWork.Work = InWork;
	}

	void ExecutePendingWork()
	{
		uint32 LocalIterationNumber = 0;
		double LastStallPrintTime = FPlatformTime::Seconds();

		while (PendingWorks.Num() > 0)
		{
			LocalIterationNumber++;

			UE_LOG(LogRemoteExec, VeryVerbose, TEXT("ExecutePendingWork iteration %u"), LocalIterationNumber);

			// pump the network
			UE::RemoteExecutor::TickNetworkDelegate.ExecuteIfBound();

			// fetch pending RPC work
			for (;;)
			{
				TTuple<FName, FRemoteWorkPriority, TFunction<void(void)>> NewWork = UE::RemoteExecutor::FetchNextDeferredRPCDelegate.Execute();
				if (NewWork.Get<1>().IsValid())
				{
					EnqueueWork(NewWork.Get<0>(), NewWork.Get<1>(), NewWork.Get<2>());
				}
				else
				{
					break;
				}
			}

			for (int32 PendingWorkIndex = 0; PendingWorkIndex < PendingWorks.Num(); PendingWorkIndex++)
			{
				FRemoteExecutorWork& PendingWork = PendingWorks[PendingWorkIndex];

				UE_LOG(LogRemoteExec, VeryVerbose, TEXT("PendingWork[%d] '%s' RequestId %s %s"),
					PendingWorkIndex,
					*PendingWork.Name.ToString(),
					*PendingWork.RequestId.ToString(),
					*PendingWork.Priority.ToString());
			}

			for(int32 PendingWorkIndex = 0; PendingWorkIndex < PendingWorks.Num(); )
			{
				FRemoteExecutorWork& ExecutingWork = PendingWorks[PendingWorkIndex];

				UE_LOG(LogRemoteExec, VeryVerbose, TEXT("-- ExecuteTransactional : iteration %u request %s %s --"),
					LocalIterationNumber,
					*ExecutingWork.RequestId.ToString(),
					*ExecutingWork.Priority.ToString());

				if (!ExecutingWork.RequestId.IsValid())
				{
					// new request
					ExecutingWork.RequestId = GenerateNextTransactionId();

					for (int32 SubsystemIndex = 0; SubsystemIndex < Subsystems.Num(); SubsystemIndex++)
					{
						FRemoteSubsystemBase* Subsystem = Subsystems[SubsystemIndex];
						UE_LOG(LogRemoteExec, VeryVerbose, TEXT("\tcreate request[%s]"), Subsystem->NameForDebug());
						Subsystem->CreateRequest(ExecutingWork.RequestId, ExecutingWork.Priority);

						Subsystem->SetActiveRequest(ExecutingWork.RequestId);

						Subsystem->BeginRequest();
					}
				}
				else
				{
					for (int32 SubsystemIndex = 0; SubsystemIndex < Subsystems.Num(); SubsystemIndex++)
					{
						FRemoteSubsystemBase* Subsystem = Subsystems[SubsystemIndex];
						Subsystem->SetActiveRequest(ExecutingWork.RequestId);
					}
				}

				double Now = FPlatformTime::Seconds();
				bool bPrintStall = false;

				if ((Now - LastStallPrintTime) > 1.0)
				{
					LastStallPrintTime = Now;
					bPrintStall = true;
				}

				// tick the subsystems
				for (int32 SubsystemIndex = 0; SubsystemIndex < Subsystems.Num(); SubsystemIndex++)
				{
					FRemoteSubsystemBase* Subsystem = Subsystems[SubsystemIndex];
					Subsystem->Tick();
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
							UE_LOG(LogRemoteExec, VeryVerbose, TEXT("\tsubsystem %s not ready..."), Subsystem->NameForDebug());
						}
					}
				}

				if (SubsystemReadyCount != Subsystems.Num())
				{
					if (bPrintStall)
					{
						UE_LOG(LogRemoteExec, VeryVerbose, TEXT("\t%d of %d subsystems not ready..."), Subsystems.Num() - SubsystemReadyCount, Subsystems.Num());
					}

					PendingWorkIndex++;
					continue;
				}

				// all of the subsystems are ready, try to perform the work
				AbortReason = ERemoteExecutorAbortReason::Unspecified;
				AbortReasonDescription = TEXT("");

				ExecutingWork.ExecutionAttempts++;

				FRemoteTransactionId RequestId = ExecutingWork.RequestId;
				UE::RemoteExecutor::OnTransactionStartingDelegate.Broadcast(RequestId, ExecutingWork.Name);
				AutoRTFM::ETransactionResult WorkTransactResult = AutoRTFM::Transact([&ExecutingWork]()
					{
						// You can set a breakpoint inside the abort handler below to see what caused the abort,
						// or you can rely on the log output which only catches livelocks
						const uint32 ExecutionAttempts = ExecutingWork.ExecutionAttempts;
						UE_AUTORTFM_ONABORT(ExecutionAttempts)
						{
							constexpr uint32 MaxExecutionAttemptsBeforeLivelockWarning = 200;
							if ((ExecutionAttempts >= MaxExecutionAttemptsBeforeLivelockWarning) && (ExecutionAttempts % MaxExecutionAttemptsBeforeLivelockWarning) == 0)
							{
								UE_LOG(LogRemoteExec, Display, TEXT("vvv Transaction Aborted %u Times. Dumping Callstack. vvv"), ExecutionAttempts);
								FDebug::DumpStackTraceToLog(ELogVerbosity::Display);
								UE_LOG(LogRemoteExec, Display, TEXT("^^^ Transaction Aborted %u Times ^^^"), ExecutionAttempts);
							}
						};

						ExecutingWork.Work();
					});
				bool bWorkComplete = false;
				bool bWorkTransactionAborted = false;

				if (WorkTransactResult == AutoRTFM::ETransactionResult::AbortedByRequest)
				{
					bWorkTransactionAborted = true;

					UE::RemoteExecutor::OnTransactionAbortedDelegate.Broadcast(RequestId);

					if (AbortReason == ERemoteExecutorAbortReason::RequiresDependencies)
					{
						UE_LOG(LogRemoteExec, Verbose, TEXT("\twork ABORTED for required dependency '%s'"), *AbortReasonDescription);
					}
					else if (AbortReason == ERemoteExecutorAbortReason::AbandonWork)
					{
						UE_LOG(LogRemoteExec, Verbose, TEXT("\twork ABORTED for ABANDONMENT '%s'"), *AbortReasonDescription);
						bWorkComplete = true;
					}
					else
					{
						UE_LOG(LogRemoteExec, Verbose, TEXT("\twork ABORTED for unknown reason '%s'"), *AbortReasonDescription);
					}
				}
				else
				{
					check(AbortReason == ERemoteExecutorAbortReason::Unspecified);

					UE_LOG(LogRemoteExec, VeryVerbose, TEXT("\twork COMPLETED after %u attempts"), ExecutingWork.ExecutionAttempts);
					UE::RemoteExecutor::OnTransactionCompletedDelegate.Broadcast(RequestId);

					bWorkComplete = true;
				}

				if (bWorkComplete)
				{
					for (int32 SubsystemIndex = 0; SubsystemIndex < Subsystems.Num(); SubsystemIndex++)
					{
						FRemoteSubsystemBase* Subsystem = Subsystems[SubsystemIndex];
						UE_LOG(LogRemoteExec, VeryVerbose, TEXT("\tend request[%s]"), Subsystem->NameForDebug());
						Subsystem->EndRequest(!bWorkTransactionAborted);
						Subsystem->ClearActiveRequest();
					}

					for (int32 SubsystemIndex = 0; SubsystemIndex < Subsystems.Num(); SubsystemIndex++)
					{
						FRemoteSubsystemBase* Subsystem = Subsystems[SubsystemIndex];
						Subsystem->DestroyRequest(ExecutingWork.RequestId);
					}

					// remove this work from the list and do not increment PendingWorkIndex
					PendingWorks.RemoveAt(PendingWorkIndex, EAllowShrinking::No);
				}
				else
				{
					// we will revisit this later, move on to the next work
					PendingWorkIndex++;
				}
			}
		}
	}
};

FRemoteExecutor GRemoteExecutor;

void ExecuteTransactionalInternal(FName WorkName, FRemoteWorkPriority InWorkPriority, const TFunctionRef<void(void)>& InWork)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	check(!AutoRTFM::IsClosed());

	GRemoteExecutor.EnqueueWork(WorkName, InWorkPriority, [&InWork]() { InWork(); });
	GRemoteExecutor.ExecutePendingWork();
#else
	InWork();
#endif
}

namespace UE::RemoteExecutor
{
void RegisterRemoteSubsystem(FRemoteSubsystemBase* Subsystem)
{
	GRemoteExecutor.RegisterSubsystem(Subsystem);
}

void AbortTransactionRequiresDependencies(FStringView Description)
{
	UE_AUTORTFM_OPEN
	{
		GRemoteExecutor.AbortReason = ERemoteExecutorAbortReason::RequiresDependencies;
		GRemoteExecutor.AbortReasonDescription = Description;
	};

	AutoRTFM::AbortTransaction();
}

void AbortTransactionAndAbandonWork(FStringView Description)
{
	UE_AUTORTFM_OPEN
	{
		GRemoteExecutor.AbortReason = ERemoteExecutorAbortReason::AbandonWork;
		GRemoteExecutor.AbortReasonDescription = Description;
	};

	AutoRTFM::AbortTransaction();
}

FRemoteWorkPriority CreateRootWorkPriority()
{
	FRemoteWorkPriority RootWorkPriority = FRemoteWorkPriority::CreateRootWorkPriority(UE::RemoteObject::GetGlobalServerId(), GRemoteExecutor.GenerateNextTransactionId());
	return RootWorkPriority;
}

void ExecuteTransactionalWithExplicitPriority(FName WorkName, FRemoteWorkPriority WorkPriority, const TFunctionRef<void(void)>& Work)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	ExecuteTransactionalInternal(WorkName, WorkPriority, Work);
#else
	Work();
#endif
}

void ExecuteTransactional(FName WorkName, const TFunctionRef<void(void)>& Work)
{
	FRemoteWorkPriority RootWorkPriority = FRemoteWorkPriority::CreateRootWorkPriority(UE::RemoteObject::GetGlobalServerId(), GRemoteExecutor.GenerateNextTransactionId());
	ExecuteTransactionalWithExplicitPriority(WorkName, RootWorkPriority, Work);
}

} // namespace UE::RemoteExecutor

FString FRemoteWorkPriority::ToString() const
{
	return FString::Format(TEXT("[pri: rsi {0} depth {1} id {2}]"),
		{ *GetRootServerId().ToString(),
		GetWorkDepth(),
		*GetRootWorkTransactionId().ToString() });
}

FRemoteWorkPriority FRemoteWorkPriority::CreateRootWorkPriority(FRemoteServerId ServerId, FRemoteTransactionId TransactionId)
{
	FRemoteWorkPriority Result{};

	uint32 RawServerId = 0;
	FMemory::Memcpy(&RawServerId, &ServerId, sizeof(FRemoteServerId));

	uint32 RawTransactionId = 0;
	FMemory::Memcpy(&RawTransactionId, &TransactionId, sizeof(FRemoteTransactionId));

	Result.PackedData |= (static_cast<uint64>(RawServerId) << 32);
	Result.PackedData |= (0xFFull << 24);
	Result.PackedData |= (RawTransactionId & 0xFFFFFFu);
	return Result;
}

FRemoteWorkPriority FRemoteWorkPriority::CreateDependentWorkPriority() const
{
	FRemoteWorkPriority Result = *this;
	Result.PackedData &= 0xFFFFFFFF00FFFFFFull;

	// work depth must be non-zero else we would wrap back around
	check(GetWorkDepth() > 0);

	Result.PackedData |= static_cast<uint64>(GetWorkDepth() - 1) << 24;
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

FArchive& operator<<(FArchive& Ar, FRemoteWorkPriority& Priority)
{
	Ar << Priority.PackedData;
	return Ar;
}
