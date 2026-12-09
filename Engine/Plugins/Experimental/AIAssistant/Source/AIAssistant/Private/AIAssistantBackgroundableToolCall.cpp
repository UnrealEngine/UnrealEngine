// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AIAssistantBackgroundableToolCall.h"

#include "Async/Async.h"
#include "CoreGlobals.h"

namespace UE::AIAssistant
{
#if WITH_DEV_AUTOMATION_TESTS
	TFunction<void()> FBackgroundableToolCall::OnToolResultClaimedForTesting;
#endif

	namespace
	{
		// Copy a result so it can outlive the continuation that delivered it, which a
		// handler marshalled to the game thread does.
		TValueOrError<FString, FString> CloneResult(
			const TValueOrError<FString, FString>& Result)
		{
			if (Result.HasError())
			{
				return MakeError(Result.GetError());
			}
			return MakeValue(Result.GetValue());
		}

		// Inline when already on the game thread, to avoid a frame of latency.
		void RunOnGameThread(TUniqueFunction<void()>&& Work)
		{
			if (IsInGameThread())
			{
				Work();
				return;
			}
			AsyncTask(ENamedThreads::GameThread, MoveTemp(Work));
		}
	}

	FBackgroundableToolCall::FBackgroundableToolCall(
		bool bInBackgroundingEnabled,
		float InTimeLimitSeconds,
		TUniqueFunction<void()>&& InOnWindowExpired,
		TUniqueFunction<void()>&& InOnTimeLimitReached,
		FOnToolSettled&& InOnToolSettled) :
		WindowExpiredHandler(MoveTemp(InOnWindowExpired)),
		TimeLimitHandler(MoveTemp(InOnTimeLimitReached)),
		ToolSettledHandler(MoveTemp(InOnToolSettled)),
		bBackgroundingEnabled(bInBackgroundingEnabled),
		TimeLimitSeconds(InTimeLimitSeconds)
	{
		check(WindowExpiredHandler);
		check(TimeLimitHandler);
		check(ToolSettledHandler);
	}

	FString FBackgroundableToolCall::MakeTimeLimitMessage(float TimeLimitSeconds)
	{
		return FString::Printf(
			TEXT("Tool call failed: it was still running after its %g-second time limit, "
				"so the editor stopped waiting for it. Try a different approach."),
			TimeLimitSeconds);
	}

	FBackgroundableToolCall::~FBackgroundableToolCall()
	{
		// Unconditional: a taken claim is not proof the promise was set (see SettleAnswer),
		// and UE checks on an unfulfilled promise. SettleAnswer no-ops if it was set.
		SettleAnswer(MakeError(AbandonedMessage));
	}

	bool FBackgroundableToolCall::ClaimReporterForWindow()
	{
		// A won settlement always holds the reporter too, so the reporter bit alone decides.
		const uint8 PreviousClaims = Claims.fetch_or(ReporterClaimedFlag);
		return (PreviousClaims & ReporterClaimedFlag) == 0;
	}

	bool FBackgroundableToolCall::ClaimSettlement(bool& bOutClaimedReporter)
	{
		const uint8 PreviousClaims = Claims.fetch_or(SettlementClaimedFlag | ReporterClaimedFlag);
		if ((PreviousClaims & SettlementClaimedFlag) != 0)
		{
			return false;
		}
		bOutClaimedReporter = (PreviousClaims & ReporterClaimedFlag) == 0;
		return true;
	}

	void FBackgroundableToolCall::SettleAnswer(TValueOrError<void, FString>&& Result)
	{
		bool bExpected = false;
		if (!bAnswerSettled.compare_exchange_strong(bExpected, true))
		{
			return;
		}
		Answer.SetValue(MoveTemp(Result));
	}

