// Copyright Epic Games, Inc. All Rights Reserved.

#include "UObject/RemoteExecutor.h"
#include "AutoRTFM/AutoRTFM.h"
#include "UObject/RemoteObject.h"

DEFINE_LOG_CATEGORY(LogRemoteExec);

namespace UE::RemoteExecutor
{
TDelegate<void()> TickNetworkDelegate;
TDelegate<TTuple<FRemoteWorkPriority, TFunction<void(void)>>(FRemoteWorkPriority)> FetchDeferredRPCDelegate;
TDelegate<TTuple<FRemoteWorkPriority, TFunction<void(void)>>(void)> FetchNextDeferredRPCDelegate;
TDelegate<void()> WaitForServersToSyncDelegate;

TMulticastDelegate<void()> OnTransactionCompletedDelegate;
TMulticastDelegate<void()> OnTransactionAbortedDelegate;
}

FArchive& operator<<(FArchive& Ar, FRemoteTransactionId& Id)
{
	Ar << Id.Id;
	return Ar;
}

class FRemoteExecutor
{
	TArray<FRemoteSubsystemBase*> Subsystems;

	uint32 NextTransactionRequestId = 0;

	TArray<TTuple<FRemoteWorkPriority, TFunction<void(void)>>> PendingWorks;
	TArray<FRemoteTransactionId> PendingWorksRequestId;
	TArray<TArray<void*>> PendingWorksRequests;

public:
	FString DebugLastAbortReason;

	void RegisterSubsystem(FRemoteSubsystemBase* Subsystem)
	{
		Subsystems.Add(Subsystem);
	}

	FRemoteTransactionId GenerateNextTransactionId()
	{
		uint32 RawRequestId = NextTransactionRequestId++;
		return FRemoteTransactionId((RawRequestId++ % 0x800000u) + 1000u);
	}

	void EnqueueWork(FRemoteWorkPriority InWorkPriority, const TFunction<void(void)>& InWork)
	{
		PendingWorks.Add(TTuple<FRemoteWorkPriority, TFunction<void(void)>>(InWorkPriority, InWork));
		PendingWorksRequestId.Add(FRemoteTransactionId::Invalid());
		PendingWorksRequests.Add(TArray<void*>());
	}

