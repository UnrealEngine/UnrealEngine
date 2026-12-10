// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Async/TaskGraphInterfaces.h"
#include "Logic/Validators/JiraQueryValidator.h"
#include "Logic/Services/Interfaces/ICredentialsService.h"
#include "Logic/Services/Interfaces/IDialogService.h"
#include "Logic/Services/Interfaces/ITasksService.h"
#include "Logic/Services/SubmitToolServiceProvider.h"
#include "Models/Tag.h"
#include "Parameters/SubmitToolParameters.h"

namespace
{
	/// Answers QueryJql with a canned response, synchronously unless bDeferred.
	class FFakeJqlQuerySource : public IJqlQuerySource
	{
	public:
		FJqlQueryResponse Response{ EJqlQueryResult::Success };
		bool bDeferred = false;
		int32 QueryCount = 0;
		TSharedPtr<FJqlQueryOperation> LastOp;
		FOnJiraCredentialsStateChanged CredentialsChanged;

		bool bCanRequestLogin = true;
		/// Every RequestLogin callback, oldest first, so tests can fire a stale one.
		TArray<FOnJiraLoginComplete> LoginCallbacks;

		virtual FOnJiraCredentialsStateChanged& OnJiraCredentialsStateChanged() override { return CredentialsChanged; }
		virtual bool CanRequestLogin() const override { return bCanRequestLogin; }
		virtual void RequestLogin(FOnJiraLoginComplete InOnComplete = nullptr) override
		{
			LoginCallbacks.Add(MoveTemp(InOnComplete));
		}
		void CompleteLogin(int32 InIndex, bool bInSuccess, const FString& InFailureReason = FString())
		{
			if (LoginCallbacks.IsValidIndex(InIndex) && LoginCallbacks[InIndex])
			{
				LoginCallbacks[InIndex](bInSuccess, InFailureReason);
			}
		}
		virtual TSharedPtr<FJqlQueryOperation> QueryJql(const FString&, int32, const TArray<FString>&, TFunction<void(const FJqlQueryResponse&)> InOnComplete) override
		{
			++QueryCount;
			LastOp = MakeShared<FJqlQueryOperation>();
			LastOp->OnComplete = MoveTemp(InOnComplete);
			if (!bDeferred)
			{
				LastOp->Complete(Response);
			}
			return LastOp;
		}
	};

	/// Only HasJiraCredentials is read by the validator.
	class FFakeCredentialsService : public ICredentialsService
	{
	public:
		bool bHasJiraCredentials = true;

		virtual bool HasJiraCredentials() const override { return bHasJiraCredentials; }
		virtual const FString& GetEncodedLoginString() const override { return Empty; }
		virtual FString GetUsername() const override { return FString(); }
		virtual bool IsOIDCTokenEnabled() override { return false; }
		virtual bool IsTokenReady() const override { return false; }
		virtual const FString& GetToken() const override { return Empty; }
		virtual UE::Tasks::TTask<void> QueueWorkForToken(TFunction<void(const FString&)>) override { return {}; }
		virtual void InvalidateCredentials() override { bHasJiraCredentials = false; }
		virtual void SetLogin(const FString&, const FString&) override {}
		virtual void SetJiraToken(FJiraToken&&) override {}
		virtual const TUniquePtr<FJiraToken>& GetJiraToken() const override { return Token; }

	private:
		FString Empty;
		TUniquePtr<FJiraToken> Token;
	};

	/// Holds ShowDialogAsync callbacks until Answer() is called, like a window the user has not clicked yet.
	class FFakeDialogService : public IDialogService
	{
	public:
		TArray<TFunction<void(EDialogFactoryResult)>> AsyncCallbacks;

		virtual EDialogFactoryResult ShowDialog(const FText&, const FText&, const TArray<FString>&, const TSharedPtr<SWidget>, TFunction<bool(size_t)>) override
		{
			return EDialogFactoryResult::ClosedWithX;
		}

		virtual TSharedPtr<SWindow> ShowDialogAsync(const FText&, const FText&, const TArray<FString>&, TFunction<void(EDialogFactoryResult)> InOnResult) override
		{
			AsyncCallbacks.Add(MoveTemp(InOnResult));
			return nullptr;
		}

		void Answer(EDialogFactoryResult InResult)
		{
			if (AsyncCallbacks.IsEmpty())
			{
				return;
			}
			if (TFunction<void(EDialogFactoryResult)> Callback = MoveTemp(AsyncCallbacks.Last()))
			{
				Callback(InResult);
			}
		}
	};

	const TCHAR* const DefaultDefinition = TEXT("(Jql=\"filter = 1\",IsRequired=false,TimeoutLimit=45,PopupMessageWhenFailed=\"Issues: $(JiraIssueUrls)\")");
	const TCHAR* const RequireLoginDefinition = TEXT("(Jql=\"filter = 1\",IsRequired=false,TimeoutLimit=45,PopupMessageWhenFailed=\"Issues: $(JiraIssueUrls)\",bRequireJiraLogin=true,JiraLoginTimeoutSeconds=180,JiraUnavailablePopupMessage=\"Jira unavailable\")");

	/// Records QueueSingle calls; everything else is inert.
	class FFakeTasksService : public ITasksService
	{
	public:
		TArray<TPair<FName, bool>> QueuedSingles;

		virtual void QueueSingle(const FName& InId, bool InbForceRun) override { QueuedSingles.Emplace(InId, InbForceRun); }

		virtual void InitializeTasks(const TArray<TSharedRef<FValidatorBase>>&) override {}
		virtual bool QueueAll() override { return false; }
		virtual bool IsInRun(const FName&) const override { return true; }
		virtual void QueueTypes(const FString&) override {}
		virtual void QueueByArea(const ETaskArea&) override {}
		virtual void InvalidateForChanges(ETaskArea) override {}
		virtual void CheckForLocalFileEdit() override {}
		virtual void CheckForTagSkips() override {}
		virtual void ToggleEnabled(const FName&) override {}
		virtual bool GetIsRunSuccessful(bool) const override { return false; }
		virtual bool GetIsAnyTaskRunning() const override { return false; }
		virtual bool GetIsAnyTaskRunningOrQueued() const override { return false; }
		virtual bool AreTasksPendingQueue() const override { return false; }
		virtual const TWeakPtr<const FValidatorBase> GetTask(const FName&) const override { return nullptr; }
		virtual const TArray<TWeakPtr<const FValidatorBase>>& GetTasks() const override { return Tasks; }
		virtual const TArray<TWeakPtr<const FValidatorBase>> GetTasksOfType(const FString&) const override { return {}; }
		virtual bool Tick(float) override { return true; }
		virtual void ResetStates() override {}
		virtual const TArray<FString> GetAddendums() const override { return {}; }
		virtual void StopTasks(const FName&, bool) override {}
		virtual void StopTasksByArea(const ETaskArea&) override {}
		virtual void RefreshTasksApplicability() override {}

