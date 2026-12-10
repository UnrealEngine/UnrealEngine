// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationHttpBatch.h"

#include "HAL/CriticalSection.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HttpManager.h"
#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "Logging/LogMacros.h"
#include "Misc/Optional.h"
#include "Misc/ScopeLock.h"
#include "Templates/SharedPointer.h"

DEFINE_LOG_CATEGORY_STATIC(LogLocalizationHttp, Log, All);

namespace UE::Localization::Pipeline
{

namespace Private
{
	/** How long to sleep between ticks. Short enough to stay responsive, long enough not to spin a core. */
	static constexpr float HttpTickIntervalSeconds = 0.01f;

	/** Each attempt at a request that may be retried waits this much longer than the one before, as UAT does: a
	 * request that timed out once is likely to be slow again rather than lost. */
	static constexpr float RetryableAttemptTimeoutSeconds = 250.0f;

	/** The longest any single attempt may take, matching UAT's HTTP client. */
	static constexpr float MaxAttemptTimeoutSeconds = 1300.0f;

	/** The most attempts in flight at once; the rest wait here, not in the HTTP module. A request the module holds waiting
	 * for a connection counts that wait against the connection timeout, 30 seconds by default, and a target's large
	 * downloads to one host can take longer than that, so a request queued behind them would time out without ever being
	 * sent. Enough to keep the line busy. */
	static constexpr int32 MaxAttemptsInFlight = 8;

	/** MaxAttemptsInFlight, kept under the module's own limit of connections to one server when it sets one, with a
	 * connection to spare for the request that renews the authorization, which the batch does not count. */
	static int32 GetMaxAttemptsInFlight()
	{
		const int32 MaxConnectionsPerServer = FHttpModule::Get().GetHttpMaxConnectionsPerServer();
		return MaxConnectionsPerServer > 0 ? FMath::Clamp(MaxConnectionsPerServer - 1, 1, MaxAttemptsInFlight) : MaxAttemptsInFlight;
	}

	/** Everything the completions touch. Shared with them rather than on Run's stack, so a completion that arrives
	 * after Run gave up finds it alive, sees it abandoned, and does nothing. Locked, as Run may be waiting on another
	 * thread than the one the completions arrive on. */
	struct FBatchState
	{
		struct FRequestState
		{
			FHttpBatch::FPendingRequest Pending;

			int32 AttemptsMade = 0;

			/** The last attempt whose completion was handled, so each is handled once: an attempt that could not
			 * start is finished by Run, and the HTTP module may then complete it as well. */
			int32 AttemptsFinished = 0;

			FHttpRequestPtr InFlight;
			double ResendTime = 0.0;

			/** The attempt inside ProcessRequest right now, so one that completes while it is being sent - which is how a
			 * request that fails its pre-check completes on the game thread - is known to have never started. */
			int32 AttemptBeingSent = 0;

			/** Which authorization the last attempt was sent with, and how many refusals came for one already replaced.
			 * Those are sent again without renewing, and are not counted against the attempts. */
			int32 AuthorizationGenerationSent = 0;
			int32 NumStaleRefusals = 0;
		};

		/** Recursive, as a request completed while it is being sent finishes on the thread that holds it. */
		FCriticalSection Lock;

		TArray<FRequestState> Requests;
		TArray<int32> RequestsToResend;
		int32 NumOutstanding = 0;

		/** Attempts sent and not yet finished, and the first request never sent: Run sends them in order as slots free. */
		int32 NumAttemptsInFlight = 0;
		int32 NextRequestToSend = 0;

		/** Every attempt finished, whatever came of it: what Run's watchdog counts as progress. */
		int32 NumAttemptsFinished = 0;
		int32 NumRetried = 0;
		bool bHasRefusedRequest = false;
		bool bCanRenewAuthorization = false;

		/** Counts the renewals, so a refusal of an authorization already replaced does not renew it again. */
		int32 AuthorizationGeneration = 0;
		bool bIsAbandoned = false;
	};