	void ExecutePendingWork()
	{
		uint32 LocalIterationNumber = 0;
		double LastStallPrintTime = FPlatformTime::Seconds();

		while (PendingWorks.Num() > 0)
		{
			LocalIterationNumber++;

			// first check for higher priority work and insert it at the front
			// this causes requests received later to be put at the start, because
			// earlier requests could be dependent on later ones completing
			for (;;)
			{
				TTuple<FRemoteWorkPriority, TFunction<void(void)>> NewWork = UE::RemoteExecutor::FetchDeferredRPCDelegate.Execute(PendingWorks[0].Get<0>());
				if (NewWork.Get<0>().IsValid())
				{
					PendingWorks.Insert(NewWork, 0);
					PendingWorksRequestId.Insert(FRemoteTransactionId::Invalid(), 0);
					PendingWorksRequests.Insert(TArray<void*>(), 0);

					UE_LOG(LogRemoteExec, VeryVerbose, TEXT("-- ExecuteTransactional : iteration %u popped a higher priority RPC --"), LocalIterationNumber);
				}
				else
				{
					break;
				}
			}

			TTuple<FRemoteWorkPriority, TFunction<void(void)>> ExecutingWork = PendingWorks[0];
			FRemoteWorkPriority ExecutingWorkPriority = ExecutingWork.Get<0>();
			FRemoteTransactionId ExecutingWorkRequestId = PendingWorksRequestId[0];

			UE_LOG(LogRemoteExec, VeryVerbose, TEXT("-- ExecuteTransactional : iteration %u request %s pri %s (%d PendingWorks) --"), LocalIterationNumber, *ExecutingWorkRequestId.ToString(), *ExecutingWorkPriority.ToString(), PendingWorks.Num());

			if (PendingWorks.Num() > 1)
			{
				for (int32 PWI = 0; PWI < PendingWorks.Num(); PWI++)
				{
					UE_LOG(LogRemoteExec, VeryVerbose, TEXT("\t PendingWork[%d] Request (%s) Pri (%s)"), PWI, *PendingWorksRequestId[PWI].ToString(), *PendingWorks[PWI].Get<0>().ToString());
				}
			}

			const bool bIsNewRequest = !ExecutingWorkRequestId.IsValid();

			if (bIsNewRequest)
			{
				ExecutingWorkRequestId = GenerateNextTransactionId();
				PendingWorksRequestId[0] = ExecutingWorkRequestId;
			}

			// begin requests
			UE_LOG(LogRemoteExec, VeryVerbose, TEXT("\tactivate request %s"), *ExecutingWorkRequestId.ToString());

			for (int32 SubsystemIndex = 0; SubsystemIndex < Subsystems.Num(); SubsystemIndex++)
			{
				FRemoteSubsystemBase* Subsystem = Subsystems[SubsystemIndex];

				if (bIsNewRequest)
				{
					UE_LOG(LogRemoteExec, VeryVerbose, TEXT("\tactivate request[%s] %s"), Subsystem->NameForDebug(), *ExecutingWorkRequestId.ToString());
					Subsystem->CreateRequest(ExecutingWorkRequestId);
				}

				Subsystem->SetActiveRequest(ExecutingWorkRequestId);

				if (bIsNewRequest)
				{
					UE_LOG(LogRemoteExec, VeryVerbose, TEXT("\tactivate request[%s] %s"), Subsystem->NameForDebug(), *ExecutingWorkRequestId.ToString());
					Subsystem->BeginRequest(ExecutingWorkPriority);
				}
			}

			// we might run through this loop after the work succeeds in the case
			// that the work prefetches objects that it doesn't access
			bool bWorkSucceeded = false;

			for (;;)
			{
				double Now = FPlatformTime::Seconds();
				bool bPrintStall = false;

				if ((Now - LastStallPrintTime) > 1.0)
				{
					LastStallPrintTime = Now;
					bPrintStall = true;
				}

				// we need to check to see if there is any higher priority work
				// that we need to context switch to
				bool bRequiresContextSwitch = false;
				for (;;)
				{
					TTuple<FRemoteWorkPriority, TFunction<void(void)>> NewWork = UE::RemoteExecutor::FetchDeferredRPCDelegate.Execute(ExecutingWorkPriority);
					if (NewWork.Get<0>().IsValid())
					{
						PendingWorks.Insert(NewWork, 0);
						PendingWorksRequestId.Insert(FRemoteTransactionId::Invalid(), 0);
						PendingWorksRequests.Add(TArray<void*>());

						UE_LOG(LogRemoteExec, Verbose, TEXT("\tGOT higher priority work (%s), requires context switch"), *NewWork.Get<0>().ToString());

						bRequiresContextSwitch = true;
					}
					else
					{
						break;
					}
				}

				if (bRequiresContextSwitch)
				{
					break;
				}

				// pump the network
				UE::RemoteExecutor::TickNetworkDelegate.ExecuteIfBound();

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
					continue;
				}

				// all of the subsystems are ready, try to perform the work
				if (!bWorkSucceeded)
				{
					DebugLastAbortReason = TEXT("");

					AutoRTFM::ETransactionResult WorkTransactResult = AutoRTFM::Transact([&ExecutingWork]() { ExecutingWork.Get<1>()(); });

					if (WorkTransactResult == AutoRTFM::ETransactionResult::AbortedByRequest)
					{
						// the work aborted, it should have inserted a new requested object, retry
						UE_LOG(LogRemoteExec, Verbose, TEXT("\twork ABORTED (%s)"), *DebugLastAbortReason);
						UE::RemoteExecutor::OnTransactionAbortedDelegate.Broadcast();
					}
					else
					{
						UE_LOG(LogRemoteExec, VeryVerbose, TEXT("\twork COMPLETED!"));

						bWorkSucceeded = true;
						UE::RemoteExecutor::OnTransactionCompletedDelegate.Broadcast();

						// the work succeeded, we're all done!
						break;
					}
				}
			}

			// if we get here and the work was successfully executed, we're done
			// otherwise, we broke out of the request because there are higher
			// priority pending requests that need to be serviced so we need
			// to loop back to the top
			if (bWorkSucceeded)
			{
				UE_LOG(LogRemoteExec, VeryVerbose, TEXT("-- ExecuteTransactional %s DONE --"), *ExecutingWorkRequestId.ToString());
			}
			else
			{
				UE_LOG(LogRemoteExec, Verbose, TEXT("-- ExecuteTransactional %s ABANDONED, context switching to higher priority work --"), *ExecutingWorkRequestId.ToString());
			}

			if (bWorkSucceeded)
			{
				UE_LOG(LogRemoteExec, VeryVerbose, TEXT("\tending request %s"), *ExecutingWorkRequestId.ToString());

				for (int32 SubsystemIndex = 0; SubsystemIndex < Subsystems.Num(); SubsystemIndex++)
				{
					FRemoteSubsystemBase* Subsystem = Subsystems[SubsystemIndex];
					Subsystem->EndRequest();
				}

				for (int32 SubsystemIndex = 0; SubsystemIndex < Subsystems.Num(); SubsystemIndex++)
				{
					FRemoteSubsystemBase* Subsystem = Subsystems[SubsystemIndex];
					Subsystem->DestroyRequest(ExecutingWorkRequestId);
				}

				// remove this work from the list
				PendingWorks.RemoveAt(0, EAllowShrinking::No);
				PendingWorksRequestId.RemoveAt(0, EAllowShrinking::No);
				PendingWorksRequests.RemoveAt(0, EAllowShrinking::No);
			}

			if (PendingWorks.Num() == 0)
			{
				// if we have no more pending work, then we are done executing what
				// we came here to execute. but before we start going back to find more
				// work for ourselves, try to process any pending RPCs by searching
				// for any priority available to help unblock other servers
				TTuple<FRemoteWorkPriority, TFunction<void(void)>> NewWork = UE::RemoteExecutor::FetchDeferredRPCDelegate.Execute(FRemoteWorkPriority());
				if (NewWork.Get<0>().IsValid())
				{
					PendingWorks.Add(NewWork);
					PendingWorksRequestId.Add(FRemoteTransactionId::Invalid());
					PendingWorksRequests.Add(TArray<void*>());

					UE_LOG(LogRemoteExec, VeryVerbose, TEXT("\tdone with original work, enqueueing lower priority deferred RPC"));
				}
			}
		}
	}
};

