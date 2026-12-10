// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Async/TaskGraphInterfaces.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Logging/SubmitToolLog.h"
#include "Logic/TasksService.h"
#include "Logic/Services/DialogService.h"
#include "Logic/Services/SubmitToolServiceProvider.h"
#include "Logic/Validators/ValidatorBase.h"
#include "Parameters/SubmitToolParameters.h"

namespace
{
	/// Never ready to start; reports BlockReason as its operator block and ActionRequest as its operator action.
	class FBlockedTask : public FValidatorBase
	{
	public:
		FBlockedTask(const FSubmitToolParameters& InParameters, TSharedRef<FSubmitToolServiceProvider> InProvider, const FName& InNameId = FName(TEXT("BlockedTask")), const FString& InDefinition = TEXT("()"))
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
		virtual FString GetOperatorActionRequest() const override { return ActionRequest; }
		virtual FString GetOperatorActionUrl() const override { return ActionUrl; }
		virtual bool IsRelevantToCL() const override { return bRelevant; }

		void Pass() { ValidationFinished(true); }
		void Publish(const FString& InUrl) { AddLink(TEXT("Review"), InUrl); }

		FString BlockReason;
		FString ActionRequest;
		FString ActionUrl;
		bool bRelevant = true;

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

		explicit FFixture(bool bInHeadless, const FString& InBlockReason = FString(), const FString& InActionRequest = FString())
		{
			Service.bHeadless = bInHeadless;
			Task->BlockReason = InBlockReason;
			Task->ActionRequest = InActionRequest;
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

GROUP_TEST_CASE("TasksServiceTest", "SubmitTool::Logic::FTasksService::Tick::HeadlessReportsOperatorAction", "[SubmitTool][Logic][FTasksService]")
{
	FFixture Fixture(/*bInHeadless*/ true);
	TSharedRef<FNullDialogService> Dialogs = MakeShared<FNullDialogService>(/*bInRequestInput*/ true);
	Fixture.Provider->RegisterService<IDialogService>(Dialogs);
	TArray<FInputRequest> Requests;
	Dialogs->OnInputRequested.AddLambda([&Requests](const FInputRequest& InRequest) { Requests.Add(InRequest); });

	Fixture.Task->ActionRequest = TEXT("No preflight has been started for this changelist.");
	Fixture.Task->ActionUrl = TEXT("https://horde.example/preflight?change=1");
	Fixture.Task->BlockReason = TEXT("Tag #preflight failed validation.");
	Fixture.Service.Tick(0.f);

	CHECK_EQUALS(TEXT("The waiting task fails"), Fixture.Task->GetState(), EValidationStates::Failed);
	CHECK_EQUALS(TEXT("The queue reports it finished"), Fixture.bQueueFinished, true);
	CHECK_EQUALS(TEXT("One request"), Requests.Num(), 1);
	if (Requests.Num() == 1)
	{
		CHECK_EQUALS(TEXT("An action"), Requests[0].Kind == EInputRequestKind::Action, true);
		CHECK_EQUALS(TEXT("Named after the task"), Requests[0].Id.Equals(TEXT("BlockedTask"), ESearchCase::CaseSensitive), true);
		CHECK_EQUALS(TEXT("Asks for the action"), Requests[0].Prompt.Equals(TEXT("No preflight has been started for this changelist."), ESearchCase::CaseSensitive), true);
		CHECK_EQUALS(TEXT("Carries the page to do it on"), Requests[0].Url.Equals(TEXT("https://horde.example/preflight?change=1"), ESearchCase::CaseSensitive), true);
	}
	const TArray<FString> Messages = Fixture.Task->GetErrorMessages();
	CHECK_EQUALS(TEXT("The failure carries the action, not the block reason"), Messages.Num() == 1 && Messages[0].Equals(FString::Printf(TEXT("[%s] Cannot start: No preflight has been started for this changelist."), *Fixture.Task->GetValidatorName()), ESearchCase::CaseSensitive), true);
}

GROUP_TEST_CASE("TasksServiceTest", "SubmitTool::Logic::FTasksService::Tick::HeadlessOperatorActionWithoutRequestInputOnlyFails", "[SubmitTool][Logic][FTasksService]")
{
	FFixture Fixture(/*bInHeadless*/ true);
	TSharedRef<FNullDialogService> Dialogs = MakeShared<FNullDialogService>(/*bInRequestInput*/ false);
	Fixture.Provider->RegisterService<IDialogService>(Dialogs);
	int32 RequestCount = 0;
	Dialogs->OnInputRequested.AddLambda([&RequestCount](const FInputRequest&) { ++RequestCount; });

	Fixture.Task->ActionRequest = TEXT("No preflight has been started for this changelist.");
	Fixture.Service.Tick(0.f);

	CHECK_EQUALS(TEXT("The waiting task fails"), Fixture.Task->GetState(), EValidationStates::Failed);
	const TArray<FString> Messages = Fixture.Task->GetErrorMessages();
	CHECK_EQUALS(TEXT("The failure carries the action"), Messages.Num() == 1 && Messages[0].Equals(FString::Printf(TEXT("[%s] Cannot start: No preflight has been started for this changelist."), *Fixture.Task->GetValidatorName()), ESearchCase::CaseSensitive), true);
	CHECK_EQUALS(TEXT("Nothing is reported"), RequestCount, 0);
}

GROUP_TEST_CASE("TasksServiceTest", "SubmitTool::Logic::FTasksService::Tick::GuiKeepsOperatorActionTaskQueued", "[SubmitTool][Logic][FTasksService]")
{
	FFixture Fixture(/*bInHeadless*/ false, FString(), TEXT("No preflight has been started for this changelist."));
	Fixture.Service.Tick(0.f);

	CHECK_EQUALS(TEXT("The operator can still start one"), Fixture.Task->GetState(), EValidationStates::Queued);
}

GROUP_TEST_CASE("TasksServiceTest", "SubmitTool::Logic::GetPreflightReadiness", "[SubmitTool][Logic][FTasksService]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogValidators, ELogVerbosity::Fatal);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogValidatorsResult, ELogVerbosity::Fatal);
	FSubmitToolParameters Parameters;
	TSharedRef<FSubmitToolServiceProvider> Provider = MakeShared<FSubmitToolServiceProvider>();
	TSharedRef<FBlockedTask> Code = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Code")));
	TSharedRef<FBlockedTask> Optional = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Optional")), TEXT("(IsRequired=false)"));
	TSharedRef<FBlockedTask> Tag = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Tag")), TEXT("(bBlocksPreflightStart=false)"));
	{
		FTestTasksService Service{ Provider };
		Service.InitializeTasks({ Code, Optional, Tag });
		Code->SetQueued();
		Tag->FailBlockedTask(TEXT("Tag #preflight failed validation."));

		CHECK_EQUALS(TEXT("Pending while a gating validator is queued"), GetPreflightReadiness(Service) == EPreflightReadiness::Pending, true);
		CHECK_EQUALS(TEXT("The queued validator can be excluded"), GetPreflightReadiness(Service, nullptr, FName(TEXT("Code"))) == EPreflightReadiness::Ready, true);

		Code->FailBlockedTask(TEXT("does not compile"));
		TArray<FString> Blocking;
		CHECK_EQUALS(TEXT("Blocked once a required gating validator failed"), GetPreflightReadiness(Service, &Blocking) == EPreflightReadiness::Blocked, true);
		CHECK_EQUALS(TEXT("Names only the failed required validator"), Blocking.Num() == 1 && Blocking[0].Equals(Code->GetValidatorName(), ESearchCase::CaseSensitive), true);

		Code->Pass();
		Optional->FailBlockedTask(TEXT("lint"));
		CHECK_EQUALS(TEXT("Ready: optional failures and non-gating validators do not count"), GetPreflightReadiness(Service) == EPreflightReadiness::Ready, true);

		Optional->SetQueued();
		CHECK_EQUALS(TEXT("Pending while an optional gating validator is queued"), GetPreflightReadiness(Service) == EPreflightReadiness::Pending, true);
	}
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
}

GROUP_TEST_CASE("TasksServiceTest", "SubmitTool::Logic::FTasksService::QueueSelected", "[SubmitTool][Logic][FTasksService]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FSubmitToolParameters Parameters;
	TSharedRef<FSubmitToolServiceProvider> Provider = MakeShared<FSubmitToolServiceProvider>();
	TSharedRef<FBlockedTask> Upstream = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Upstream")));
	TSharedRef<FBlockedTask> Selected = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Selected")), TEXT("(DependsOn=(\"Upstream\"))"));
	TSharedRef<FBlockedTask> Other = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Other")));
	TSharedRef<FBlockedTask> Irrelevant = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Irrelevant")));
	Irrelevant->bRelevant = false;
	{
		FTestTasksService Service{ Provider };
		Service.InitializeTasks({ Upstream, Selected, Other, Irrelevant });
		const TArray<FName> Ids = { FName(TEXT("Selected")), FName(TEXT("Irrelevant")), FName(TEXT("Missing")) };

		CHECK_EQUALS(TEXT("Names the unknown id"), Service.GetUnknownTaskIds(Ids) == TArray<FName>{ FName(TEXT("Missing")) }, true);
		CHECK_EQUALS(TEXT("Reports that something was queued"), Service.QueueSelected(Ids), true);
		CHECK_EQUALS(TEXT("Queues the selected task"), Selected->GetIsQueued(), true);
		CHECK_EQUALS(TEXT("Queues what the selected task depends on"), Upstream->GetIsQueued(), true);
		CHECK_EQUALS(TEXT("Leaves an unselected task alone"), Other->GetState() == EValidationStates::Not_Run, true);
		Service.QueueSingle(FName(TEXT("Other")), false);
		CHECK_EQUALS(TEXT("Queues nothing outside the selection later"), Other->GetIsQueued(), false);
		CHECK_EQUALS(TEXT("Marks a selected task that does not apply"), Irrelevant->GetState() == EValidationStates::Not_Applicable, true);
		CHECK_EQUALS(TEXT("Relevance of a task that applies"), Service.IsTaskRelevantToCL(FName(TEXT("Selected"))), true);
		CHECK_EQUALS(TEXT("Relevance of a task that does not apply"), Service.IsTaskRelevantToCL(FName(TEXT("Irrelevant"))), false);
		CHECK_EQUALS(TEXT("Relevance of an unknown id"), Service.IsTaskRelevantToCL(FName(TEXT("Missing"))), false);

		CHECK_EQUALS(TEXT("QueueAll queues the tasks outside the earlier selection"), Service.QueueAll() && Other->GetIsQueued(), true);
		Other->Pass();
		Service.QueueSingle(FName(TEXT("Other")), true);
		CHECK_EQUALS(TEXT("QueueAll lifts the selection for later queueing"), Other->GetIsQueued(), true);
	}
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
}

GROUP_TEST_CASE("TasksServiceTest", "SubmitTool::Logic::GetPreflightReadiness counts only the run", "[SubmitTool][Logic][FTasksService]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogValidators, ELogVerbosity::Fatal);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogValidatorsResult, ELogVerbosity::Fatal);
	FSubmitToolParameters Parameters;
	TSharedRef<FSubmitToolServiceProvider> Provider = MakeShared<FSubmitToolServiceProvider>();
	TSharedRef<FBlockedTask> Code = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Code")));
	TSharedRef<FBlockedTask> Selected = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Selected")));
	{
		FTestTasksService Service{ Provider };
		Service.InitializeTasks({ Code, Selected });
		Service.QueueSelected({ FName(TEXT("Selected")) });
		Selected->Pass();

		CHECK_EQUALS(TEXT("Code is outside the run"), Service.IsInRun(FName(TEXT("Code"))), false);
		CHECK_EQUALS(TEXT("Ready: a gating validator outside the selection does not count"), GetPreflightReadiness(Service) == EPreflightReadiness::Ready, true);

		Service.QueueAll();
		Code->FailBlockedTask(TEXT("does not compile"));
		TArray<FString> Blocking;
		CHECK_EQUALS(TEXT("Blocked once every validator is in the run again"), GetPreflightReadiness(Service, &Blocking) == EPreflightReadiness::Blocked, true);
		CHECK_EQUALS(TEXT("Names the failed validator"), Blocking.Num() == 1 && Blocking[0].Equals(Code->GetValidatorName(), ESearchCase::CaseSensitive), true);
	}
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
}

GROUP_TEST_CASE("TasksServiceTest", "SubmitTool::Logic::GetPreflightReadiness skips the tasks ordered after the excluded one", "[SubmitTool][Logic][FTasksService]")
{
	FSubmitToolParameters Parameters;
	TSharedRef<FSubmitToolServiceProvider> Provider = MakeShared<FSubmitToolServiceProvider>();
	TSharedRef<FBlockedTask> Preflight = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Preflight")), TEXT("(GroupIds=(\"Horde\"))"));
	TSharedRef<FBlockedTask> Waiter = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Waiter")), TEXT("(WaitsFor=(\"Preflight\"),bBlocksPreflightStart=true)"));
	TSharedRef<FBlockedTask> GroupWaiter = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("GroupWaiter")), TEXT("(WaitsFor=(\"Horde\"))"));
	TSharedRef<FBlockedTask> Dependant = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Dependant")), TEXT("(DependsOn=(\"Preflight\"))"));
	TSharedRef<FBlockedTask> Code = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Code")));
	{
		FTestTasksService Service{ Provider };
		Service.InitializeTasks({ Preflight, Waiter, GroupWaiter, Dependant, Code });
		Preflight->SetQueued();
		Waiter->SetQueued();
		GroupWaiter->SetQueued();
		Dependant->SetQueued();
		// A required task that has not passed blocks a preflight even when it has not run.
		Code->Pass();

		CHECK_EQUALS(TEXT("The waiting tasks gate a preflight for anyone else"), GetPreflightReadiness(Service) == EPreflightReadiness::Pending, true);
		CHECK_EQUALS(TEXT("Ready: tasks that wait for or depend on Preflight, by id or group, do not gate it"), GetPreflightReadiness(Service, nullptr, FName(TEXT("Preflight"))) == EPreflightReadiness::Ready, true);

		Code->SetQueued();
		CHECK_EQUALS(TEXT("Pending while an unrelated gating task is queued"), GetPreflightReadiness(Service, nullptr, FName(TEXT("Preflight"))) == EPreflightReadiness::Pending, true);
	}
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
}

GROUP_TEST_CASE("TasksServiceTest", "SubmitTool::Logic::FTasksService::QueueSelected cancels work queued outside the selection", "[SubmitTool][Logic][FTasksService]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FSubmitToolParameters Parameters;
	TSharedRef<FSubmitToolServiceProvider> Provider = MakeShared<FSubmitToolServiceProvider>();
	TSharedRef<FBlockedTask> Selected = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Selected")));
	TSharedRef<FBlockedTask> Early = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Early")));
	{
		FTestTasksService Service{ Provider };
		Service.InitializeTasks({ Selected, Early });
		Service.QueueSingle(FName(TEXT("Early")), false);
		CHECK_EQUALS(TEXT("Queued before any selection"), Early->GetIsQueued(), true);

		Service.QueueSelected({ FName(TEXT("Selected")) });

		CHECK_EQUALS(TEXT("The earlier work is cancelled"), Early->GetState() == EValidationStates::Not_Run, true);
		CHECK_EQUALS(TEXT("The selected task is queued"), Selected->GetIsQueued(), true);
	}
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
}

GROUP_TEST_CASE("TasksServiceTest", "SubmitTool::Logic::FTasksService::GetSelectionWithDependencies", "[SubmitTool][Logic][FTasksService]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FSubmitToolParameters Parameters;
	TSharedRef<FSubmitToolServiceProvider> Provider = MakeShared<FSubmitToolServiceProvider>();
	TSharedRef<FBlockedTask> Base = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Base")));
	TSharedRef<FBlockedTask> Member = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Member")), TEXT("(GroupIds=(\"UAT\"))"));
	TSharedRef<FBlockedTask> Outsider = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Outsider")), TEXT("(GroupIds=(\"UBT\"))"));
	TSharedRef<FBlockedTask> Waiter = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Waiter")), TEXT("(WaitsFor=(\"UAT\"))"));
	TSharedRef<FBlockedTask> Irrelevant = MakeShared<FBlockedTask>(Parameters, Provider, FName(TEXT("Irrelevant")), TEXT("(DependsOn=(\"Base\"),WaitsFor=(\"Member\"))"));
	Irrelevant->bRelevant = false;
	{
		FTestTasksService Service{ Provider };
		Service.InitializeTasks({ Base, Member, Outsider, Waiter, Irrelevant });

		const TSet<FName> GroupSelection = Service.GetSelectionWithDependencies({ FName(TEXT("Waiter")) });
		CHECK_EQUALS(TEXT("A WaitsFor group adds its tasks"), GroupSelection.Num() == 2 && GroupSelection.Contains(FName(TEXT("Waiter"))) && GroupSelection.Contains(FName(TEXT("Member"))), true);

		const TSet<FName> IrrelevantSelection = Service.GetSelectionWithDependencies({ FName(TEXT("Irrelevant")) });
		CHECK_EQUALS(TEXT("A task that does not apply adds nothing it depends on or waits for"), IrrelevantSelection.Num() == 1 && IrrelevantSelection.Contains(FName(TEXT("Irrelevant"))), true);

		Service.QueueSelected({ FName(TEXT("Irrelevant")) });
		CHECK_EQUALS(TEXT("The selected task does not apply"), Irrelevant->GetState() == EValidationStates::Not_Applicable, true);
		CHECK_EQUALS(TEXT("Its dependency is not queued"), Base->GetState() == EValidationStates::Not_Run, true);
		CHECK_EQUALS(TEXT("What it waits for is not queued"), Member->GetState() == EValidationStates::Not_Run, true);

		Service.QueueSelected({ FName(TEXT("Waiter")) });
		CHECK_EQUALS(TEXT("The group's task is queued with the waiter"), Member->GetIsQueued() && Waiter->GetIsQueued(), true);
		CHECK_EQUALS(TEXT("A task in another group is not"), Outsider->GetState() == EValidationStates::Not_Run, true);
	}
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
}

GROUP_TEST_CASE("TasksServiceTest", "SubmitTool::Logic::FValidatorBase::FailBlockedTask clears the previous run's links", "[SubmitTool][Logic][FTasksService]")
{
	FFixture Fixture(/*bInHeadless*/ true);
	Fixture.Task->Publish(TEXT("https://bughawk.example/review/1"));
	CHECK_EQUALS(TEXT("The link is published"), Fixture.Task->GetLinks().Num() == 1 && Fixture.Task->GetLinks()[0].Url.Equals(TEXT("https://bughawk.example/review/1"), ESearchCase::CaseSensitive), true);

	Fixture.Task->FailBlockedTask(TEXT("The changelist could not be shelved."));

	CHECK_EQUALS(TEXT("The blocked run carries no link"), Fixture.Task->GetLinks().IsEmpty(), true);
}

#endif