	static void FinishAttempt(FBatchState& State, const int32 RequestIndex, const int32 Attempt, FHttpRequestPtr Request, FHttpResponsePtr Response, const bool bConnectedSuccessfully, bool bCouldNotStart)
	{
		FScopeLock ScopeLock(&State.Lock);

		FBatchState::FRequestState& RequestState = State.Requests[RequestIndex];
		if (State.bIsAbandoned || RequestState.AttemptsFinished >= Attempt)
		{
			return;
		}
		RequestState.AttemptsFinished = Attempt;
		RequestState.InFlight.Reset();
		--State.NumAttemptsInFlight;
		++State.NumAttemptsFinished;

		// Failed while still being sent: the pre-check refused it, on the game thread, before the module reported it
		bCouldNotStart |= RequestState.AttemptBeingSent == Attempt && !bConnectedSuccessfully;
		if (bCouldNotStart)
		{
			UE_LOGF(LogLocalizationHttp, Warning, "Could not start an HTTP request to '%ls'.", Request.IsValid() ? *Request->GetURL() : TEXT("<unknown>"));
		}

		const int32 ResponseCode = Response.IsValid() ? Response->GetResponseCode() : 0;
		const bool bWasRefused = bConnectedSuccessfully && ResponseCode == EHttpResponseCodes::Denied;
		const bool bGotNoAnswer = !bConnectedSuccessfully || !Response.IsValid();

		// A refusal of an authorization a renewal has already replaced says nothing about the new one
		const bool bIsStaleRefusal = bWasRefused && RequestState.AuthorizationGenerationSent != State.AuthorizationGeneration;
		RequestState.NumStaleRefusals += bIsStaleRefusal ? 1 : 0;

		// Retried exactly when UAT's localization provider client retries, which this mimics for now rather than doing better: a 401,
		// for any request, and no answer at all (UAT's exceptions: a timeout, a lost connection, a request that could not
		// start), for an idempotent one only. Any other status, 5xx and 429 included, is final, and every resend goes
		// straight out with no backoff, as in UAT.
		const bool bShouldRetry = RequestState.AttemptsMade - RequestState.NumStaleRefusals < FHttpBatch::MaxAttempts
			&& ((bWasRefused && State.bCanRenewAuthorization)
				|| (bGotNoAnswer && RequestState.Pending.RetryPolicy == FHttpBatch::ERetryPolicy::Idempotent));

		if (bShouldRetry)
		{
			UE_LOGF(LogLocalizationHttp, Warning, "Attempt %d of %d failed for '%ls' (HTTP %d). Trying again%ls.",
				RequestState.AttemptsMade, FHttpBatch::MaxAttempts,
				Request.IsValid() ? *Request->GetURL() : TEXT("<unknown>"),
				ResponseCode,
				bWasRefused ? TEXT(" with a renewed authorization") : TEXT(""));

			++State.NumRetried;
			State.bHasRefusedRequest |= bWasRefused && !bIsStaleRefusal;

			RequestState.ResendTime = FPlatformTime::Seconds();

			// Still outstanding: it has not finished, it starts over once Run resends it
			State.RequestsToResend.Add(RequestIndex);
			return;
		}

		if (RequestState.Pending.OnComplete)
		{
			RequestState.Pending.OnComplete(Request, Response, bConnectedSuccessfully);
		}
		--State.NumOutstanding;
	}

	/** Sends the next attempt at a request. Only from the thread running the batch, which is the only one that builds
	 * requests, and without holding the lock into the HTTP module, which takes locks of its own that its ticking holds
	 * while completions arrive. */
	static void SendAttempt(const TSharedRef<FBatchState>& State, const int32 RequestIndex)
	{
		// The array is never resized once the batch runs, so the element stays where it is
		FBatchState::FRequestState& RequestState = State->Requests[RequestIndex];

		int32 Attempt = 0;
		{
			FScopeLock ScopeLock(&State->Lock);
			Attempt = ++RequestState.AttemptsMade;
			RequestState.AuthorizationGenerationSent = State->AuthorizationGeneration;
			++State->NumAttemptsInFlight;
		}

		const FHttpRequestRef Request = RequestState.Pending.MakeRequest();
		Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);
		Request->SetTimeout(RequestState.Pending.RetryPolicy == FHttpBatch::ERetryPolicy::Idempotent
			? FMath::Min(RetryableAttemptTimeoutSeconds * Attempt, MaxAttemptTimeoutSeconds)
			: MaxAttemptTimeoutSeconds);