	private:
		TArray<TWeakPtr<const FValidatorBase>> Tasks;
	};

	class FJiraQueryValidatorTestHelper : public FJiraQueryValidator
	{
	public:
		FJiraQueryValidatorTestHelper(const FSubmitToolParameters& InParameters, TSharedRef<FSubmitToolServiceProvider> InProvider, const FString& InDefinition)
			: FJiraQueryValidator(FName(TEXT("TestJiraQuery")), InParameters, InProvider, InDefinition)
		{
		}

		/// Mirrors what FValidatorBase::StartValidation does before calling Validate.
		void Run(const TArray<const FTag*>& InTags = {})
		{
			{
				FScopeLock Lock(&ErrorLogsMutex);
				ErrorListCache.Reset();
				WarningListCache.Reset();
			}
			State = EValidationStates::Running;
			RunTime = 0;
			Validate(TEXT(""), {}, InTags);
		}
		/// Mirrors FTasksService: a queued task starts once CanStartTask allows it. Returns whether it started.
		bool Pump()
		{
			if (State != EValidationStates::Queued || !CanStartTask())
			{
				return false;
			}
			Run();
			return true;
		}
		EValidationStates GetTestState() const { return State; }
		/// Simulates the IJqlQuerySource credentials broadcast the validator subscribes to in Activate.
		void NotifyCredentialsChanged(bool bInAvailable) { OnCredentialsChanged(bInAvailable); }
		/// What the refresh button's IsEnabled (minus app input state) and OnClicked do.
		bool TestCanRefresh() const { return CanRefresh(); }
		void ClickRefresh() const { RequestRefresh(); }
		void SetTestState(EValidationStates InState) { State = InState; }
		void SetDisabled(bool bInDisabled) { const_cast<FValidatorDefinition*>(Definition.Get())->bIsDisabled = bInDisabled; }

		/// Clock read by the login timeout.
		double Now = 0.0;
		bool bHeadless = false;

	private:
		virtual bool IsHeadless() const override { return bHeadless; }
		virtual bool IsTestMode() const override { return false; }
		virtual double GetCurrentTimeSeconds() const override { return Now; }
	};

	struct FFixture
	{
		// Owned here so it outlives the validator, which keeps a reference to it.
		FSubmitToolParameters Parameters;
		TSharedRef<FSubmitToolServiceProvider> Provider = MakeShared<FSubmitToolServiceProvider>();
		TSharedRef<FFakeJqlQuerySource> Source = MakeShared<FFakeJqlQuerySource>();
		TSharedRef<FFakeDialogService> Dialogs = MakeShared<FFakeDialogService>();
		TSharedRef<FFakeCredentialsService> Credentials = MakeShared<FFakeCredentialsService>();
		TSharedPtr<FJiraQueryValidatorTestHelper> Validator;

		explicit FFixture(const FString& InDefinition = DefaultDefinition, bool bInWithDialogs = true)
		{
			Provider->RegisterService<IJqlQuerySource>(Source);
			Provider->RegisterService<ICredentialsService>(Credentials);
			if (bInWithDialogs)
			{
				Provider->RegisterService<IDialogService>(Dialogs);
			}
			Validator = MakeShared<FJiraQueryValidatorTestHelper>(Parameters, Provider, InDefinition);
		}

		~FFixture()
		{
			// LogFailure queues telemetry that captures the validator; drain before destroying it.
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		}
	};

	FJiraIssue MakeIssue(const FString& InKey)
	{
		FJiraIssue Issue;
		Issue.Key = InKey;
		Issue.Summary = TEXT("Skipped merge");
		Issue.Status = TEXT("Open");
		Issue.Link = TEXT("https://jira.example.com/browse/") + InKey;
		return Issue;
	}

	/// A #jira tag as it appears in the CL description (enabled, i.e. present at StartPos 0) carrying the given values.
	struct FJiraTagFixture
	{
		FTagDefinition Definition;
		TUniquePtr<FTag> Tag;

		FJiraTagFixture(const TArray<FString>& InValues, const FString& InTagId = TEXT("#jira"))
		{
			Definition.TagId = InTagId;
			Definition.ValueDelimiter = TEXT(", ");
			Definition.MinValues = 1;
			Definition.MaxValues = 255;
			Tag = MakeUnique<FTag>(Definition, /*start=*/0);
			Tag->SetValues(InValues);
		}

