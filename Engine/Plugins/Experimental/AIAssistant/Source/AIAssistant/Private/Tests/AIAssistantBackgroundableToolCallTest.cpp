// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/Array.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "Misc/AutomationTest.h"
#include "Misc/Optional.h"
#include "Templates/ValueOrError.h"

#include "AIAssistantBackgroundableToolCall.h"
#include "Tests/AIAssistantTestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAssistant
{
	namespace
	{
		struct FRecordedHandlers
		{
			TUniqueFunction<void()> OnWindowExpired()
			{
				return [this]()
				{
					++WindowExpiredCount;
					Events.Add(TEXT("window"));
				};
			}

			TUniqueFunction<void()> OnTimeLimitReached()
			{
				return [this]()
				{
					++TimeLimitReachedCount;
					Events.Add(TEXT("limit"));
				};
			}

			FBackgroundableToolCall::FOnToolSettled OnToolSettled()
			{
				return
					[this](const TValueOrError<FString, FString>& ToolResult, bool bWasBackgrounded)
					{
						++ToolSettledCount;
						Events.Add(TEXT("settled"));
						bSettledWasBackgrounded = bWasBackgrounded;
						SettledResult = ToolResult.HasError()
							? TValueOrError<FString, FString>(MakeError(ToolResult.GetError()))
							: TValueOrError<FString, FString>(MakeValue(ToolResult.GetValue()));
					};
			}

			// Records the caller's answer among the handler calls, so a test can read their order.
			void RecordAnswer(TFuture<TValueOrError<void, FString>>& Answer)
			{
				Answer.Next([this](const TValueOrError<void, FString>&)
				{
					Events.Add(TEXT("answered"));
				});
			}

			FString DescribeEvents() const
			{
				return FString::Join(Events, TEXT(","));
			}

			int32 WindowExpiredCount = 0;
			int32 TimeLimitReachedCount = 0;
			int32 ToolSettledCount = 0;
			bool bSettledWasBackgrounded = false;
			TOptional<TValueOrError<FString, FString>> SettledResult;
			TArray<FString> Events;
		};

		const FString ToolSucceeded = TEXT(R"({"result": "success"})");
		const FString ToolFailed = TEXT("the tool exploded");
		constexpr float WindowSeconds = 5.0f;
		constexpr float TimeLimitSeconds = 30.0f;
		constexpr float NoTimeLimit = 0.0f;
	}

	BEGIN_DEFINE_SPEC(
		FAIAssistantBackgroundableToolCallSpec,
		"AIAssistant.Assistant.BackgroundableToolCall",
		AIAssistantTest::Flags)

		FRecordedHandlers Handlers;
		TOptional<TPromise<TValueOrError<FString, FString>>> ToolPromise;
		bool bToolPromiseSettled = false;

		TFuture<TValueOrError<void, FString>> Run(
			float BlockingWindowSeconds = WindowSeconds,
			bool bEnableBackgrounding = true,
			float CallTimeLimitSeconds = NoTimeLimit);

		// Finish the tool, once. Tracked so teardown can settle a promise a test left
		// pending; an unset TPromise checks when destroyed. Settling also removes any
		// window still armed, so it cannot fire into a later test.
		void SettleTool(TValueOrError<FString, FString>&& ToolResult);

	END_DEFINE_SPEC(FAIAssistantBackgroundableToolCallSpec)

	TFuture<TValueOrError<void, FString>> FAIAssistantBackgroundableToolCallSpec::Run(
		float BlockingWindowSeconds, bool bEnableBackgrounding, float CallTimeLimitSeconds)
	{
		return FBackgroundableToolCall::Run(
			ToolPromise->GetFuture(), bEnableBackgrounding, BlockingWindowSeconds,
			CallTimeLimitSeconds, Handlers.OnWindowExpired(), Handlers.OnTimeLimitReached(),
			Handlers.OnToolSettled());
	}

	void FAIAssistantBackgroundableToolCallSpec::SettleTool(
		TValueOrError<FString, FString>&& ToolResult)
	{
		bToolPromiseSettled = true;
		ToolPromise->SetValue(MoveTemp(ToolResult));
	}

	void FAIAssistantBackgroundableToolCallSpec::Define()
	{
		BeforeEach([this]
		{
			Handlers = FRecordedHandlers();
			ToolPromise.Emplace();
			bToolPromiseSettled = false;
		});

		AfterEach([this]
		{
			if (!bToolPromiseSettled)
			{
				SettleTool(MakeError(FString(TEXT("cancelled"))));
			}
			ToolPromise.Reset();
			FBackgroundableToolCall::OnToolResultClaimedForTesting.Reset();
		});

		It(TEXT("keeps the call blocking until the configured window elapses"), [this]
		{
			TFuture<TValueOrError<void, FString>> Answer = Run(2.5f);

			FTSTicker::GetCoreTicker().Tick(2.0f);
			(void)TestEqual(TEXT("NotBackgroundedYet"), Handlers.WindowExpiredCount, 0);

			FTSTicker::GetCoreTicker().Tick(1.0f);
			(void)TestEqual(TEXT("Backgrounded"), Handlers.WindowExpiredCount, 1);
		});

		It(TEXT("never backgrounds a call when backgrounding is disabled"), [this]
		{
			TFuture<TValueOrError<void, FString>> Answer =
				Run(2.5f, /*bEnableBackgrounding=*/false);

			// Well past the window a scheduled call would have expired at.
			FTSTicker::GetCoreTicker().Tick(WindowSeconds * 10.0f);

			TestEqual(TEXT("WindowExpiredCount"), Handlers.WindowExpiredCount, 0);
			TestFalse(TEXT("AnswerStillPending"), Answer.IsReady());

			SettleTool(MakeValue(ToolSucceeded));

			if (!TestTrue(TEXT("AnswerReady"), Answer.IsReady()))
			{
				return;
			}
			TestTrue(TEXT("AnswerSucceeded"), Answer.Get().HasValue());
			TestFalse(TEXT("WasBackgrounded"), Handlers.bSettledWasBackgrounded);
			if (!TestTrue(TEXT("SettledResultSet"), Handlers.SettledResult.IsSet()))
			{
				return;
			}
			TestEqual(TEXT("SettledResult"), Handlers.SettledResult->GetValue(), ToolSucceeded);
		});

		It(TEXT("schedules no window when the tool has already finished"), [this]
		{
			SettleTool(MakeValue(ToolSucceeded));

			TFuture<TValueOrError<void, FString>> Answer = Run();
			FTSTicker::GetCoreTicker().Tick(WindowSeconds * 2.0f);

			(void)TestEqual(TEXT("WindowExpiredCount"), Handlers.WindowExpiredCount, 0);
			(void)TestEqual(TEXT("ToolSettledCount"), Handlers.ToolSettledCount, 1);
			(void)TestFalse(TEXT("WasBackgrounded"), Handlers.bSettledWasBackgrounded);
			(void)TestTrue(TEXT("AnswerReady"), Answer.IsReady());
		});

		It(TEXT("answers with the tool's result when the tool settles inside the window"), [this]
		{
			TFuture<TValueOrError<void, FString>> Answer = Run();

			SettleTool(MakeValue(ToolSucceeded));

			if (!TestTrue(TEXT("AnswerReady"), Answer.IsReady()))
			{
				return;
			}
			(void)TestTrue(TEXT("AnswerSucceeded"), Answer.Get().HasValue());
			(void)TestEqual(TEXT("WindowExpiredCount"), Handlers.WindowExpiredCount, 0);
			if (!TestEqual(TEXT("ToolSettledCount"), Handlers.ToolSettledCount, 1))
			{
				return;
			}
			(void)TestFalse(TEXT("WasBackgrounded"), Handlers.bSettledWasBackgrounded);
			if (!TestTrue(TEXT("SettledResultSet"), Handlers.SettledResult.IsSet()))
			{
				return;
			}
			(void)TestEqual(
				TEXT("SettledResult"), Handlers.SettledResult->GetValue(), ToolSucceeded);
		});

		It(TEXT("runs the settled handler before answering the caller inside the window"), [this]
		{
			TFuture<TValueOrError<void, FString>> Answer = Run();
			Handlers.RecordAnswer(Answer);

			SettleTool(MakeValue(ToolSucceeded));

			TestEqual(
				TEXT("Events"), Handlers.DescribeEvents(), FString(TEXT("settled,answered")));
		});

		It(TEXT("runs the window handler before answering the caller when the window expires"),
			[this]
		{
			TFuture<TValueOrError<void, FString>> Answer = Run(1.0f);
			Handlers.RecordAnswer(Answer);

			FTSTicker::GetCoreTicker().Tick(1.5f);

			TestEqual(
				TEXT("Events"), Handlers.DescribeEvents(), FString(TEXT("window,answered")));
		});

		It(TEXT("fails the caller's answer when the tool fails inside the window"), [this]
		{
			TFuture<TValueOrError<void, FString>> Answer = Run();

			SettleTool(MakeError(ToolFailed));

			if (!TestTrue(TEXT("AnswerReady"), Answer.IsReady()))
			{
				return;
			}
			if (!TestTrue(TEXT("AnswerFailed"), Answer.Get().HasError()))
			{
				return;
			}
			(void)TestEqual(TEXT("AnswerError"), Answer.Get().GetError(), ToolFailed);
		});

		It(TEXT("stops the window from firing once the tool has settled"), [this]
		{
			TFuture<TValueOrError<void, FString>> Answer = Run();

			SettleTool(MakeValue(ToolSucceeded));
			FTSTicker::GetCoreTicker().Tick(WindowSeconds * 2.0f);

			// Answered exactly once: the window is gone, and the claim would refuse it
			// even if it fired.
			(void)TestEqual(TEXT("WindowExpiredCount"), Handlers.WindowExpiredCount, 0);
			(void)TestEqual(TEXT("ToolSettledCount"), Handlers.ToolSettledCount, 1);
		});

		It(TEXT("reports the call as backgrounded when the window expires first"), [this]
		{
			TFuture<TValueOrError<void, FString>> Answer = Run();

			FTSTicker::GetCoreTicker().Tick(WindowSeconds * 2.0f);

			(void)TestEqual(TEXT("WindowExpiredCount"), Handlers.WindowExpiredCount, 1);
			(void)TestEqual(TEXT("ToolSettledCount"), Handlers.ToolSettledCount, 0);
		});

		It(TEXT("answers the caller successfully when the window expires"), [this]
		{
			// The caller advances on a backgrounded call rather than treating it as a
			// failure, so the message's remaining tool calls still run.
			TFuture<TValueOrError<void, FString>> Answer = Run();

			FTSTicker::GetCoreTicker().Tick(WindowSeconds * 2.0f);

			if (!TestTrue(TEXT("AnswerReady"), Answer.IsReady()))
			{
				return;
			}
			(void)TestTrue(TEXT("AnswerSucceeded"), Answer.Get().HasValue());
		});

		It(TEXT("answers with the tool's result when the window falls due after that result "
			"won settlement"), [this]
		{
			TFuture<TValueOrError<void, FString>> Answer = Run();
			FBackgroundableToolCall::OnToolResultClaimedForTesting = []()
			{
				FTSTicker::GetCoreTicker().Tick(WindowSeconds * 2.0f);
			};

			SettleTool(MakeError(ToolFailed));

			TestEqual(TEXT("WindowExpiredCount"), Handlers.WindowExpiredCount, 0);
			TestFalse(TEXT("SettledWasBackgrounded"), Handlers.bSettledWasBackgrounded);
			if (!TestTrue(TEXT("Answered"), Answer.IsReady()))
			{
				return;
			}
			if (!TestTrue(TEXT("AnswerFailed"), Answer.Get().HasError()))
			{
				return;
			}
			TestEqual(TEXT("AnswerError"), Answer.Get().GetError(), ToolFailed);
		});

		It(TEXT("reports the tool's outcome when it settles after the window expired"), [this]
		{
			TFuture<TValueOrError<void, FString>> Answer = Run();

			FTSTicker::GetCoreTicker().Tick(WindowSeconds * 2.0f);
			SettleTool(MakeValue(ToolSucceeded));

			if (!TestEqual(TEXT("ToolSettledCount"), Handlers.ToolSettledCount, 1))
			{
				return;
			}
			(void)TestTrue(TEXT("WasBackgrounded"), Handlers.bSettledWasBackgrounded);
			if (!TestTrue(TEXT("SettledResultSet"), Handlers.SettledResult.IsSet()))
			{
				return;
			}
			(void)TestEqual(
				TEXT("SettledResult"), Handlers.SettledResult->GetValue(), ToolSucceeded);
		});

		It(TEXT("reports a backgrounded tool's failure as its outcome"), [this]
		{
			TFuture<TValueOrError<void, FString>> Answer = Run();

			FTSTicker::GetCoreTicker().Tick(WindowSeconds * 2.0f);
			SettleTool(MakeError(ToolFailed));

			if (!TestEqual(TEXT("ToolSettledCount"), Handlers.ToolSettledCount, 1))
			{
				return;
			}
			(void)TestTrue(TEXT("WasBackgrounded"), Handlers.bSettledWasBackgrounded);
			if (!TestTrue(TEXT("SettledResultSet"), Handlers.SettledResult.IsSet()))
			{
				return;
			}
			(void)TestTrue(TEXT("SettledFailed"), Handlers.SettledResult->HasError());
			// The caller was answered successfully when the window expired; a backgrounded
			// failure arriving later must not reopen that answer.
			if (!TestTrue(TEXT("AnswerReady"), Answer.IsReady()))
			{
				return;
			}
			(void)TestTrue(TEXT("AnswerSucceeded"), Answer.Get().HasValue());
		});

		It(TEXT("fails the caller's answer with the time limit when an unbackgrounded tool "
			"outlasts it"), [this]
		{
			TFuture<TValueOrError<void, FString>> Answer =
				Run(WindowSeconds, /*bEnableBackgrounding=*/false, TimeLimitSeconds);

			FTSTicker::GetCoreTicker().Tick(TimeLimitSeconds - 1.0f);
			TestFalse(TEXT("AnswerPendingBeforeLimit"), Answer.IsReady());

			FTSTicker::GetCoreTicker().Tick(2.0f);

			TestEqual(TEXT("TimeLimitReachedCount"), Handlers.TimeLimitReachedCount, 1);
			if (!TestTrue(TEXT("AnswerReady"), Answer.IsReady()))
			{
				return;
			}
			if (!TestTrue(TEXT("AnswerFailed"), Answer.Get().HasError()))
			{
				return;
			}
			TestEqual(TEXT("AnswerError"), Answer.Get().GetError(),
				FBackgroundableToolCall::MakeTimeLimitMessage(TimeLimitSeconds));
			TestTrue(TEXT("AnswerNamesLimit"), Answer.Get().GetError().Contains(TEXT("30")));
			if (!TestEqual(TEXT("ToolSettledCount"), Handlers.ToolSettledCount, 1))
			{
				return;
			}
			TestFalse(TEXT("WasBackgrounded"), Handlers.bSettledWasBackgrounded);
		});

		It(TEXT("reports the time limit as the outcome when a backgrounded tool outlasts it"),
			[this]
		{
			TFuture<TValueOrError<void, FString>> Answer =
				Run(WindowSeconds, /*bEnableBackgrounding=*/true, TimeLimitSeconds);

			FTSTicker::GetCoreTicker().Tick(WindowSeconds + 1.0f);
			TestEqual(TEXT("WindowExpiredCount"), Handlers.WindowExpiredCount, 1);
			TestEqual(TEXT("ToolSettledCountWhileBackgrounded"), Handlers.ToolSettledCount, 0);

			FTSTicker::GetCoreTicker().Tick(TimeLimitSeconds);

			TestEqual(TEXT("TimeLimitReachedCount"), Handlers.TimeLimitReachedCount, 1);
			if (!TestEqual(TEXT("ToolSettledCount"), Handlers.ToolSettledCount, 1))
			{
				return;
			}
			TestTrue(TEXT("WasBackgrounded"), Handlers.bSettledWasBackgrounded);
			if (!TestTrue(TEXT("SettledResultSet"), Handlers.SettledResult.IsSet()))
			{
				return;
			}
			if (!TestTrue(TEXT("SettledFailed"), Handlers.SettledResult->HasError()))
			{
				return;
			}
			TestEqual(TEXT("SettledError"), Handlers.SettledResult->GetError(),
				FBackgroundableToolCall::MakeTimeLimitMessage(TimeLimitSeconds));
			// The window already answered the caller; the limit reports through the outcome.
			if (!TestTrue(TEXT("AnswerReady"), Answer.IsReady()))
			{
				return;
			}
			TestTrue(TEXT("AnswerSucceeded"), Answer.Get().HasValue());
		});

		It(TEXT("fails the caller's answer with a time limit no longer than the window, even when "
			"both elapse in one tick"), [this]
		{
			constexpr float ShortTimeLimitSeconds = WindowSeconds - 2.0f;
			TFuture<TValueOrError<void, FString>> Answer =
				Run(WindowSeconds, /*bEnableBackgrounding=*/true, ShortTimeLimitSeconds);

			FTSTicker::GetCoreTicker().Tick(WindowSeconds * 2.0f);

			TestEqual(TEXT("WindowExpiredCount"), Handlers.WindowExpiredCount, 0);
			TestEqual(TEXT("TimeLimitReachedCount"), Handlers.TimeLimitReachedCount, 1);
			if (!TestTrue(TEXT("AnswerReady"), Answer.IsReady()))
			{
				return;
			}
			if (!TestTrue(TEXT("AnswerFailed"), Answer.Get().HasError()))
			{
				return;
			}
			TestEqual(TEXT("AnswerError"), Answer.Get().GetError(),
				FBackgroundableToolCall::MakeTimeLimitMessage(ShortTimeLimitSeconds));
			TestFalse(TEXT("WasBackgrounded"), Handlers.bSettledWasBackgrounded);
		});

		It(TEXT("drops a result the tool delivers after its time limit"), [this]
		{
			TFuture<TValueOrError<void, FString>> Answer =
				Run(WindowSeconds, /*bEnableBackgrounding=*/false, TimeLimitSeconds);

			FTSTicker::GetCoreTicker().Tick(TimeLimitSeconds + 1.0f);
			SettleTool(MakeValue(ToolSucceeded));

			if (!TestEqual(TEXT("ToolSettledCount"), Handlers.ToolSettledCount, 1))
			{
				return;
			}
			if (!TestTrue(TEXT("SettledResultSet"), Handlers.SettledResult.IsSet()))
			{
				return;
			}
			TestTrue(TEXT("SettledResultIsTheLimit"), Handlers.SettledResult->HasError());
		});

		It(TEXT("returns a tool's result unchanged when it finishes inside its time limit"), [this]
		{
			TFuture<TValueOrError<void, FString>> Answer =
				Run(WindowSeconds, /*bEnableBackgrounding=*/false, TimeLimitSeconds);

			FTSTicker::GetCoreTicker().Tick(TimeLimitSeconds / 2.0f);
			SettleTool(MakeValue(ToolSucceeded));
			FTSTicker::GetCoreTicker().Tick(TimeLimitSeconds * 2.0f);

			TestEqual(TEXT("TimeLimitReachedCount"), Handlers.TimeLimitReachedCount, 0);
			if (!TestEqual(TEXT("ToolSettledCount"), Handlers.ToolSettledCount, 1))
			{
				return;
			}
			if (!TestTrue(TEXT("SettledResultSet"), Handlers.SettledResult.IsSet()))
			{
				return;
			}
			if (!TestTrue(TEXT("SettledSucceeded"), Handlers.SettledResult->HasValue()))
			{
				return;
			}
			TestEqual(TEXT("SettledResult"), Handlers.SettledResult->GetValue(), ToolSucceeded);
			if (!TestTrue(TEXT("AnswerReady"), Answer.IsReady()))
			{
				return;
			}
			TestTrue(TEXT("AnswerSucceeded"), Answer.Get().HasValue());
		});

		It(TEXT("runs the time-limit handler before the settled handler and the answer"), [this]
		{
			TFuture<TValueOrError<void, FString>> Answer =
				Run(WindowSeconds, /*bEnableBackgrounding=*/false, TimeLimitSeconds);
			Handlers.RecordAnswer(Answer);

			FTSTicker::GetCoreTicker().Tick(TimeLimitSeconds + 1.0f);

			TestEqual(TEXT("Events"), Handlers.DescribeEvents(),
				FString(TEXT("limit,settled,answered")));
		});

		It(TEXT("arms no time limit when the limit is zero"), [this]
		{
			TFuture<TValueOrError<void, FString>> Answer =
				Run(WindowSeconds, /*bEnableBackgrounding=*/false, NoTimeLimit);

			// Past the point a limit would have fallen due, and no further: the core ticker is
			// shared, so a larger step could fire other timers early.
			FTSTicker::GetCoreTicker().Tick(TimeLimitSeconds * 2.0f);

			TestEqual(TEXT("TimeLimitReachedCount"), Handlers.TimeLimitReachedCount, 0);
			TestFalse(TEXT("AnswerStillPending"), Answer.IsReady());
		});

		It(TEXT("names a fractional time limit exactly as configured"), [this]
		{
			const FString Message = FBackgroundableToolCall::MakeTimeLimitMessage(0.5f);

			TestTrue(TEXT("NamesTheLimit"), Message.Contains(TEXT("0.5-second")));
		});
	}
}

#endif  // WITH_DEV_AUTOMATION_TESTS