		Request->OnProcessRequestComplete().BindLambda([State, RequestIndex, Attempt](FHttpRequestPtr CompletedRequest, FHttpResponsePtr Response, bool bConnectedSuccessfully)
		{
			FinishAttempt(*State, RequestIndex, Attempt, CompletedRequest, Response, bConnectedSuccessfully, /*bCouldNotStart*/false);
		});

		{
			FScopeLock ScopeLock(&State->Lock);
			RequestState.InFlight = Request;
			RequestState.AttemptBeingSent = Attempt;
		}

		const bool bStarted = Request->ProcessRequest();

		{
			FScopeLock ScopeLock(&State->Lock);
			RequestState.AttemptBeingSent = 0;
		}

		if (!bStarted)
		{
			// The module may or may not complete a request that never started (it does for a mocked response, which
			// is not a failure), so it is finished here, and only if the module has not already done so
			FinishAttempt(*State, RequestIndex, Attempt, Request, nullptr, /*bConnectedSuccessfully*/false, /*bCouldNotStart*/true);
		}
	}

	/** Gives up on whatever is still in flight, whose completions then do nothing. */
	static void AbandonBatch(FBatchState& State)
	{
		TArray<FHttpRequestPtr> RequestsToCancel;
		{
			FScopeLock ScopeLock(&State.Lock);
			State.bIsAbandoned = true;
			for (FBatchState::FRequestState& RequestState : State.Requests)
			{
				if (FHttpRequestPtr InFlight = MoveTemp(RequestState.InFlight))
				{
					RequestsToCancel.Add(MoveTemp(InFlight));
				}
			}
		}

		// Outside the lock: cancelling can complete a request on this thread
		for (const FHttpRequestPtr& Request : RequestsToCancel)
		{
			Request->CancelRequest();
		}
	}
}

void FHttpBatch::Add(FRequestFactory MakeRequest, FRequestComplete OnComplete, const ERetryPolicy RetryPolicy)
{
	PendingRequests.Add(FPendingRequest{ MoveTemp(MakeRequest), MoveTemp(OnComplete), RetryPolicy });
}