		TArray<const FTag*> AsTags() const { return { Tag.Get() }; }
	};
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::IssuesFound", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")), MakeIssue(TEXT("PROJ-2")) };
	Fixture.Validator->Run();

	CHECK_EQUALS(TEXT("Matching issues fail the validator"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
	CHECK_EQUALS(TEXT("Optional validator reports warnings, not errors"), Fixture.Validator->GetErrorMessages().Num(), 0);
	CHECK_EQUALS(TEXT("One summary line plus one line per issue"), Fixture.Validator->GetWarningMessages().Num(), 3);
	CHECK_EQUALS(TEXT("Issue line uses the IssueMessage template"), Fixture.Validator->GetWarningMessages()[1].Contains(TEXT("PROJ-1 - Skipped merge (Open) https://jira.example.com/browse/PROJ-1")), true);
	CHECK_EQUALS(TEXT("Popup is shown"), Fixture.Validator->GetShowPopupWhenFailed(), true);
	CHECK_EQUALS(TEXT("Summary uses IssuesFoundMessage as is"), Fixture.Validator->GetWarningMessages()[0].Contains(TEXT("Outstanding Jira issues found.")), true);
	CHECK_EQUALS(TEXT("Popup renders hyperlinks"), Fixture.Validator->GetPopupMessageWhenFailedText(),
		FString(TEXT("Issues: <a id=\"browser\" style=\"Hyperlink\" href=\"https://jira.example.com/browse/PROJ-1\">PROJ-1</> - <a id=\"browser\" style=\"Hyperlink\" href=\"https://jira.example.com/browse/PROJ-2\">PROJ-2</>")));
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::TruncatedResponse", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")) };
	Fixture.Source->Response.bTruncated = true;
	Fixture.Validator->Run();

	CHECK_EQUALS(TEXT("Truncation is explained"), Fixture.Validator->GetWarningMessages()[0].Contains(TEXT("beyond the first page")), true);
	CHECK_EQUALS(TEXT("Summary and the returned issue follow"), Fixture.Validator->GetWarningMessages().Num(), 3);
	CHECK_EQUALS(TEXT("Popup flags the unseen issues"), Fixture.Validator->GetPopupMessageWhenFailedText(),
		FString(TEXT("Issues: <a id=\"browser\" style=\"Hyperlink\" href=\"https://jira.example.com/browse/PROJ-1\">PROJ-1</> - and more not returned by Jira")));
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::TruncatedPageNeverPasses", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	FJiraTagFixture JiraTag({ TEXT("PROJ-1") });
	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")) };
	Fixture.Source->Response.bTruncated = true;
	Fixture.Validator->Run(JiraTag.AsTags());

	CHECK_EQUALS(TEXT("Every returned issue is addressed, but unseen ones may not be"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
	CHECK_EQUALS(TEXT("Truncation note plus summary; the addressed issue is not listed"), Fixture.Validator->GetWarningMessages().Num(), 2);
	CHECK_EQUALS(TEXT("Popup still shows so the user is told"), Fixture.Validator->GetShowPopupWhenFailed(), true);
	CHECK_EQUALS(TEXT("Popup carries only the truncation note"), Fixture.Validator->GetPopupMessageWhenFailedText(), FString(TEXT("Issues: and more not returned by Jira")));
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::NoIssues", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Validator->Run();

	CHECK_EQUALS(TEXT("Empty result passes"), Fixture.Validator->GetTestState(), EValidationStates::Valid);
	CHECK_EQUALS(TEXT("No warnings"), Fixture.Validator->GetWarningMessages().Num(), 0);
	CHECK_EQUALS(TEXT("No popup"), Fixture.Validator->GetShowPopupWhenFailed(), false);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::IssueInJiraTagDoesNotFail", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	FJiraTagFixture JiraTag({ TEXT("proj-1") });
	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")) };
	Fixture.Validator->Run(JiraTag.AsTags());

	CHECK_EQUALS(TEXT("The only issue is the one this CL resolves (case-insensitive), so the validator passes"), Fixture.Validator->GetTestState(), EValidationStates::Valid);
	CHECK_EQUALS(TEXT("No warnings for addressed issues"), Fixture.Validator->GetWarningMessages().Num(), 0);
	CHECK_EQUALS(TEXT("No popup"), Fixture.Validator->GetShowPopupWhenFailed(), false);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::OnlyOutstandingIssuesFail", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	FJiraTagFixture JiraTag({ TEXT("PROJ-1") });
	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")), MakeIssue(TEXT("PROJ-2")) };
	Fixture.Validator->Run(JiraTag.AsTags());

	CHECK_EQUALS(TEXT("An unreferenced issue still fails"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
	CHECK_EQUALS(TEXT("Summary plus the single outstanding issue"), Fixture.Validator->GetWarningMessages().Num(), 2);
	CHECK_EQUALS(TEXT("Addressed issue is not listed as outstanding"), Fixture.Validator->GetWarningMessages()[1].Contains(TEXT("PROJ-2")), true);
	CHECK_EQUALS(TEXT("Popup lists only the outstanding issue"), Fixture.Validator->GetPopupMessageWhenFailedText(),
		FString(TEXT("Issues: <a id=\"browser\" style=\"Hyperlink\" href=\"https://jira.example.com/browse/PROJ-2\">PROJ-2</>")));
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RerunUsesCachedResponse", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	FJiraTagFixture JiraTag({ TEXT("OTHER-9") });
	FJiraTagFixture ReviewTag({ TEXT("alice") }, TEXT("#rb"));
	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")) };
	Fixture.Validator->Run({ ReviewTag.Tag.Get(), JiraTag.Tag.Get() });
	CHECK_EQUALS(TEXT("Unrelated tag value fails"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
	CHECK_EQUALS(TEXT("First run queries Jira"), Fixture.Source->QueryCount, 1);

	// Description edit requeues the Changelist-area validator with the tag now referencing the issue.
	Fixture.Validator->CancelValidation();
	JiraTag.Tag->SetValues(TArray<FString>{ TEXT("PROJ-1") });
	Fixture.Validator->Run(JiraTag.AsTags());
	CHECK_EQUALS(TEXT("Referencing the issue passes on the cached response"), Fixture.Validator->GetTestState(), EValidationStates::Valid);
	CHECK_EQUALS(TEXT("No warnings once addressed"), Fixture.Validator->GetWarningMessages().Num(), 0);
	CHECK_EQUALS(TEXT("No popup once addressed"), Fixture.Validator->GetShowPopupWhenFailed(), false);
	CHECK_EQUALS(TEXT("Jira was not queried again"), Fixture.Source->QueryCount, 1);

	Fixture.Validator->CancelValidation();
	JiraTag.Tag->SetValues(TArray<FString>{ TEXT("none") });
	Fixture.Validator->Run(JiraTag.AsTags());
	CHECK_EQUALS(TEXT("Removing the reference fails again"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
	CHECK_EQUALS(TEXT("Warnings are rebuilt for the outstanding issue"), Fixture.Validator->GetWarningMessages().Num(), 2);
	CHECK_EQUALS(TEXT("Popup returns"), Fixture.Validator->GetShowPopupWhenFailed(), true);
	CHECK_EQUALS(TEXT("Still a single query for the session"), Fixture.Source->QueryCount, 1);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::ForcedRunQueriesAgain", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")) };
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("First run queries Jira"), Fixture.Source->QueryCount, 1);

	Fixture.Validator->SetQueued(/*bForceRun=*/false);
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("A normal requeue reuses the cache"), Fixture.Source->QueryCount, 1);

	Fixture.Source->Response.Issues.Reset();
	Fixture.Validator->SetQueued(/*bForceRun=*/true);
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("A forced run drops the cache and queries again"), Fixture.Source->QueryCount, 2);
	CHECK_EQUALS(TEXT("The fresh response is used"), Fixture.Validator->GetTestState(), EValidationStates::Valid);

	Fixture.Validator->SetQueued(/*bForceRun=*/false);
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("The force flag is consumed by one run"), Fixture.Source->QueryCount, 2);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RefreshButtonQueuesForcedRun", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	TSharedRef<FFakeTasksService> Tasks = MakeShared<FFakeTasksService>();
	Fixture.Provider->RegisterService<ITasksService>(Tasks, TEXT("ValidationService"));
	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")) };
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("Cached failure from the first query"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
	CHECK_EQUALS(TEXT("Refresh is available once the run finished"), Fixture.Validator->TestCanRefresh(), true);

	Fixture.Validator->ClickRefresh();
	REQUIRE(Tasks->QueuedSingles.Num() == 1);
	CHECK_EQUALS(TEXT("Refresh queues this validator"), Tasks->QueuedSingles[0].Key, FName(TEXT("TestJiraQuery")));
	CHECK_EQUALS(TEXT("As a forced run"), Tasks->QueuedSingles[0].Value, true);

	// What FTasksService::QueueForExecution does with that request.
	Fixture.Source->Response.Issues.Reset();
	Fixture.Validator->SetQueued(Tasks->QueuedSingles[0].Value);
	CHECK_EQUALS(TEXT("No second refresh while queued"), Fixture.Validator->TestCanRefresh(), false);
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("The forced run queries Jira again"), Fixture.Source->QueryCount, 2);
	CHECK_EQUALS(TEXT("The issue resolved in Jira no longer fails"), Fixture.Validator->GetTestState(), EValidationStates::Valid);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RefreshUnavailableWhileRunningOrDisabled", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Source->bDeferred = true;
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("Not while the query is in flight"), Fixture.Validator->TestCanRefresh(), false);

	Fixture.Validator->SetTestState(EValidationStates::Not_Applicable);
	CHECK_EQUALS(TEXT("Not when the validator does not apply"), Fixture.Validator->TestCanRefresh(), false);

	Fixture.Validator->SetTestState(EValidationStates::Failed);
	Fixture.Validator->SetDisabled(true);
	CHECK_EQUALS(TEXT("Not when disabled"), Fixture.Validator->TestCanRefresh(), false);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::CancelledRunKeepsQueryInFlight", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	FJiraTagFixture JiraTag({ TEXT("PROJ-1") });
	Fixture.Source->bDeferred = true;
	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")), MakeIssue(TEXT("PROJ-2")) };
	Fixture.Validator->Run(JiraTag.AsTags());
	CHECK_EQUALS(TEXT("Waits for the deferred response"), Fixture.Validator->GetTestState(), EValidationStates::Running);

	// Description commit: StopTasksByArea cancels the run, then QueueByArea requeues it.
	Fixture.Validator->CancelValidation();
	CHECK_EQUALS(TEXT("Run is cancelled"), Fixture.Validator->GetTestState(), EValidationStates::Not_Run);
	CHECK_EQUALS(TEXT("The HTTP request is not cancelled with it"), Fixture.Source->LastOp->IsCancelled(), false);

	Fixture.Validator->Run(JiraTag.AsTags());
	CHECK_EQUALS(TEXT("The requeued run attaches to the pending query"), Fixture.Source->QueryCount, 1);
	CHECK_EQUALS(TEXT("Still waiting"), Fixture.Validator->GetTestState(), EValidationStates::Running);

	Fixture.Source->LastOp->Complete(Fixture.Source->Response);
	CHECK_EQUALS(TEXT("Completion finishes the attached run against the current tag"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
	CHECK_EQUALS(TEXT("Only the unreferenced issue is outstanding"), Fixture.Validator->GetWarningMessages()[1].Contains(TEXT("PROJ-2")), true);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::LateResponseIsCachedForNextRun", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Source->bDeferred = true;
	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")) };
	Fixture.Validator->Run();
	Fixture.Validator->CancelValidation();

	Fixture.Source->LastOp->Complete(Fixture.Source->Response);
	CHECK_EQUALS(TEXT("A response arriving while not running does not finish anything"), Fixture.Validator->GetTestState(), EValidationStates::Not_Run);

	Fixture.Source->bDeferred = false;
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("The next run uses the late response without querying"), Fixture.Source->QueryCount, 1);
	CHECK_EQUALS(TEXT("And evaluates it"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::ActivateWarmsTheCache", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	FJiraTagFixture JiraTag({ TEXT("PROJ-1") });
	Fixture.Source->bDeferred = true;
	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")) };

	CHECK_EQUALS(TEXT("Activation succeeds with a query source and Jql"), Fixture.Validator->Activate(), true);
	CHECK_EQUALS(TEXT("Activation starts the session query"), Fixture.Source->QueryCount, 1);
	CHECK_EQUALS(TEXT("Nothing is finished while not running"), Fixture.Validator->GetTestState(), EValidationStates::Not_Run);

	Fixture.Source->LastOp->Complete(Fixture.Source->Response);
	CHECK_EQUALS(TEXT("A response before any run only fills the cache"), Fixture.Validator->GetTestState(), EValidationStates::Not_Run);

	Fixture.Validator->Run(JiraTag.AsTags());
	CHECK_EQUALS(TEXT("The first run evaluates the warmed cache without querying"), Fixture.Source->QueryCount, 1);
	CHECK_EQUALS(TEXT("Referenced issue passes"), Fixture.Validator->GetTestState(), EValidationStates::Valid);

	CHECK_EQUALS(TEXT("Re-activation does not query again"), Fixture.Validator->Activate(), true);
	CHECK_EQUALS(TEXT("Still one query"), Fixture.Source->QueryCount, 1);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::ActivateThenRunAttachesToPendingQuery", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Source->bDeferred = true;
	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")) };
	Fixture.Validator->Activate();

	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("The run waits on the startup query instead of issuing another"), Fixture.Source->QueryCount, 1);
	CHECK_EQUALS(TEXT("Running until it completes"), Fixture.Validator->GetTestState(), EValidationStates::Running);

	Fixture.Source->LastOp->Complete(Fixture.Source->Response);
	CHECK_EQUALS(TEXT("Completion finishes the attached run"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::ActivateWhileRunningDoesNotPrefetch", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	// FValidatorBase::StartValidation re-activates an invalid setup after entering Running and before calling Validate.
	FFixture Fixture;
	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")) };
	Fixture.Validator->SetTestState(EValidationStates::Running);
	CHECK_EQUALS(TEXT("Activation still succeeds"), Fixture.Validator->Activate(), true);
	CHECK_EQUALS(TEXT("No query before Validate has bound the tags"), Fixture.Source->QueryCount, 0);
	CHECK_EQUALS(TEXT("Nothing finished early"), Fixture.Validator->GetTestState(), EValidationStates::Running);

	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("Validate issues the single query"), Fixture.Source->QueryCount, 1);
	CHECK_EQUALS(TEXT("And finishes once"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::CredentialsChangeWhileDisabledDropsCache", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("Account A has nothing outstanding"), Fixture.Validator->GetTestState(), EValidationStates::Valid);
	CHECK_EQUALS(TEXT("First run queries Jira"), Fixture.Source->QueryCount, 1);

	Fixture.Validator->SetDisabled(true);
	Fixture.Validator->NotifyCredentialsChanged(false);
	Fixture.Validator->NotifyCredentialsChanged(true);
	Fixture.Validator->SetDisabled(false);

	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")) };
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("Account B's query runs even though the change happened while disabled"), Fixture.Source->QueryCount, 2);
	CHECK_EQUALS(TEXT("Account B's outstanding issue is reported"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::CredentialsChangeDropsCache", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")) };
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("First run queries Jira"), Fixture.Source->QueryCount, 1);

	// No TasksService in the fixture, so the forced requeue is not observable here; only the cache drop is.
	Fixture.Validator->NotifyCredentialsChanged(true);
	Fixture.Source->Response.Issues.Reset();
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("Another account means another query"), Fixture.Source->QueryCount, 2);
	CHECK_EQUALS(TEXT("The new account's result is used"), Fixture.Validator->GetTestState(), EValidationStates::Valid);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::NoCredentialsSkips", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Source->Response.Result = EJqlQueryResult::NoCredentials;
	Fixture.Validator->Run();

	CHECK_EQUALS(TEXT("Jira not connected skips the check"), Fixture.Validator->GetTestState(), EValidationStates::Skipped);
	CHECK_EQUALS(TEXT("Skipping for missing credentials is silent"), Fixture.Validator->GetWarningMessages().Num(), 0);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::QueryErrorSkipsWithWarning", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Source->Response = FJqlQueryResponse::MakeError(TEXT("HTTP 500"));
	Fixture.Validator->Run();

	CHECK_EQUALS(TEXT("Query errors skip rather than fail"), Fixture.Validator->GetTestState(), EValidationStates::Skipped);
	CHECK_EQUALS(TEXT("One warning explaining why"), Fixture.Validator->GetWarningMessages().Num(), 1);
	CHECK_EQUALS(TEXT("Warning carries the error"), Fixture.Validator->GetWarningMessages()[0].Contains(TEXT("HTTP 500")), true);
	CHECK_EQUALS(TEXT("Errors never trigger the popup"), Fixture.Validator->GetShowPopupWhenFailed(), false);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::TimeoutSkips", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Source->bDeferred = true;
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("Waits for the deferred response"), Fixture.Validator->GetTestState(), EValidationStates::Running);

	Fixture.Validator->Tick(46.0f);
	CHECK_EQUALS(TEXT("Timeout resolves to Skipped, not the popup-eligible Timeout state"), Fixture.Validator->GetTestState(), EValidationStates::Skipped);
	CHECK_EQUALS(TEXT("In-flight operation is cancelled"), Fixture.Source->LastOp->IsCancelled(), true);

	Fixture.Source->LastOp->Complete(Fixture.Source->Response);
	CHECK_EQUALS(TEXT("A late response is ignored"), Fixture.Validator->GetTestState(), EValidationStates::Skipped);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::FailedRefreshFallsBackToCache", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")) };
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("First query fails on the outstanding issue"), Fixture.Validator->GetTestState(), EValidationStates::Failed);

	Fixture.Source->Response = FJqlQueryResponse::MakeError(TEXT("HTTP 500"));
	Fixture.Validator->SetQueued(/*bForceRun=*/true);
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("The refresh queries Jira"), Fixture.Source->QueryCount, 2);
	CHECK_EQUALS(TEXT("An error evaluates the previous result instead of skipping"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
	CHECK_EQUALS(TEXT("The previous issue is still reported"), Fixture.Validator->GetPopupMessageWhenFailedText().Contains(TEXT("PROJ-1")), true);

	Fixture.Validator->SetQueued(/*bForceRun=*/false);
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("Later runs use the cache again"), Fixture.Source->QueryCount, 2);
	CHECK_EQUALS(TEXT("And still evaluate it"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::TimedOutRefreshFallsBackToCache", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("First query passes"), Fixture.Validator->GetTestState(), EValidationStates::Valid);

	Fixture.Source->bDeferred = true;
	Fixture.Validator->SetQueued(/*bForceRun=*/true);
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("The refresh waits on Jira rather than the cache"), Fixture.Validator->GetTestState(), EValidationStates::Running);

	Fixture.Validator->Tick(46.0f);
	CHECK_EQUALS(TEXT("A timeout evaluates the previous result instead of skipping"), Fixture.Validator->GetTestState(), EValidationStates::Valid);
	CHECK_EQUALS(TEXT("The refresh request is cancelled"), Fixture.Source->LastOp->IsCancelled(), true);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RefreshCancelledMidQueryStillBypassesCache", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")) };
	Fixture.Validator->Run();

	// Refresh, then a description edit cancels and requeues the run while the refresh query is pending.
	Fixture.Source->bDeferred = true;
	Fixture.Validator->SetQueued(/*bForceRun=*/true);
	Fixture.Validator->Run();
	Fixture.Validator->CancelValidation();
	Fixture.Validator->SetQueued(/*bForceRun=*/false);
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("The requeued run waits on the refresh query instead of the stale cache"), Fixture.Validator->GetTestState(), EValidationStates::Running);
	CHECK_EQUALS(TEXT("Without issuing another request"), Fixture.Source->QueryCount, 2);

	Fixture.Source->Response.Issues.Reset();
	Fixture.Source->LastOp->Complete(Fixture.Source->Response);
	CHECK_EQUALS(TEXT("The fresh response is evaluated"), Fixture.Validator->GetTestState(), EValidationStates::Valid);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginWaitsQueued", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();

	CHECK_EQUALS(TEXT("Does not start without credentials"), Fixture.Validator->Pump(), false);
	CHECK_EQUALS(TEXT("Prompt shown"), Fixture.Dialogs->AsyncCallbacks.Num(), 1);
	CHECK_EQUALS(TEXT("Stays queued"), Fixture.Validator->GetTestState(), EValidationStates::Queued);
	CHECK_EQUALS(TEXT("Queued reason"), Fixture.Validator->GetStatusText().Contains(TEXT("Waiting for Jira login")), true);
	CHECK_EQUALS(TEXT("No query while waiting"), Fixture.Source->QueryCount, 0);

	CHECK_EQUALS(TEXT("Still waiting on the next tick"), Fixture.Validator->Pump(), false);
	CHECK_EQUALS(TEXT("Prompt shown only once"), Fixture.Dialogs->AsyncCallbacks.Num(), 1);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginWithCredentialsStartsDirectly", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Validator->SetQueued();

	CHECK_EQUALS(TEXT("Starts when Jira is connected"), Fixture.Validator->Pump(), true);
	CHECK_EQUALS(TEXT("No prompt"), Fixture.Dialogs->AsyncCallbacks.Num(), 0);
	CHECK_EQUALS(TEXT("Query result is used"), Fixture.Validator->GetTestState(), EValidationStates::Valid);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginOffDoesNotWait", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Source->Response.Result = EJqlQueryResult::NoCredentials;
	Fixture.Validator->SetQueued();

	CHECK_EQUALS(TEXT("Without bRequireJiraLogin it starts"), Fixture.Validator->Pump(), true);
	CHECK_EQUALS(TEXT("And skips"), Fixture.Validator->GetTestState(), EValidationStates::Skipped);
	CHECK_EQUALS(TEXT("No prompt"), Fixture.Dialogs->AsyncCallbacks.Num(), 0);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginDeclinedFails", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();

	Fixture.Dialogs->Answer(EDialogFactoryResult::SecondButton);
	CHECK_EQUALS(TEXT("Declining lets the run start"), Fixture.Validator->Pump(), true);
	CHECK_EQUALS(TEXT("Declining fails the check"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
	CHECK_EQUALS(TEXT("Without querying"), Fixture.Source->QueryCount, 0);
	CHECK_EQUALS(TEXT("No login started"), Fixture.Source->LoginCallbacks.Num(), 0);
	CHECK_EQUALS(TEXT("Jira-unavailable popup is shown"), Fixture.Validator->GetShowPopupWhenFailed(), true);
	CHECK_EQUALS(TEXT("Popup uses JiraUnavailablePopupMessage"), Fixture.Validator->GetPopupMessageWhenFailedText(), FString(TEXT("Jira unavailable")));
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginDeclineIsNotRemembered", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();
	Fixture.Dialogs->Answer(EDialogFactoryResult::SecondButton);
	Fixture.Validator->Pump();

	Fixture.Validator->SetQueued();
	CHECK_EQUALS(TEXT("The next run waits again"), Fixture.Validator->Pump(), false);
	CHECK_EQUALS(TEXT("And prompts again"), Fixture.Dialogs->AsyncCallbacks.Num(), 2);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginDeclineThenRequeuePromptsAgain", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();
	Fixture.Dialogs->Answer(EDialogFactoryResult::SecondButton);

	// Reset by a description edit and queued again before the declined run started.
	Fixture.Validator->SetTestState(EValidationStates::Not_Run);
	Fixture.Validator->SetQueued();
	CHECK_EQUALS(TEXT("The new run does not inherit the decline"), Fixture.Validator->Pump(), false);
	CHECK_EQUALS(TEXT("It asks again"), Fixture.Dialogs->AsyncCallbacks.Num(), 2);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginClosedPromptFails", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();
	Fixture.Dialogs->Answer(EDialogFactoryResult::ClosedWithX);
	Fixture.Validator->Pump();

	CHECK_EQUALS(TEXT("Closing the prompt counts as declining"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginSucceededRunsQuery", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();
	Fixture.Dialogs->Answer(EDialogFactoryResult::FirstButton);
	CHECK_EQUALS(TEXT("Accepting starts the login"), Fixture.Source->LoginCallbacks.Num(), 1);
	CHECK_EQUALS(TEXT("Waits queued for the browser login"), Fixture.Validator->Pump(), false);
	CHECK_EQUALS(TEXT("Still reports the wait"), Fixture.Validator->GetStatusText().Contains(TEXT("Waiting for Jira login")), true);

	// FJiraService saves the token and broadcasts, then completes the login callback.
	Fixture.Credentials->bHasJiraCredentials = true;
	Fixture.Validator->NotifyCredentialsChanged(true);
	Fixture.Source->CompleteLogin(0, true);
	CHECK_EQUALS(TEXT("Starts once logged in"), Fixture.Validator->Pump(), true);
	CHECK_EQUALS(TEXT("Queries once"), Fixture.Source->QueryCount, 1);
	CHECK_EQUALS(TEXT("Result of the query after login"), Fixture.Validator->GetTestState(), EValidationStates::Valid);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginLoggedInElsewhereWhilePromptOpen", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();

	Fixture.Credentials->bHasJiraCredentials = true;
	Fixture.Validator->NotifyCredentialsChanged(true);
	CHECK_EQUALS(TEXT("Logging in from the Jira tag lets it start"), Fixture.Validator->Pump(), true);
	CHECK_EQUALS(TEXT("Query result is used"), Fixture.Validator->GetTestState(), EValidationStates::Valid);

	Fixture.Dialogs->Answer(EDialogFactoryResult::FirstButton);
	CHECK_EQUALS(TEXT("The closed prompt's late answer starts no login"), Fixture.Source->LoginCallbacks.Num(), 0);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginAcceptedAfterCancelStillLogsIn", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();
	Fixture.Validator->SetTestState(EValidationStates::Not_Run);

	Fixture.Dialogs->Answer(EDialogFactoryResult::FirstButton);
	CHECK_EQUALS(TEXT("Accepting after the validator was cancelled still starts the login"), Fixture.Source->LoginCallbacks.Num(), 1);
	CHECK_EQUALS(TEXT("Without changing the cancelled state"), Fixture.Validator->GetTestState(), EValidationStates::Not_Run);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginCredentialsLostMidRunWaitsAgain", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Source->bDeferred = true;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();

	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Source->LastOp->Complete({ EJqlQueryResult::NoCredentials });
	CHECK_EQUALS(TEXT("Goes back to queued instead of skipping"), Fixture.Validator->GetTestState(), EValidationStates::Queued);
	CHECK_EQUALS(TEXT("And waits for a login"), Fixture.Validator->Pump(), false);
	CHECK_EQUALS(TEXT("Prompt shown"), Fixture.Dialogs->AsyncCallbacks.Num(), 1);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginDisconnectWhileRunningWaitsAgain", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Source->bDeferred = true;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();

	// E.g. the issues fetch failed its token refresh and dropped the credentials.
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->NotifyCredentialsChanged(false);
	CHECK_EQUALS(TEXT("Goes back to queued instead of skipping"), Fixture.Validator->GetTestState(), EValidationStates::Queued);
	CHECK_EQUALS(TEXT("The query is cancelled"), Fixture.Source->LastOp->IsCancelled(), true);
	CHECK_EQUALS(TEXT("And waits for a login"), Fixture.Validator->Pump(), false);
	CHECK_EQUALS(TEXT("Prompt shown"), Fixture.Dialogs->AsyncCallbacks.Num(), 1);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginCachedResultNeedsNoLogin", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("First run queries"), Fixture.Source->QueryCount, 1);

	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	CHECK_EQUALS(TEXT("A cached result starts without a login"), Fixture.Validator->Pump(), true);
	CHECK_EQUALS(TEXT("No prompt"), Fixture.Dialogs->AsyncCallbacks.Num(), 0);
	CHECK_EQUALS(TEXT("Evaluates the cache"), Fixture.Validator->GetTestState(), EValidationStates::Valid);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginRefreshWithoutCredentialsPrompts", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Validator->Run();
	CHECK_EQUALS(TEXT("First run queries"), Fixture.Source->QueryCount, 1);

	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Source->Response.Result = EJqlQueryResult::NoCredentials;
	Fixture.Validator->SetQueued(/*bForceRun=*/true);
	CHECK_EQUALS(TEXT("The refresh starts on the cache"), Fixture.Validator->Pump(), true);
	CHECK_EQUALS(TEXT("And queries Jira"), Fixture.Source->QueryCount, 2);
	CHECK_EQUALS(TEXT("Not connected requeues to wait for a login instead of skipping"), Fixture.Validator->GetTestState(), EValidationStates::Queued);

	CHECK_EQUALS(TEXT("Still waiting"), Fixture.Validator->Pump(), false);
	CHECK_EQUALS(TEXT("Login is prompted"), Fixture.Dialogs->AsyncCallbacks.Num(), 1);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginFailedFails", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();
	Fixture.Dialogs->Answer(EDialogFactoryResult::FirstButton);
	Fixture.Source->CompleteLogin(0, false, TEXT("could not listen on 127.0.0.1:8451"));
	Fixture.Validator->Pump();

	CHECK_EQUALS(TEXT("A failed login fails the check"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
	CHECK_EQUALS(TEXT("The failure says why"), FString::Join(Fixture.Validator->GetWarningMessages(), TEXT("\n")).Contains(TEXT("could not listen on 127.0.0.1:8451")), true);
	CHECK_EQUALS(TEXT("Jira-unavailable popup is shown"), Fixture.Validator->GetShowPopupWhenFailed(), true);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginUnansweredPromptTimesOut", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();
	Fixture.Validator->Now = 179.0;
	CHECK_EQUALS(TEXT("Waits until the timeout"), Fixture.Validator->Pump(), false);
	Fixture.Validator->Now = 181.0;
	CHECK_EQUALS(TEXT("The timeout lets the run start"), Fixture.Validator->Pump(), true);
	CHECK_EQUALS(TEXT("An unanswered prompt fails the check"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
	CHECK_EQUALS(TEXT("The reason names the prompt"), FString::Join(Fixture.Validator->GetWarningMessages(), TEXT("\n")).Contains(TEXT("not answered")), true);

	Fixture.Dialogs->Answer(EDialogFactoryResult::FirstButton);
	CHECK_EQUALS(TEXT("A late answer does not start a login"), Fixture.Source->LoginCallbacks.Num(), 0);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginEachWaitGetsTheFullTimeout", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();
	Fixture.Validator->Now = 170.0;
	Fixture.Dialogs->Answer(EDialogFactoryResult::FirstButton);

	Fixture.Validator->Now = 300.0;
	CHECK_EQUALS(TEXT("Time spent on the prompt does not count against the browser login"), Fixture.Validator->Pump(), false);

	Fixture.Validator->Now = 351.0;
	Fixture.Validator->Pump();
	CHECK_EQUALS(TEXT("An abandoned browser login fails the check"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
	CHECK_EQUALS(TEXT("The reason names the login"), FString::Join(Fixture.Validator->GetWarningMessages(), TEXT("\n")).Contains(TEXT("did not complete")), true);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginStaleCallbackIgnored", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();
	Fixture.Dialogs->Answer(EDialogFactoryResult::FirstButton);
	Fixture.Validator->Now = 200.0;
	Fixture.Validator->Pump();
	CHECK_EQUALS(TEXT("First login times out"), Fixture.Validator->GetTestState(), EValidationStates::Failed);

	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();
	Fixture.Dialogs->Answer(EDialogFactoryResult::FirstButton);
	CHECK_EQUALS(TEXT("Second run starts its own login"), Fixture.Source->LoginCallbacks.Num(), 2);

	Fixture.Source->CompleteLogin(0, false, TEXT("stale"));
	CHECK_EQUALS(TEXT("The first login's late failure is ignored"), Fixture.Validator->Pump(), false);
	CHECK_EQUALS(TEXT("The second run keeps waiting"), Fixture.Validator->GetTestState(), EValidationStates::Queued);

	Fixture.Source->CompleteLogin(1, false);
	CHECK_EQUALS(TEXT("The second login's failure ends the wait"), Fixture.Validator->Pump(), true);
	CHECK_EQUALS(TEXT("Fails"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
	const FString Messages = FString::Join(Fixture.Validator->GetWarningMessages(), TEXT("\n"));
	CHECK_EQUALS(TEXT("With the second login's reason"), Messages.Contains(TEXT("the Jira login failed")), true);
	CHECK_EQUALS(TEXT("Not the first login's"), Messages.Contains(TEXT("stale")), false);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginRequeueKeepsPendingLogin", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();
	Fixture.Dialogs->Answer(EDialogFactoryResult::FirstButton);

	Fixture.Validator->SetTestState(EValidationStates::Not_Run);
	Fixture.Validator->SetQueued();
	CHECK_EQUALS(TEXT("Keeps waiting"), Fixture.Validator->Pump(), false);
	CHECK_EQUALS(TEXT("No second prompt"), Fixture.Dialogs->AsyncCallbacks.Num(), 1);
	CHECK_EQUALS(TEXT("No second login"), Fixture.Source->LoginCallbacks.Num(), 1);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginKeptAttemptKeepsItsDeadline", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();
	Fixture.Dialogs->Answer(EDialogFactoryResult::FirstButton);

	Fixture.Validator->SetTestState(EValidationStates::Not_Run);
	Fixture.Validator->Now = 100.0;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Now = 179.0;
	CHECK_EQUALS(TEXT("Still waiting before the original deadline"), Fixture.Validator->Pump(), false);
	Fixture.Validator->Now = 181.0;
	CHECK_EQUALS(TEXT("Times out at the original deadline"), Fixture.Validator->Pump(), true);
	CHECK_EQUALS(TEXT("And fails"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginExpiredAttemptAsksAgain", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();
	Fixture.Dialogs->Answer(EDialogFactoryResult::FirstButton);

	// Reset by a description edit, so the login timeout is never checked while the browser tab is abandoned.
	Fixture.Validator->SetTestState(EValidationStates::Not_Run);
	Fixture.Validator->Now = 500.0;
	Fixture.Validator->SetQueued();
	CHECK_EQUALS(TEXT("The new run waits instead of failing on the expired attempt"), Fixture.Validator->Pump(), false);
	CHECK_EQUALS(TEXT("And asks again"), Fixture.Dialogs->AsyncCallbacks.Num(), 2);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginCredentialsLostKeepsWaiting", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();
	Fixture.Dialogs->Answer(EDialogFactoryResult::FirstButton);
	Fixture.Validator->NotifyCredentialsChanged(false);

	CHECK_EQUALS(TEXT("A disconnect broadcast during the login keeps waiting"), Fixture.Validator->Pump(), false);
	CHECK_EQUALS(TEXT("Still queued"), Fixture.Validator->GetTestState(), EValidationStates::Queued);
	CHECK_EQUALS(TEXT("No second prompt"), Fixture.Dialogs->AsyncCallbacks.Num(), 1);
	CHECK_EQUALS(TEXT("No second login"), Fixture.Source->LoginCallbacks.Num(), 1);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginNoCredentialsWhileCredentialsReportedSkips", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Source->Response.Result = EJqlQueryResult::NoCredentials;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();

	CHECK_EQUALS(TEXT("No requeue when a login would not help"), Fixture.Validator->GetTestState(), EValidationStates::Skipped);
	CHECK_EQUALS(TEXT("No prompt"), Fixture.Dialogs->AsyncCallbacks.Num(), 0);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginNextRunUsesIssuesPopup", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();
	Fixture.Dialogs->Answer(EDialogFactoryResult::SecondButton);
	Fixture.Validator->Pump();

	Fixture.Credentials->bHasJiraCredentials = true;
	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")) };
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();
	CHECK_EQUALS(TEXT("Outstanding issue fails the check"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
	CHECK_EQUALS(TEXT("Popup is the issues one again"), Fixture.Validator->GetPopupMessageWhenFailedText().Contains(TEXT("PROJ-1")), true);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginEmptyPopupMessageShowsNoPopup", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(TEXT("(Jql=\"filter = 1\",IsRequired=false,bRequireJiraLogin=true)"));
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();
	Fixture.Dialogs->Answer(EDialogFactoryResult::SecondButton);
	Fixture.Validator->Pump();

	CHECK_EQUALS(TEXT("Declining fails the check"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
	CHECK_EQUALS(TEXT("No popup without JiraUnavailablePopupMessage"), Fixture.Validator->GetShowPopupWhenFailed(), false);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginWithoutDialogServiceFails", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition, /*bInWithDialogs=*/false);
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	CHECK_EQUALS(TEXT("Nothing to wait for"), Fixture.Validator->Pump(), true);

	CHECK_EQUALS(TEXT("No way to prompt fails the check"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
	CHECK_EQUALS(TEXT("Jira-unavailable popup is shown"), Fixture.Validator->GetShowPopupWhenFailed(), true);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginDeclinedAfterCancelIsNotRemembered", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();
	Fixture.Validator->SetTestState(EValidationStates::Not_Run);
	Fixture.Dialogs->Answer(EDialogFactoryResult::SecondButton);
	CHECK_EQUALS(TEXT("Declining for a cancelled validator leaves it alone"), Fixture.Validator->GetTestState(), EValidationStates::Not_Run);

	Fixture.Validator->SetQueued();
	CHECK_EQUALS(TEXT("The next run waits again"), Fixture.Validator->Pump(), false);
	CHECK_EQUALS(TEXT("And asks again"), Fixture.Dialogs->AsyncCallbacks.Num(), 2);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::HeadlessQueriesWithSavedCredentials", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Validator->bHeadless = true;
	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")) };
	Fixture.Validator->Run();

	CHECK_EQUALS(TEXT("Headless runs the query"), Fixture.Source->QueryCount, 1);
	CHECK_EQUALS(TEXT("And reports outstanding issues"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::HeadlessNoIssuesPasses", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Validator->bHeadless = true;
	Fixture.Validator->Run();

	CHECK_EQUALS(TEXT("Headless with nothing outstanding passes"), Fixture.Validator->GetTestState(), EValidationStates::Valid);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::HeadlessRequireLoginFailsWithHint", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Validator->bHeadless = true;
	Fixture.Source->Response.Result = EJqlQueryResult::NoCredentials;
	Fixture.Validator->Run();

	CHECK_EQUALS(TEXT("Headless with bRequireJiraLogin fails instead of prompting"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
	CHECK_EQUALS(TEXT("No prompt is shown"), Fixture.Dialogs->AsyncCallbacks.Num(), 0);
	CHECK_EQUALS(TEXT("The failure says to run -jira-login"), FString::Join(Fixture.Validator->GetWarningMessages(), TEXT("\n")).Contains(TEXT("-jira-login")), true);
	CHECK_EQUALS(TEXT("Jira-unavailable popup applies"), Fixture.Validator->GetShowPopupWhenFailed(), true);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::HeadlessWithoutCredentialsSkipsWithHint", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Validator->bHeadless = true;
	Fixture.Source->Response.Result = EJqlQueryResult::NoCredentials;
	Fixture.Validator->Run();

	CHECK_EQUALS(TEXT("Headless without credentials skips"), Fixture.Validator->GetTestState(), EValidationStates::Skipped);
	CHECK_EQUALS(TEXT("No prompt is shown"), Fixture.Dialogs->AsyncCallbacks.Num(), 0);
	CHECK_EQUALS(TEXT("The skip warning reaches the events file with the -jira-login hint"), FString::Join(Fixture.Validator->GetWarningMessages(), TEXT("\n")).Contains(TEXT("-jira-login")), true);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::HeadlessWithoutLoginFlowSkipsSilently", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Validator->bHeadless = true;
	Fixture.Source->bCanRequestLogin = false;
	Fixture.Source->Response.Result = EJqlQueryResult::NoCredentials;
	Fixture.Validator->Run();

	CHECK_EQUALS(TEXT("Basic auth or Jira disabled still skips headless"), Fixture.Validator->GetTestState(), EValidationStates::Skipped);
	CHECK_EQUALS(TEXT("No -jira-login hint where it cannot help"), Fixture.Validator->GetWarningMessages().Num(), 0);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginZeroTimeoutWaits", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(TEXT("(Jql=\"filter = 1\",IsRequired=false,bRequireJiraLogin=true,JiraLoginTimeoutSeconds=0)"));
	Fixture.Credentials->bHasJiraCredentials = false;
	Fixture.Validator->SetQueued();
	Fixture.Validator->Pump();
	Fixture.Validator->Now = 100000.0;

	CHECK_EQUALS(TEXT("Zero disables the login timeout, like TimeoutLimit"), Fixture.Validator->Pump(), false);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::RequireLoginWithoutLoginFlowSkips", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture(RequireLoginDefinition);
	Fixture.Source->Response.Result = EJqlQueryResult::NoCredentials;
	Fixture.Source->bCanRequestLogin = false;
	Fixture.Validator->Run();

	CHECK_EQUALS(TEXT("Basic auth has no login flow, so the check skips"), Fixture.Validator->GetTestState(), EValidationStates::Skipped);
	CHECK_EQUALS(TEXT("No prompt"), Fixture.Dialogs->AsyncCallbacks.Num(), 0);
}

#endif // WITH_LOW_LEVEL_TESTS