	TFuture<TValueOrError<void, FString>> FBackgroundableToolCall::Run(
		TFuture<TValueOrError<FString, FString>>&& ToolFuture,
		bool bEnableBackgrounding,
		float BlockingWindowSeconds,
		float TimeLimitSeconds,
		TUniqueFunction<void()>&& OnWindowExpired,
		TUniqueFunction<void()>&& OnTimeLimitReached,
		FOnToolSettled&& OnToolSettled)
	{
		// MakeShareable rather than MakeShared: the constructor is private so a caller
		// cannot create one outside a run.
		TSharedRef<FBackgroundableToolCall, ESPMode::ThreadSafe> Call =
			MakeShareable(new FBackgroundableToolCall(
				bEnableBackgrounding, TimeLimitSeconds, MoveTemp(OnWindowExpired),
				MoveTemp(OnTimeLimitReached), MoveTemp(OnToolSettled)));

		const bool bArmsTimeLimit = TimeLimitSeconds > 0.0f && !ToolFuture.IsReady();
		// A limit no later than the window always falls due first. Arming the window as well
		// would let it win a tick in which both fall due, because the ticker runs due elements
		// in the order they were added rather than by deadline.
		const bool bLimitPrecedesWindow =
			bArmsTimeLimit && TimeLimitSeconds <= BlockingWindowSeconds;

		// Scheduled before the continuation is attached; see BackgroundTicker's declaration.
		// With no window armed, the call is answered only when it settles: by its tool, or by
		// its time limit.
		if (bEnableBackgrounding && !bLimitPrecedesWindow && !ToolFuture.IsReady())
		{
			Call->BackgroundTicker = FTSTicker::GetCoreTicker().AddTicker(
				FTickerDelegate::CreateLambda(
					[Call](float) -> bool
					{
						Call->OnWindowExpired();
						return false;
					}),
				BlockingWindowSeconds);
		}

		// A game-thread timer like the window, so it cannot fire while a tool blocks that
		// thread; only a call whose tool yields the game thread can be answered by it.
		if (bArmsTimeLimit)
		{
			Call->TimeLimitTicker = FTSTicker::GetCoreTicker().AddTicker(
				FTickerDelegate::CreateLambda(
					[Call](float) -> bool
					{
						Call->OnTimeLimitReached();
						return false;
					}),
				TimeLimitSeconds);
		}

		ToolFuture.Next(
			[Call](const TValueOrError<FString, FString>& ToolResult)
			{
				Call->OnToolSettled(ToolResult);
			});

		return Call->Answer.GetFuture();
	}

	void FBackgroundableToolCall::OnWindowExpired()
	{
		checkf(bBackgroundingEnabled,
			TEXT("A blocking window expired with backgrounding disabled; no window is armed "
				"in that case, so the call should only ever be answered when it settles"));

		if (!ClaimReporterForWindow())
		{
			return;
		}

		WindowExpiredHandler();
		SettleAnswer(MakeValue());
	}

	void FBackgroundableToolCall::OnTimeLimitReached()
	{
		// Lost to the tool settling on another thread: its result is already being reported.
		bool bClaimedReporter = false;
		if (!ClaimSettlement(bClaimedReporter))
		{
			return;
		}

		TimeLimitHandler();
		ReportSettled(MakeError(MakeTimeLimitMessage(TimeLimitSeconds)), bClaimedReporter);
	}

	void FBackgroundableToolCall::OnToolSettled(
		const TValueOrError<FString, FString>& ToolResult)
	{
		// The time limit settled the call already, so this late result has nowhere to go.
		bool bClaimedReporter = false;
		if (!ClaimSettlement(bClaimedReporter))
		{
			return;
		}

#if WITH_DEV_AUTOMATION_TESTS
		if (OnToolResultClaimedForTesting)
		{
			OnToolResultClaimedForTesting();
		}
#endif

		// Thread-safe, and a no-op on a limit that was never armed.
		FTSTicker::GetCoreTicker().RemoveTicker(TimeLimitTicker);
		ReportSettled(CloneResult(ToolResult), bClaimedReporter);
	}

	void FBackgroundableToolCall::ReportSettled(
		TValueOrError<FString, FString>&& Result, bool bClaimedReporter)
	{
		if (bClaimedReporter)
		{
			// Thread-safe, and a no-op on a window that already fired or was never armed.
			FTSTicker::GetCoreTicker().RemoveTicker(BackgroundTicker);
		}

		RunOnGameThread(
			[Self = AsShared(), Result = MoveTemp(Result), bClaimedReporter]() mutable
			{
				Self->ToolSettledHandler(Result, /*bWasBackgrounded=*/!bClaimedReporter);
				if (!bClaimedReporter)
				{
					return;
				}
				Self->SettleAnswer(Result.HasError()
					? TValueOrError<void, FString>(MakeError(Result.GetError()))
					: TValueOrError<void, FString>(MakeValue()));
			});
	}
}
