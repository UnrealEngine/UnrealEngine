// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Interfaces/IHttpRequest.h"
#include "Templates/Function.h"

namespace UE::Localization::Pipeline
{

/** Runs a set of HTTP requests concurrently, a few at a time, and waits for all of them. Completions are always delivered on the game
 * thread. Run on the game thread, it ticks the HTTP module itself, as a localization run in a program has no engine
 * loop to do it. Run on any other thread, it leaves the ticking to the engine loop, as an editor's is, and waits. */
class FHttpBatch
{
public:
	/** Called once a request is finished with. bConnectedSuccessfully is false if it never reached the server. */
	using FRequestComplete = TFunction<void(FHttpRequestPtr Request, FHttpResponsePtr Response, bool bConnectedSuccessfully)>;

	/** A factory rather than a request so a retry can build a fresh one: a completed request is not reliably
	 * re-sendable, and rebuilding re-applies the authorization header. */
	using FRequestFactory = TFunction<FHttpRequestRef()>;

	/** When a request that failed is sent again. */
	enum class ERetryPolicy : uint8
	{
		/** Again when it got no answer at all, or its authorization was refused (401), as UAT's localization provider client retries a
		 * download. For a request that changes nothing. */
		Idempotent,

		/** Again only when its authorization was refused (401), as UAT's client resends an upload. */
		OnlyIfRefused,
	};

	/** Queues a request. Nothing is built or sent until Run. */
	void Add(FRequestFactory MakeRequest, FRequestComplete OnComplete, ERetryPolicy RetryPolicy = ERetryPolicy::Idempotent);

	/** Renews the authorization the factories apply. Called between attempts, before a request refused with a 401 is
	 * sent again. Without it a refused request is not sent again, as it would only be refused again. Renewing waits on
	 * a request of its own, which has its own timeout rather than counting against this batch's. */
	void SetRenewAuthorization(TFunction<void()> InRenewAuthorization)
	{
		RenewAuthorization = MoveTemp(InRenewAuthorization);
	}

	/** Asked while the batch waits whether to stop, on the thread that called Run, so it has to be safe there. When it
	 * says so, what is still in flight is cancelled, its completion is never called, and Run returns false. */
	void SetShouldCancel(TFunction<bool()> InShouldCancel)
	{
		ShouldCancel = MoveTemp(InShouldCancel);
	}

	int32 Num() const
	{
		return PendingRequests.Num();
	}

	/** Sends everything queued and waits until it has all come back. Returns false if it was cancelled, or if
	 * TimeoutSeconds elapsed with no request finishing, meaning one neither completed nor timed out: either way, what is
	 * still in flight is cancelled, and no completion is called for it or for what was never sent. */
	bool Run(double TimeoutSeconds = 7200.0);

	/** Attempts made for a request that got no answer. A run makes thousands of requests, so one will occasionally
	 * drop; without this, one drop fails the whole job. */
	static constexpr int32 MaxAttempts = 5;

	struct FPendingRequest
	{
		FRequestFactory MakeRequest;
		FRequestComplete OnComplete;
		ERetryPolicy RetryPolicy = ERetryPolicy::Idempotent;
	};

private:
	TArray<FPendingRequest> PendingRequests;
	TFunction<void()> RenewAuthorization;
	TFunction<bool()> ShouldCancel;
};

}