FRemoteExecutor GRemoteExecutor;

void ExecuteTransactionalInternal(FRemoteWorkPriority InWorkPriority, const TFunctionRef<void(void)>& InWork)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	check(!AutoRTFM::IsClosed());

	GRemoteExecutor.EnqueueWork(InWorkPriority, [&InWork]() { InWork(); });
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

void WaitForServersToSync()
{
	UE_LOG(LogRemoteExec, VeryVerbose, TEXT("-- WaitForServersToSync --"));
	WaitForServersToSyncDelegate.ExecuteIfBound();
}

void SetAbortReason(FStringView Reason)
{
	UE_AUTORTFM_OPEN
	{
		GRemoteExecutor.DebugLastAbortReason = Reason;
	};
}

FRemoteWorkPriority CreateRootWorkPriority()
{
	FRemoteWorkPriority RootWorkPriority = FRemoteWorkPriority::CreateRootWorkPriority(UE::RemoteObject::GetGlobalServerId(), GRemoteExecutor.GenerateNextTransactionId());
	return RootWorkPriority;
}

void ExecuteTransactionalWithExplicitPriority(FRemoteWorkPriority WorkPriority, const TFunctionRef<void(void)>& Work)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	ExecuteTransactionalInternal(WorkPriority, Work);
#else
	Work();
#endif
}

void ExecuteTransactional(const TFunctionRef<void(void)>& Work)
{
	FRemoteWorkPriority RootWorkPriority = FRemoteWorkPriority::CreateRootWorkPriority(UE::RemoteObject::GetGlobalServerId(), GRemoteExecutor.GenerateNextTransactionId());
	ExecuteTransactionalWithExplicitPriority(RootWorkPriority, Work);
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
