// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RuntimeEditCore/RuntimeEditResultFuture.h"

#include "Async/Async.h"
#include "CoreGlobals.h"
#include "Misc/AssertionMacros.h"
#include "RuntimeEditCoreLog.h"
#include "Templates/Function.h"

namespace UE::RuntimeEdit
{
	namespace Private
	{
		static void RunOnGameThread(TUniqueFunction<void()> Task)
		{
			if (IsEngineExitRequested())
			{
				return;
			}

			AsyncTask(ENamedThreads::GameThread, [Task = MoveTemp(Task)]() mutable
			{
				if (!IsEngineExitRequested())
				{
					Task();
				}
			});
		}
	}

	FResultFuture::FResultFuture(FPrivateToken, const FGuid& InBatchId)
	{
		Result.BatchId = InBatchId;
	}

	void FResultFuture::OnCompleted(FOnCompleted Callback)
	{
		if (!Callback)
		{
			return;
		}

		if (!ensureMsgf(IsInGameThread(), TEXT("Edit result callbacks are added on the game thread; this one moves there.")))
		{
			Private::RunOnGameThread([Future = AsShared(), Callback = MoveTemp(Callback)]() mutable
			{
				Future->OnCompleted(MoveTemp(Callback));
			});
			return;
		}

		if (bComplete)
		{
			const FRuntimeEditResult FinalResult = Result;
			Callback(FinalResult);
			return;
		}

		PendingCallbacks.Add(MoveTemp(Callback));
	}

	void FResultFuture::Complete(FRuntimeEditResult InResult)
	{
		if (bComplete)
		{
			UE_LOGF(LogRuntimeEdit, Error, "Edit batch %ls was completed twice; the second result is dropped.", *Result.BatchId.ToString());
			return;
		}

		if (InResult.Status == ERuntimeEditStatus::Pending)
		{
			UE_LOGF(LogRuntimeEdit, Error, "Edit batch %ls was completed while still pending; it is reported as refused.", *Result.BatchId.ToString());
			InResult.Status = ERuntimeEditStatus::Refused;
			InResult.Refusals.Add(MakeRefusal(Reasons::ApplyFailed, TEXT("The edit did not finish.")));
		}
		else if (InResult.Status == ERuntimeEditStatus::Accepted && !InResult.Refusals.IsEmpty())
		{
			UE_LOGF(LogRuntimeEdit, Error, "Edit batch %ls was accepted with refusals; it is reported as refused.", *Result.BatchId.ToString());
			InResult.Status = ERuntimeEditStatus::Refused;
		}
		else if (InResult.Status == ERuntimeEditStatus::Refused && InResult.Refusals.IsEmpty())
		{
			UE_LOGF(LogRuntimeEdit, Error, "Edit batch %ls was refused without a reason.", *Result.BatchId.ToString());
			InResult.Refusals.Add(MakeRefusal(Reasons::ApplyFailed, TEXT("The edit was refused without a reason.")));
		}

		if (Result.BatchId.IsValid())
		{
			UE_CLOGF(InResult.BatchId.IsValid() && InResult.BatchId != Result.BatchId, LogRuntimeEdit, Error, "Edit batch %ls was completed with the result of batch %ls; its own id is kept.", *Result.BatchId.ToString(), *InResult.BatchId.ToString());
			InResult.BatchId = Result.BatchId;
		}

		Result = MoveTemp(InResult);
		bComplete = true;

		TArray<FOnCompleted> Callbacks = MoveTemp(PendingCallbacks);
		for (FOnCompleted& Callback : Callbacks)
		{
			Callback(Result);
		}
	}

	void FResultFuture::CompleteDropped()
	{
		if (IsInGameThread() && bComplete)
		{
			return;
		}

		Private::RunOnGameThread([Future = AsShared()]()
		{
			if (Future->bComplete)
			{
				return;
			}

			UE_LOGF(LogRuntimeEdit, Warning, "Edit batch %ls was dropped by its authority before it completed; it is reported as refused.", *Future->Result.BatchId.ToString());
			FRuntimeEditResult Dropped;
			Dropped.Status = ERuntimeEditStatus::Refused;
			Dropped.Refusals.Add(MakeRefusal(Reasons::ApplyFailed, TEXT("The edit did not finish.")));
			Future->Complete(MoveTemp(Dropped));
		});
	}

	TSharedRef<FResultFuture> FResultFuture::MakeRefused(const FGuid& BatchId, FName Reason, FString Message)
	{
		TArray<FRuntimeEditRefusal> Refusals;
		Refusals.Add(MakeRefusal(Reason, MoveTemp(Message)));
		return MakeRefused(BatchId, MoveTemp(Refusals));
	}

	TSharedRef<FResultFuture> FResultFuture::MakeRefused(const FGuid& BatchId, TArray<FRuntimeEditRefusal> Refusals)
	{
		const TSharedRef<FResultFuture> Future = MakeShared<FResultFuture>(FPrivateToken(), BatchId);
		Future->Result.Status = ERuntimeEditStatus::Refused;
		Future->Result.Refusals = MoveTemp(Refusals);
		if (Future->Result.Refusals.IsEmpty())
		{
			UE_LOGF(LogRuntimeEdit, Error, "Edit batch %ls was refused without a reason.", *BatchId.ToString());
			Future->Result.Refusals.Add(MakeRefusal(Reasons::ApplyFailed, TEXT("The edit was refused without a reason.")));
		}
		Future->bComplete = true;
		return Future;
	}

	struct FResultPromise::FState
	{
		explicit FState(const FGuid& BatchId)
			: Future(MakeShared<FResultFuture>(FResultFuture::FPrivateToken(), BatchId))
		{
		}

		~FState()
		{
			Future->CompleteDropped();
		}

		FState(const FState&) = delete;
		FState& operator=(const FState&) = delete;

		TSharedRef<FResultFuture> Future;
	};

	FResultPromise::FResultPromise(const FGuid& BatchId)
		: State(MakeShared<FState>(BatchId))
	{
	}

	TSharedRef<FResultFuture> FResultPromise::GetFuture() const
	{
		return State->Future;
	}

	void FResultPromise::Complete(FRuntimeEditResult Result)
	{
		if (!ensureMsgf(IsInGameThread(), TEXT("Edit results are completed on the game thread; this one moves there.")))
		{
			Private::RunOnGameThread([KeptState = State, Result = MoveTemp(Result)]() mutable
			{
				const TSharedRef<FResultFuture> Future = KeptState->Future;
				Future->Complete(MoveTemp(Result));
			});
			return;
		}

		const TSharedRef<FResultFuture> Future = State->Future;
		Future->Complete(MoveTemp(Result));
	}
}