bool FHttpBatch::Run(const double TimeoutSeconds)
{
	if (PendingRequests.IsEmpty())
	{
		return true;
	}

	// Off the game thread, the engine loop ticks the HTTP module and delivers the completions; ticking it here too
	// would race it
	const bool bTicksHttp = IsInGameThread();

	const TSharedRef<Private::FBatchState> State = MakeShared<Private::FBatchState>();
	State->bCanRenewAuthorization = static_cast<bool>(RenewAuthorization);
	State->NumOutstanding = PendingRequests.Num();
	State->Requests.Reserve(PendingRequests.Num());
	for (FPendingRequest& PendingRequest : PendingRequests)
	{
		State->Requests.Add(Private::FBatchState::FRequestState{ MoveTemp(PendingRequest) });
	}
	PendingRequests.Reset();

	FHttpManager& HttpManager = FHttpModule::Get().GetHttpManager();

	const int32 MaxAttemptsInFlight = Private::GetMaxAttemptsInFlight();

	const double StartTime = FPlatformTime::Seconds();
	double LastTickTime = StartTime;

	// Measured from the last attempt that finished, not from the start: a batch larger than what is kept in flight
	// sends in waves, and a slow service can take longer than the timeout over the whole of it and still be working
	double LastProgressTime = StartTime;
	int32 NumAttemptsFinishedSeen = 0;

	while (true)
	{
		bool bHasRefusedRequest = false;
		TArray<int32> RequestsDue;
		{
			FScopeLock ScopeLock(&State->Lock);
			if (State->NumOutstanding <= 0)
			{
				break;
			}

			bHasRefusedRequest = State->bHasRefusedRequest;
			State->bHasRefusedRequest = false;

			// Resends first, as they have waited longest, then requests never sent, as long as a slot is free. Only this
			// thread sends, so the count cannot rise before these go out; completions only free slots.
			int32 NumFreeSlots = MaxAttemptsInFlight - State->NumAttemptsInFlight;
			const double Now = FPlatformTime::Seconds();
			State->RequestsToResend.RemoveAll([&State, &RequestsDue, &NumFreeSlots, Now](const int32 RequestIndex)
			{
				if (NumFreeSlots > 0 && State->Requests[RequestIndex].ResendTime <= Now)
				{
					RequestsDue.Add(RequestIndex);
					--NumFreeSlots;
					return true;
				}
				return false;
			});
			while (NumFreeSlots > 0 && State->NextRequestToSend < State->Requests.Num())
			{
				RequestsDue.Add(State->NextRequestToSend++);
				--NumFreeSlots;
			}
		}

		// Renewed once for every request refused since the last renewal, and before any of them is sent again. Outside
		// the lock: renewing sends a request of its own, and the completions that arrive meanwhile only queue resends.
		if (bHasRefusedRequest)
		{
			RenewAuthorization();
			{
				FScopeLock ScopeLock(&State->Lock);
				++State->AuthorizationGeneration;
			}

			// Renewing ticked the module itself, so that time is not reported to it again
			LastTickTime = FPlatformTime::Seconds();
		}

		for (const int32 RequestIndex : RequestsDue)
		{
			Private::SendAttempt(State, RequestIndex);
		}

		const double Now = FPlatformTime::Seconds();
		if (bTicksHttp)
		{
			HttpManager.Tick(static_cast<float>(Now - LastTickTime));
		}
		LastTickTime = Now;

		bool bIsDone = false;
		int32 NumOutstanding = 0;
		int32 NumNeverSent = 0;
		{
			FScopeLock ScopeLock(&State->Lock);
			NumOutstanding = State->NumOutstanding;
			NumNeverSent = State->Requests.Num() - State->NextRequestToSend;
			bIsDone = NumOutstanding <= 0;
			if (State->NumAttemptsFinished != NumAttemptsFinishedSeen)
			{
				NumAttemptsFinishedSeen = State->NumAttemptsFinished;
				LastProgressTime = Now;
			}
		}

		// Checked after the tick, so a batch whose last request just finished is not reported as given up on
		if (bIsDone)
		{
			break;
		}

		// On this thread, the one running the batch: whoever supplies the callback makes it safe here (see SetShouldCancel)
		if (ShouldCancel && ShouldCancel())
		{
			UE_LOGF(LogLocalizationHttp, Display, "Cancelled with %d HTTP request(s) still outstanding.", NumOutstanding);
			Private::AbandonBatch(*State);
			return false;
		}

		if (Now - LastProgressTime > TimeoutSeconds)
		{
			// Each attempt carries its own timeout, shorter than this, so going this long with none finishing means one
			// is neither finishing nor timing out. Abandoning the wait loses those responses, but hanging the job loses the run.
			UE_LOGF(LogLocalizationHttp, Error, "Gave up after %.0f seconds with no HTTP request finishing: %d still outstanding, %d of them never sent.",
				TimeoutSeconds, NumOutstanding, NumNeverSent);
			Private::AbandonBatch(*State);
			return false;
		}

		FPlatformProcess::Sleep(Private::HttpTickIntervalSeconds);
	}

	if (State->NumRetried > 0)
	{
		// Worth saying even when every retry succeeded: a run that quietly repeats hundreds of requests
		// is telling you something about the network or the service that a silent success would hide.
		UE_LOGF(LogLocalizationHttp, Display, "Retried %d HTTP request(s) that did not get an answer the first time.", State->NumRetried);
	}

	return true;
}

}
