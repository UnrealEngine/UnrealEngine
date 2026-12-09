// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "E2E/MTFWireSession.h"

#include "E2E/MTFDeferredReply.h"
#include "E2E/MTFE2ELog.h"
#include "E2E/MTFWireMessages.h"

void FMTFWireSession::HandleOpDeferred(const FMTFOpDeferred& Msg, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	if (Msg.SessionGuid != SessionGuid)
	{
		return;
	}

	FScopeLock Lock(&PendingLock);
	if (FPendingOpRecord* Found = PendingOps.Find(Msg.CorrelationId))
	{
		// A second ack (schedule park, then DeferReplyUntil) adds to the first wait.
		const double PreviousExtraSeconds = Found->bDeferred ? Found->DeferExtraSeconds : 0.0;
		Found->bDeferred = true;
		Found->DeferExtraSeconds = PreviousExtraSeconds + UE::MTF::Private::GetDeferExtraSeconds(Msg.TimeoutSeconds);
		UpdateDeferExtraLocked();
	}
}

void FMTFWireSession::UpdateDeferExtraLocked()
{
	double MaxExtraSeconds = 0.0;
	for (const TPair<int32, FPendingOpRecord>& Pair : PendingOps)
	{
		if (Pair.Value.bDeferred)
		{
			MaxExtraSeconds = FMath::Max(MaxExtraSeconds, Pair.Value.DeferExtraSeconds);
		}
	}
	UE::MTF::Private::SetControllerDeferExtraSeconds(MaxExtraSeconds);
}

void FMTFWireSession::AbandonDeferredPendingOps(const FString& Reason)
{
	TArray<TPromise<FMTFOpReplyResult>> AbandonedPromises;
	{
		FScopeLock Lock(&PendingLock);

		for (TMap<int32, FPendingOpRecord>::TIterator It(PendingOps); It; ++It)
		{
			if (It->Value.bDeferred)
			{
				UE_LOGF(LogMTFE2EProc, Log, "WireSession: abandoning deferred pending op correlation=%d: %ls", It->Key, *Reason);
				AbandonedPromises.Add(MoveTemp(It->Value.Promise));
				It.RemoveCurrent();
			}
		}
		UpdateDeferExtraLocked();
	}

	for (TPromise<FMTFOpReplyResult>& Promise : AbandonedPromises)
	{
		FMTFOpReplyResult Result;
		Result.bSucceeded = false;
		Result.ErrorText = Reason;
		Promise.SetValue(MoveTemp(Result));
	}
}
