// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/Guid.h"
#include "RuntimeEditCore/RuntimeEditResult.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

#define UE_API RUNTIMEEDITCORE_API

namespace UE::RuntimeEdit
{
	class FResultPromise;

	/**
	 * The result of one submitted batch, now or later.
	 *
	 * - Read-only: only the authority's FResultPromise completes it, exactly once.
	 * - Read it on the game thread, where its callbacks always run.
	 * - Not a TFuture: it takes any number of callbacks, and a dropped promise refuses it instead of failing a check.
	 */
	class FResultFuture final : public TSharedFromThis<FResultFuture>
	{
		struct FPrivateToken
		{
			explicit FPrivateToken() = default;
		};

	public:
		using FOnCompleted = TFunction<void(const FRuntimeEditResult&)>;

		/** Made by FResultPromise only. */
		UE_API FResultFuture(FPrivateToken, const FGuid& InBatchId);

		/** Shared, never copied: a copy would keep callbacks that no promise reaches. */
		FResultFuture(const FResultFuture&) = delete;
		FResultFuture& operator=(const FResultFuture&) = delete;

		bool IsComplete() const
		{
			return bComplete;
		}

		/** Pending, with the batch id, until complete. */
		const FRuntimeEditResult& GetResult() const
		{
			return Result;
		}

		/**
		 * Calls Callback once with the final result: when the future completes, or before returning when it already has.
		 *
		 * - Callback can run late, for example once the authority or its world went away and the batch was refused with
		 *   Reasons::ApplyFailed. Capture weak pointers and check them: anything else captured may be gone.
		 * - Game thread only. From another thread it ensures, and Callback runs on the game thread later, unless the engine is exiting.
		 */
		UE_API void OnCompleted(FOnCompleted Callback);

		/** A future already refused for one reason, for a caller that cannot reach an authority. Safe on any thread. */
		[[nodiscard]] static UE_API TSharedRef<FResultFuture> MakeRefused(const FGuid& BatchId, FName Reason, FString Message);

		/** A future already refused for every one of Refusals, or with Reasons::ApplyFailed when there is none. Safe on any thread. */
		[[nodiscard]] static UE_API TSharedRef<FResultFuture> MakeRefused(const FGuid& BatchId, TArray<FRuntimeEditRefusal> Refusals);

	private:
		friend class FResultPromise;

		/** Game thread only: FResultPromise::Complete moves there first. */
		void Complete(FRuntimeEditResult InResult);

		/**
		 * Once the last promise went away: refuses the future with Reasons::ApplyFailed on a later game-thread tick, unless it is
		 * complete by then. Any thread.
		 */
		void CompleteDropped();

		FRuntimeEditResult Result;
		TArray<FOnCompleted> PendingCallbacks;
		bool bComplete = false;
	};

	/**
	 * The authority's side of a result future, and the only way to complete one. Callers of Submit only get the future.
	 *
	 * - Copies share one result.
	 * - When the last copy goes away before completing, on any thread, the future is refused with Reasons::ApplyFailed on a later
	 *   game-thread tick, so that nothing waits for it forever.
	 * - That refusal never runs inside the destructor that dropped the last copy, as its callbacks could reenter that copy's container,
	 *   and never once the engine is exiting.
	 */
	class FResultPromise final
	{
	public:
		UE_API explicit FResultPromise(const FGuid& BatchId);

		/** The future for SubmitBatch to return. */
		[[nodiscard]] UE_API TSharedRef<FResultFuture> GetFuture() const;

		/**
		 * Makes Result final and calls the future's callbacks before returning, Submit's OnBatchCompleted listeners included. Those may
		 * submit again, to this authority too: never complete while iterating a container of promises that a submission can change.
		 *
		 * A result that breaks the contract is logged and corrected:
		 * - Pending, or Refused without a refusal, becomes refused with Reasons::ApplyFailed.
		 * - Accepted with refusals becomes Refused.
		 * - Another batch id is replaced by the future's.
		 * - A second call is dropped.
		 *
		 * Game thread only. From another thread it ensures, and the future completes on the game thread later with this result, even if
		 * the last copy goes away meanwhile. Not once the engine is exiting.
		 */
		UE_API void Complete(FRuntimeEditResult Result);

	private:
		struct FState;
		TSharedRef<FState> State;
	};
}

#undef UE_API
