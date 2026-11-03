// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Async/TaskGraphInterfaces.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Logging/SubmitToolLog.h"
#include "Logic/TasksService.h"
#include "Logic/Services/SubmitToolServiceProvider.h"
#include "Logic/Validators/ValidatorBase.h"
#include "Parameters/SubmitToolParameters.h"

namespace
{
	/// Never ready to start; reports BlockReason as its operator block.
	class FBlockedTask : public FValidatorBase
	{
	public:
		FBlockedTask(const FSubmitToolParameters& InParameters, TSharedRef<FSubmitToolServiceProvider> InProvider, const FName& InNameId = FName(TEXT("BlockedTask")), const FString& InDefinition = FString{})
			: FValidatorBase(InNameId, InParameters, InProvider, InDefinition)
		{
		}

		virtual const FString& GetValidatorTypeName() const override
		{
			static const FString TypeName = TEXT("BlockedTask");
			return TypeName;
		}
		virtual bool CanStartTask() const override { return false; }
		virtual FString GetOperatorBlockReason() const override { return BlockReason; }

		FString BlockReason;

	protected:
		virtual bool Validate(const FString&, const TArray<FSCFileRef>&, const TArray<const FTag*>&) override { return true; }
	};

	class FTestTasksService : public FTasksService
	{
	public:
		explicit FTestTasksService(TWeakPtr<FSubmitToolServiceProvider> InProvider)
			: FTasksService({}, TEXT("Test"), MoveTemp(InProvider))
		{
		}

		bool bHeadless = false;

	protected:
		virtual bool IsHeadless() const override { return bHeadless; }
	};

	struct FFixture
	{
		// Expected failures log at Error, which Horde counts as step errors. Declared first so they outlast everything below.
		FLogScopedVerbosityOverride SilenceValidators{ &LogValidators, ELogVerbosity::Fatal };
		FLogScopedVerbosityOverride SilenceValidatorsResult{ &LogValidatorsResult, ELogVerbosity::Fatal };

		// Owned here so it outlives the task, which keeps a reference to it.
		FSubmitToolParameters Parameters;
		TSharedRef<FSubmitToolServiceProvider> Provider = MakeShared<FSubmitToolServiceProvider>();
		TSharedRef<FBlockedTask> Task = MakeShared<FBlockedTask>(Parameters, Provider);
		FTestTasksService Service{ Provider };
		bool bQueueFinished = false;

		explicit FFixture(bool bInHeadless, const FString& InBlockReason = FString())
		{
			Service.bHeadless = bInHeadless;
			Task->BlockReason = InBlockReason;
			Service.InitializeTasks({ Task });
			Service.OnTasksQueueFinished.AddLambda([this](bool) { bQueueFinished = true; });
			Task->SetQueued();
			Service.Tick(0.f);
		}

		~FFixture()
		{
			// LogFailure queues telemetry that captures the task; drain before destroying it.
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		}
	};
}

GROUP_TEST_CASE("TasksServiceTest", "SubmitTool::Logic::FTasksService::Tick::HeadlessFailsOperatorBlockedTask", "[SubmitTool][Logic][FTasksService]")
{
	FFixture Fixture(/*bInHeadless*/ true);
	CHECK_EQUALS(TEXT("A task with no block reason waits"), Fixture.Task->GetState(), EValidationStates::Queued);

	Fixture.Task->BlockReason = TEXT("Tag #preflight failed validation.");
	Fixture.Service.Tick(0.f);

	CHECK_EQUALS(TEXT("The blocked task fails"), Fixture.Task->GetState(), EValidationStates::Failed);
	CHECK_EQUALS(TEXT("Nothing is left running or queued"), Fixture.Service.GetIsAnyTaskRunningOrQueued(), false);
	CHECK_EQUALS(TEXT("The queue reports it finished"), Fixture.bQueueFinished, true);
	const TArray<FString> Messages = Fixture.Task->GetErrorMessages();
	CHECK_EQUALS(TEXT("One error for the required task"), Messages.Num(), 1);
	CHECK_EQUALS(TEXT("The message carries the reason"), Messages.Num() == 1 && Messages[0].Contains(TEXT("Tag #preflight failed validation.")), true);
}

GROUP_TEST_CASE("TasksServiceTest", "SubmitTool::Logic::FTasksService::Tick::HeadlessFailOnFirstTickFinishesQueue", "[SubmitTool][Logic][FTasksService]")
{
	FFixture Fixture(/*bInHeadless*/ true, TEXT("Tag #preflight failed validation."));

	CHECK_EQUALS(TEXT("The blocked task fails"), Fixture.Task->GetState(), EValidationStates::Failed);
	CHECK_EQUALS(TEXT("The queue reports it finished"), Fixture.bQueueFinished, true);
}

GROUP_TEST_CASE("TasksServiceTest", "SubmitTool::Logic::FTasksService::Tick::HeadlessHonoursWaitsForBeforeFailing", "[SubmitTool][Logic][FTasksService]")
{
	// Upstream work (e.g. the Tag validator) can still change what the blocked task is waiting on.
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogValidators, ELogVerbosity::Fatal);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogValidatorsResult, ELogVerbosity::Fatal);
	FSubmitToolParameters Parameters;
	TSharedRef<FSubmitToolServiceProvider> Provider = MakeShared<FSubmitToolServiceProvider>();
	TSharedRef<FBlockedTask> Upstream = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Upstream")));
	TSharedRef<FBlockedTask> Task = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("BlockedTask")), TEXT("(WaitsFor=(\"Upstream\"))"));
	Task->BlockReason = TEXT("Tag #preflight failed validation.");
	{
		FTestTasksService Service{ Provider };
		Service.bHeadless = true;
		Service.InitializeTasks({ Upstream, Task });
		Upstream->SetQueued();
		Task->SetQueued();
		Service.Tick(0.f);

		CHECK_EQUALS(TEXT("Not judged while upstream is queued"), Task->GetState(), EValidationStates::Queued);

		Upstream->CancelValidation();
		Service.Tick(0.f);

		CHECK_EQUALS(TEXT("Failed once upstream is done"), Task->GetState(), EValidationStates::Failed);
	}
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
}

GROUP_TEST_CASE("TasksServiceTest", "SubmitTool::Logic::FTasksService::Tick::GuiKeepsOperatorBlockedTaskQueued", "[SubmitTool][Logic][FTasksService]")
{
	FFixture Fixture(/*bInHeadless*/ false);
	Fixture.Task->BlockReason = TEXT("Tag #preflight failed validation.");
	Fixture.Service.Tick(0.f);

	CHECK_EQUALS(TEXT("An operator can still unblock it"), Fixture.Task->GetState(), EValidationStates::Queued);
}

GROUP_TEST_CASE("TasksServiceTest", "SubmitTool::Logic::FTasksService::Tick::HeadlessKeepsNotReadyTaskQueued", "[SubmitTool][Logic][FTasksService]")
{
	// e.g. waiting for a shelf: CanStartTask is false but no operator is needed.
	FFixture Fixture(/*bInHeadless*/ true);
	Fixture.Service.Tick(0.f);

	CHECK_EQUALS(TEXT("A not-ready task keeps waiting"), Fixture.Task->GetState(), EValidationStates::Queued);
	CHECK_EQUALS(TEXT("The queue is still open"), Fixture.bQueueFinished, false);
}

#endif
