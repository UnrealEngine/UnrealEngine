// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/AutomationTest.h"
#include "Templates/UniquePtr.h"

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


BEGIN_DEFINE_SPEC(
	FAIAssistantConversationReadyExecutorConversationTargetSpec,
	"AIAssistant.Assistant.ConversationReadyExecutor.ConversationTarget",
	AIAssistantTest::Flags)

	using EConversationTarget = FConversationReadyExecutor::EConversationTarget;

	TUniquePtr<FConversationReadyExecutor> Executor;
	// Results each queued operation was invoked with, indexed by queuing order. An
	// operation that has not run yet has none.
	TArray<TArray<EExecuteWhenReadyResult>> Results;
	// Indices of the operations that ran with Execute, in the order they ran.
	TArray<int32> ExecutionOrder;

	// Queue an operation that records how it is invoked, returning its index in Results.
	int32 Enqueue(EConversationTarget Target)
	{
		const int32 Index = Results.AddDefaulted();
		Executor->ExecuteWhenReady(
			[this, Index](EExecuteWhenReadyResult Result) -> void
			{
				Results[Index].Add(Result);
				if (Result == EExecuteWhenReadyResult::Execute)
				{
					ExecutionOrder.Add(Index);
				}
			},
			Target);
		return Index;
	}

	bool TestNotInvoked(const TCHAR* What, int32 Index)
	{
		return TestEqual(What, Results[Index].Num(), 0);
	}

	bool TestInvokedWith(const TCHAR* What, int32 Index, EExecuteWhenReadyResult Expected)
	{
		if (!TestEqual(What, Results[Index].Num(), 1))
		{
			return false;
		}
		return TestEqual(What, Results[Index][0], Expected);
	}
END_DEFINE_SPEC(FAIAssistantConversationReadyExecutorConversationTargetSpec)

