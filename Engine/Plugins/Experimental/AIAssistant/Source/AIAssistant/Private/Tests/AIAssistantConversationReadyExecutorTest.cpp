// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/UnrealString.h"
#include "Misc/AutomationTest.h"

#include "AIAssistantConversationReadyExecutor.h"
#include "AIAssistantExecuteWhenReady.h"
#include "AIAssistantTestFlags.h"

using namespace UE::AIAssistant;

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(
	FAIAssistantConversationReadyExecutorSpec,
	"AIAssistant.Assistant.ConversationReadyExecutor",
	AIAssistantTest::Flags)
END_DEFINE_SPEC(FAIAssistantConversationReadyExecutorSpec)

void FAIAssistantConversationReadyExecutorSpec::Define()
{
	It(TEXT("returns the previous creating-conversation flag when it is set"), [this]
	{
		FConversationReadyExecutor ConversationReadyExecutor;
		TestFalse(
			TEXT("No change to conversation state"),
			ConversationReadyExecutor.SetCreatingConversation(false));
		TestFalse(
			TEXT("Creating conversation"),
			ConversationReadyExecutor.SetCreatingConversation(true));
		TestTrue(
			TEXT("Still creating conversation"),
			ConversationReadyExecutor.SetCreatingConversation(true));
		TestTrue(
			TEXT("Created conversation"),
			ConversationReadyExecutor.SetCreatingConversation(false));
		TestFalse(
			TEXT("No change to conversation state after creation"),
			ConversationReadyExecutor.SetCreatingConversation(false));
	});

	It(TEXT("defers execution until the agent environment is configured"), [this]
	{
		FConversationReadyExecutor ConversationReadyExecutor;
		TestFalse(
			TEXT("NotConfigured"),
			ConversationReadyExecutor.IsAgentEnvironmentConfigured());

		bool bExecuted = false;
		ConversationReadyExecutor.ExecuteWhenReady(
			[&bExecuted](EExecuteWhenReadyResult Result) -> void
			{
				if (Result == EExecuteWhenReadyResult::Execute) bExecuted = true;
			});
		TestFalse(TEXT("Not configured on construction"), bExecuted);

		ConversationReadyExecutor.NotifyAgentEnvironmentConfigured();
		TestTrue(TEXT("Ready when configured"), bExecuted);
		TestTrue(TEXT("Configured"), ConversationReadyExecutor.IsAgentEnvironmentConfigured());
	});

	It(TEXT("cancels queued work on reset and executes work queued afterwards"), [this]
	{
		FConversationReadyExecutor ConversationReadyExecutor;
		ConversationReadyExecutor.NotifyAgentEnvironmentConfigured();
		// Block execution.
		ConversationReadyExecutor.SetCreatingConversation(true);

		int ExecutedCount = 0;
		bool bCancelledOnReset = false;
		ConversationReadyExecutor.ExecuteWhenReady(
			[&ExecutedCount, &bCancelledOnReset](EExecuteWhenReadyResult Result) -> void
			{
				if (Result == EExecuteWhenReadyResult::Cancel) bCancelledOnReset = true;
				else ++ExecutedCount;
			});
		// Reset should drain the queue and fire each callable's cancellation channel
		// so captured promises can resolve with an error.
		ConversationReadyExecutor.Reset();
		TestEqual(TEXT("NothingExecuted"), ExecutedCount, 0);
		TestTrue(TEXT("CancellationFiredOnReset"), bCancelledOnReset);

		// Creating a new conversation flushes enqueued executions.
		TestFalse(TEXT("WasReset"), ConversationReadyExecutor.SetCreatingConversation(true));
		ConversationReadyExecutor.ExecuteWhenReady(
			[&ExecutedCount](EExecuteWhenReadyResult Result) -> void
			{
				if (Result == EExecuteWhenReadyResult::Execute) ++ExecutedCount;
			});
		// Notification should execute the enqueued operation.
		ConversationReadyExecutor.SetCreatingConversation(false);
		ConversationReadyExecutor.NotifyAgentEnvironmentConfigured();
		TestEqual(TEXT("ExecutedOnce"), ExecutedCount, 1);

		// Should execute anything else now we've notified that the conversation is ready.
		ConversationReadyExecutor.ExecuteWhenReady(
			[&ExecutedCount](EExecuteWhenReadyResult Result) -> void
			{
				if (Result == EExecuteWhenReadyResult::Execute) ++ExecutedCount;
			});
		TestEqual(TEXT("ExecutedTwice"), ExecutedCount, 2);
	});

	It(TEXT("defers execution until the conversation has been created"), [this]
	{
		FConversationReadyExecutor ConversationReadyExecutor;
		ConversationReadyExecutor.NotifyAgentEnvironmentConfigured();
		ConversationReadyExecutor.SetCreatingConversation(true);
		bool bExecuted = false;
		ConversationReadyExecutor.ExecuteWhenReady(
			[&bExecuted](EExecuteWhenReadyResult Result) -> void
			{
				if (Result == EExecuteWhenReadyResult::Execute) bExecuted = true;
			});
		TestFalse(TEXT("Not executed while creating conversation"), bExecuted);

		ConversationReadyExecutor.SetCreatingConversation(false);
		TestTrue(TEXT("Executed after conversation created"), bExecuted);
	});

	It(TEXT("executes only the most recent work once the conversation is created"), [this]
	{
		FConversationReadyExecutor ConversationReadyExecutor;
		ConversationReadyExecutor.NotifyAgentEnvironmentConfigured();
		ConversationReadyExecutor.SetCreatingConversation(true);
		int ExecutedItem = 0;
		ConversationReadyExecutor.ExecuteWhenReady(
			[&ExecutedItem](EExecuteWhenReadyResult Result) -> void
			{
				if (Result == EExecuteWhenReadyResult::Execute) ExecutedItem = 1;
			});
		ConversationReadyExecutor.ExecuteWhenReady(
			[&ExecutedItem](EExecuteWhenReadyResult Result) -> void
			{
				if (Result == EExecuteWhenReadyResult::Execute) ExecutedItem = 2;
			});
		ConversationReadyExecutor.ExecuteWhenReady(
			[&ExecutedItem](EExecuteWhenReadyResult Result) -> void
			{
				if (Result == EExecuteWhenReadyResult::Execute) ExecutedItem = 3;
			});
		TestEqual(TEXT("Not executed while creating conversation"), ExecutedItem, 0);

		ConversationReadyExecutor.SetCreatingConversation(false);
		TestEqual(TEXT("Executed after conversation created"), ExecutedItem, 3);
	});

	It(TEXT("waits on, rejects, or executes work as its delegate decides"), [this]
	{
		FExecuteWhenReady::EExecuteWhenReadyState ExecuteWhenReadyState =
			FExecuteWhenReady::EExecuteWhenReadyState::Wait;
		FConversationReadyExecutor ConversationReadyExecutor(
			[&ExecuteWhenReadyState]() -> FExecuteWhenReady::EExecuteWhenReadyState
			{
				return ExecuteWhenReadyState;
			});
		ConversationReadyExecutor.NotifyAgentEnvironmentConfigured();

		const FString LastExecutionNothing = TEXT("Nothing");
		FString LastExecution = LastExecutionNothing;
		bool bFirstCancelled = false;
		ConversationReadyExecutor.ExecuteWhenReady(
			[&LastExecution, &bFirstCancelled](EExecuteWhenReadyResult Result) -> void
			{
				if (Result == EExecuteWhenReadyResult::Cancel) bFirstCancelled = true;
				else LastExecution = TEXT("First");
			});
		TestEqual(TEXT("Should wait on the delegate"), LastExecution, LastExecutionNothing);

		ExecuteWhenReadyState = FExecuteWhenReady::EExecuteWhenReadyState::Reject;
		ConversationReadyExecutor.UpdateExecuteWhenReady();
		TestEqual(
			TEXT("Pending execution should be cleared from the queue."),
			LastExecution, LastExecutionNothing);
		TestTrue(
			TEXT("Reject should fire the cancellation channel."), bFirstCancelled);

		ExecuteWhenReadyState = FExecuteWhenReady::EExecuteWhenReadyState::Execute;
		const FString LastExecutionLast = TEXT("Nothing");
		ConversationReadyExecutor.ExecuteWhenReady(
			[&LastExecution, &LastExecutionLast](EExecuteWhenReadyResult Result) -> void
			{
				if (Result == EExecuteWhenReadyResult::Execute) LastExecution = LastExecutionLast;
			});
		TestEqual(
			TEXT("Only the most recent function should be executed."),
			LastExecution, LastExecutionLast);
	});

	It(TEXT("blocks execution while the agent environment is reconfiguring"), [this]
	{
		FConversationReadyExecutor ConversationReadyExecutor;
		ConversationReadyExecutor.NotifyAgentEnvironmentConfigured();
		TestTrue(TEXT("Configured"), ConversationReadyExecutor.IsAgentEnvironmentConfigured());

		// reconfiguring should clear the configured flag
		ConversationReadyExecutor.NotifyAgentEnvironmentReconfiguring();
		TestFalse(TEXT("NotConfiguredAfterReconfiguring"),
			ConversationReadyExecutor.IsAgentEnvironmentConfigured());

		// executor should block when agent is not configured
		bool bExecuted = false;
		ConversationReadyExecutor.ExecuteWhenReady(
			[&bExecuted](EExecuteWhenReadyResult Result) -> void
			{
				if (Result == EExecuteWhenReadyResult::Execute) bExecuted = true;
			});
		TestFalse(TEXT("NotExecutedWhileReconfiguring"), bExecuted);

		// executor should unblock when agent is configured
		ConversationReadyExecutor.NotifyAgentEnvironmentConfigured();
		TestTrue(TEXT("ExecutedAfterReconfigured"), bExecuted);
		TestTrue(TEXT("ConfiguredAgain"), ConversationReadyExecutor.IsAgentEnvironmentConfigured());
	});
}


#endif