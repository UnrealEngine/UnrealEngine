// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantBackgroundableToolCall.h"

#include "Async/Async.h"
#include "CoreGlobals.h"

namespace UE::AIAssistant
{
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

	const FString FBackgroundableToolCall::AbandonedMessage =
		TEXT("Tool call abandoned before it was answered");

	FBackgroundableToolCall::FBackgroundableToolCall(
		TUniqueFunction<void()>&& InOnWindowExpired, FOnToolSettled&& InOnToolSettled) :
		WindowExpiredHandler(MoveTemp(InOnWindowExpired)),
		ToolSettledHandler(MoveTemp(InOnToolSettled))
	{
		check(WindowExpiredHandler);
		check(ToolSettledHandler);
	}

	FBackgroundableToolCall::~FBackgroundableToolCall()
	{
		// Unconditional: a taken claim is not proof the promise was set (see SettleAnswer),
		// and UE checks on an unfulfilled promise. SettleAnswer no-ops if it was set.
		SettleAnswer(MakeError(AbandonedMessage));
	}

	bool FBackgroundableToolCall::ClaimReporter()
	{
		bool bExpected = false;
		return bReporterClaimed.compare_exchange_strong(bExpected, true);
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
		float BlockingWindowSeconds,
		TUniqueFunction<void()>&& OnWindowExpired,
		FOnToolSettled&& OnToolSettled)
	{
		// MakeShareable rather than MakeShared: the constructor is private so a caller
		// cannot create one outside a run.
		TSharedRef<FBackgroundableToolCall, ESPMode::ThreadSafe> Call =
			MakeShareable(new FBackgroundableToolCall(
				MoveTemp(OnWindowExpired), MoveTemp(OnToolSettled)));

		// Scheduled before the continuation is attached; see BackgroundTicker's declaration.
		if (!ToolFuture.IsReady())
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

		ToolFuture.Next(
			[Call](const TValueOrError<FString, FString>& ToolResult)
			{
				Call->OnToolSettled(ToolResult);
			});

		return Call->Answer.GetFuture();
	}

	void FBackgroundableToolCall::OnWindowExpired()
	{
		if (!ClaimReporter())
		{
			return;
		}

		WindowExpiredHandler();
		SettleAnswer(MakeValue());
	}

	void FBackgroundableToolCall::OnToolSettled(
		const TValueOrError<FString, FString>& ToolResult)
	{
		// Claimed here rather than on the game thread so the race with the window is
		// decided the moment the tool settles, not a frame later.
		const bool bClaimed = ClaimReporter();
		if (bClaimed)
		{
			// Thread-safe, and a no-op on a window that already fired or was never armed.
			FTSTicker::GetCoreTicker().RemoveTicker(BackgroundTicker);
		}

		RunOnGameThread(
			[Self = AsShared(), Result = CloneResult(ToolResult), bClaimed]() mutable
			{
				Self->ToolSettledHandler(Result, /*bWasBackgrounded=*/!bClaimed);
				if (!bClaimed)
				{
					return;
				}
				Self->SettleAnswer(Result.HasError()
					? TValueOrError<void, FString>(MakeError(Result.GetError()))
					: TValueOrError<void, FString>(MakeValue()));
			});
	}
}