void FAIAssistantConversationReadyExecutorConversationTargetSpec::Define()
{
	BeforeEach([this]
	{
		Executor = MakeUnique<FConversationReadyExecutor>();
		Executor->NotifyAgentEnvironmentConfigured();
	});

	AfterEach([this]
	{
		Executor.Reset();
		Results.Reset();
		ExecutionOrder.Reset();
	});

	Describe(TEXT("SetCreatingConversation"), [this]
	{
		BeforeEach([this]
		{
			// Hold operations in the queue so that starting a conversation finds them there.
			Executor->NotifyAgentEnvironmentReconfiguring();
		});

		It(TEXT("supersedes queued selected-conversation operations when a conversation starts"),
			[this]
		{
			const int32 Selected = Enqueue(EConversationTarget::Selected);
			Executor->SetCreatingConversation(true);
			TestInvokedWith(TEXT("Selected"), Selected, EExecuteWhenReadyResult::Superseded);
		});

		It(TEXT("keeps addressed operations queued while a conversation starts, then runs them"),
			[this]
		{
			const int32 Addressed = Enqueue(EConversationTarget::Addressed);
			Executor->SetCreatingConversation(true);
			TestNotInvoked(TEXT("AddressedWhileCreating"), Addressed);
			Executor->SetCreatingConversation(false);
			TestNotInvoked(TEXT("AddressedWhileReconfiguring"), Addressed);
			Executor->NotifyAgentEnvironmentConfigured();
			TestInvokedWith(
				TEXT("AddressedWhenReady"), Addressed, EExecuteWhenReadyResult::Execute);
		});

		It(TEXT("advances the creation generation when creation starts and finishes"), [this]
		{
			const uint32 Before = Executor->GetConversationCreationGeneration();
			Executor->SetCreatingConversation(true);
			const uint32 Started = Executor->GetConversationCreationGeneration();
			TestNotEqual(TEXT("AdvancedOnStart"), Started, Before);
			Executor->SetCreatingConversation(true);
			TestEqual(
				TEXT("UnchangedOnRepeatedStart"),
				Executor->GetConversationCreationGeneration(), Started);
			Executor->SetCreatingConversation(false);
			TestNotEqual(
				TEXT("AdvancedOnFinish"), Executor->GetConversationCreationGeneration(), Started);
		});

		It(TEXT("keeps the creation generation when no conversation is created"), [this]
		{
			const uint32 Before = Executor->GetConversationCreationGeneration();
			Executor->SetCreatingConversation(false);
			Executor->NotifyAgentEnvironmentConfigured();
			TestEqual(
				TEXT("Unchanged"), Executor->GetConversationCreationGeneration(), Before);
		});
	});

	Describe(TEXT("ExecuteWhenReady during conversation creation"), [this]
	{
		BeforeEach([this]
		{
			Executor->SetCreatingConversation(true);
		});

		It(TEXT("keeps earlier addressed operations queued when another operation is queued"),
			[this]
		{
			const int32 FirstAddressed = Enqueue(EConversationTarget::Addressed);
			const int32 SecondAddressed = Enqueue(EConversationTarget::Addressed);
			const int32 Selected = Enqueue(EConversationTarget::Selected);
			TestNotInvoked(TEXT("FirstAddressed"), FirstAddressed);
			TestNotInvoked(TEXT("SecondAddressed"), SecondAddressed);
			TestNotInvoked(TEXT("Selected"), Selected);

			Executor->SetCreatingConversation(false);
			const TArray<int32> ExpectedOrder{FirstAddressed, SecondAddressed, Selected};
			if (TestEqual(TEXT("NumRun"), ExecutionOrder.Num(), ExpectedOrder.Num()))
			{
				for (int32 Index = 0; Index < ExpectedOrder.Num(); ++Index)
				{
					TestEqual(FString::Printf(TEXT("RunOrder[%d]"), Index),
						ExecutionOrder[Index], ExpectedOrder[Index]);
				}
			}
		});

		It(TEXT("keeps a queued selected-conversation operation when an addressed one is queued"),
			[this]
		{
			const int32 Selected = Enqueue(EConversationTarget::Selected);
			const int32 Addressed = Enqueue(EConversationTarget::Addressed);
			TestNotInvoked(TEXT("Selected"), Selected);

			Executor->SetCreatingConversation(false);
			TestInvokedWith(TEXT("SelectedWhenReady"), Selected, EExecuteWhenReadyResult::Execute);
			TestInvokedWith(
				TEXT("AddressedWhenReady"), Addressed, EExecuteWhenReadyResult::Execute);
		});

		It(TEXT("supersedes an earlier selected-conversation operation when another is queued"),
			[this]
		{
			const int32 First = Enqueue(EConversationTarget::Selected);
			const int32 Second = Enqueue(EConversationTarget::Selected);
			TestInvokedWith(TEXT("First"), First, EExecuteWhenReadyResult::Superseded);
			TestNotInvoked(TEXT("Second"), Second);

			Executor->SetCreatingConversation(false);
			TestInvokedWith(TEXT("SecondWhenReady"), Second, EExecuteWhenReadyResult::Execute);
		});

		It(TEXT("cancels queued addressed operations on reset"), [this]
		{
			const int32 Addressed = Enqueue(EConversationTarget::Addressed);
			Executor->Reset();
			TestInvokedWith(TEXT("Addressed"), Addressed, EExecuteWhenReadyResult::Cancel);
		});

		It(TEXT("cancels queued operations when creation fails, then runs later operations"),
			[this]
		{
			const int32 Addressed = Enqueue(EConversationTarget::Addressed);
			const int32 Selected = Enqueue(EConversationTarget::Selected);
			const uint32 Before = Executor->GetConversationCreationGeneration();

			Executor->FailConversationCreation();
			TestInvokedWith(TEXT("Addressed"), Addressed, EExecuteWhenReadyResult::Cancel);
			TestInvokedWith(TEXT("Selected"), Selected, EExecuteWhenReadyResult::Cancel);
			TestNotEqual(
				TEXT("GenerationAdvanced"), Executor->GetConversationCreationGeneration(), Before);

			const int32 Later = Enqueue(EConversationTarget::Addressed);
			TestInvokedWith(TEXT("Later"), Later, EExecuteWhenReadyResult::Execute);
		});
	});
}

#endif