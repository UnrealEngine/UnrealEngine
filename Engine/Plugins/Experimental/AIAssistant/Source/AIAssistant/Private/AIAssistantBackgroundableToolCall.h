// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <atomic>

#include "Async/Future.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"

namespace UE::AIAssistant
{
	/**
	 * Runs a tool call and gets its result back to the caller, even when the tool
	 * outlasts how long the caller is willing to wait for it.
	 *
	 * The call is answered once, by whichever comes first: the tool finishing, or the
	 * window running out. If the window runs out first, the tool keeps going and its
	 * result is reported separately when it lands.
	 *
	 * A call may also have a time limit. A tool still running when the limit is reached
	 * is reported as having failed with an error naming the limit, exactly as if it had
	 * finished that way, and whatever it delivers afterwards is dropped.
	 */
	class FBackgroundableToolCall
		: public TSharedFromThis<FBackgroundableToolCall, ESPMode::ThreadSafe>
	{
	public:
		using FOnToolSettled = TUniqueFunction<void(
			const TValueOrError<FString, FString>& ToolResult, bool bWasBackgrounded)>;

		/** Answers the call if neither side did, so the caller's future is never dropped. */
		~FBackgroundableToolCall();

		/**
		 * Start a tool call and wait up to BlockingWindowSeconds for it to finish.
		 *
		 * Each call starts one tool call. The object it creates looks after itself and
		 * goes away once the tool and the timer are both finished with it, so the caller
		 * only holds the returned future.
		 *
		 * Both handlers run on the game thread, so they may touch editor state directly.
		 * Whichever of them answers the call runs before the returned future is set, so what
		 * it records about the call is in place when the future's continuation reads it.
		 *
		 * @param ToolFuture The tool's result. A tool that has already finished is
		 *        reported straight away, with no waiting and no timer.
		 * @param bEnableBackgrounding Whether the call may be backgrounded at all. When
		 *        false no window is armed, OnWindowExpired never runs, and the call is
		 *        answered only when it settles, by its tool or by its time limit -
		 *        BlockingWindowSeconds is then unused.
		 * @param BlockingWindowSeconds How long to wait for the tool before answering the
		 *        caller without it. Ignored when bEnableBackgrounding is false.
		 * @param TimeLimitSeconds How long the tool may run, counted from this call and
		 *        independent of the blocking window. Zero or less arms no limit. A tool
		 *        that has already finished arms none either. A limit no longer than
		 *        BlockingWindowSeconds arms no window, so the limit's error is the answer.
		 * @param OnWindowExpired The wait ran out: the call is answered now, and the tool
		 *        carries on running.
		 * @param OnTimeLimitReached The tool outlasted TimeLimitSeconds. Runs on the game
		 *        thread before OnToolSettled reports the limit's error, so the caller can
		 *        cancel the tool and mark the call first. Never runs once the tool has
		 *        settled.
		 * @param OnToolSettled The tool finished, or reached its time limit, in which case
		 *        the result is MakeTimeLimitMessage as an error. Its bWasBackgrounded is
		 *        true when the wait had already run out, so this result is arriving late
		 *        rather than being the answer. Runs at most once.
		 * @return The caller's answer: the tool's result if it finished in time, the time
		 *         limit's error if that came first, success if the wait ran out first, or
		 *         AbandonedMessage as an error if the call was dropped before any of them.
		 */
		static TFuture<TValueOrError<void, FString>> Run(
			TFuture<TValueOrError<FString, FString>>&& ToolFuture,
			bool bEnableBackgrounding,
			float BlockingWindowSeconds,
			float TimeLimitSeconds,
			TUniqueFunction<void()>&& OnWindowExpired,
			TUniqueFunction<void()>&& OnTimeLimitReached,
			FOnToolSettled&& OnToolSettled);

		/**
		 * The error a call that reached its time limit settles with.
		 *
		 * @param TimeLimitSeconds The limit the call reached.
		 * @return A message naming the limit, so the agent and a trace both show why the call
		 *         ended.
		 */
		static FString MakeTimeLimitMessage(float TimeLimitSeconds);

		/**
		 * Not an FString: a static one would be built when the module loads and torn
		 * down during static destruction, after the log and the allocator have gone.
		 */
		static constexpr TCHAR AbandonedMessage[] =
			TEXT("Tool call abandoned before it was answered");

#if WITH_DEV_AUTOMATION_TESTS
		/**
		 * Runs on the settling thread right after a tool's result wins settlement and before
		 * it is reported, so a spec can bring the blocking window due in between.
		 */
		static TFunction<void()> OnToolResultClaimedForTesting;
#endif

	private:
		FBackgroundableToolCall(
			bool bInBackgroundingEnabled,
			float InTimeLimitSeconds,
			TUniqueFunction<void()>&& InOnWindowExpired,
			TUniqueFunction<void()>&& InOnTimeLimitReached,
			FOnToolSettled&& InOnToolSettled);

		/**
		 * Elect the blocking window to answer this call. Fails once a result has won
		 * settlement, even if that result has not been reported yet.
		 *
		 * @return True for the first caller only.
		 */
		bool ClaimReporterForWindow();

		/**
		 * Elect the one result this call settles with: the tool's, or the time limit's. The
		 * winner also claims the reporter in the same step unless the window already has it.
		 *
		 * @param bOutClaimedReporter Set to whether the winner answers the call, rather than
		 *        arriving after the window answered it. Untouched when the claim fails.
		 * @return True for the first caller only.
		 */
		bool ClaimSettlement(bool& bOutClaimedReporter);

		/** The time limit elapsed. Always on the game thread. */
		void OnTimeLimitReached();

		/**
		 * Report the result that won ClaimSettlement, on whatever thread produced it.
		 *
		 * @param Result The result the call settled with.
		 * @param bClaimedReporter What ClaimSettlement reported: true when this result is the
		 *        call's answer, false when the window answered first.
		 */
		void ReportSettled(TValueOrError<FString, FString>&& Result, bool bClaimedReporter);

		/**
		 * Settle the caller's answer, at most once.
		 *
		 * Separate from the claims: the tool claims on the thread it settled on and
		 * the value is set later on the game thread, so a claim is not proof of an answer.
		 */
		void SettleAnswer(TValueOrError<void, FString>&& Result);

		/** The window elapsed. Always on the game thread. */
		void OnWindowExpired();

		/** The tool settled, on whatever thread finished it. */
		void OnToolSettled(const TValueOrError<FString, FString>& ToolResult);

		TUniqueFunction<void()> WindowExpiredHandler;
		TUniqueFunction<void()> TimeLimitHandler;
		FOnToolSettled ToolSettledHandler;
		// Whether this call was allowed to background. Retained so the paths that only exist
		// for backgrounding can assert they are never reached with it disabled.
		const bool bBackgroundingEnabled;
		const float TimeLimitSeconds;
		static constexpr uint8 ReporterClaimedFlag = 1 << 0;
		static constexpr uint8 SettlementClaimedFlag = 1 << 1;
		// One word for both claims, so a result that wins settlement takes the reporter in the
		// same step and the window cannot answer the call between the two.
		std::atomic<uint8> Claims = 0;
		std::atomic<bool> bAnswerSettled = false;
		// Both written before the tool's continuation is attached and read from it afterwards;
		// attaching the continuation is what publishes them to the settling thread.
		FTSTicker::FDelegateHandle BackgroundTicker;
		FTSTicker::FDelegateHandle TimeLimitTicker;
		TPromise<TValueOrError<void, FString>> Answer;
	};
}
