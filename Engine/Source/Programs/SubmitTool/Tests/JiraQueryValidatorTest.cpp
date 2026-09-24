// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Async/TaskGraphInterfaces.h"
#include "Logic/Validators/JiraQueryValidator.h"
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

		virtual FOnJiraCredentialsStateChanged& OnJiraCredentialsStateChanged() override { return CredentialsChanged; }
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

	class FJiraQueryValidatorTestHelper : public FJiraQueryValidator
	{
	public:
		FJiraQueryValidatorTestHelper(const FSubmitToolParameters& InParameters, TSharedRef<FSubmitToolServiceProvider> InProvider)
			: FJiraQueryValidator(FName(TEXT("TestJiraQuery")), InParameters, InProvider, TEXT("(Jql=\"filter = 1\",IsRequired=false,TimeoutLimit=45,PopupMessageWhenFailed=\"$(JiraIssueCountText): $(JiraIssueUrls)\")"))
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
		EValidationStates GetTestState() const { return State; }
		/// Simulates the IJqlQuerySource credentials broadcast the validator subscribes to in Activate.
		void NotifyCredentialsChanged(bool bInAvailable) { OnCredentialsChanged(bInAvailable); }
		void SetTestState(EValidationStates InState) { State = InState; }
		void SetDisabled(bool bInDisabled) { const_cast<FValidatorDefinition*>(Definition.Get())->bIsDisabled = bInDisabled; }

	private:
		virtual bool IsHeadless() const override { return false; }
	};

	struct FFixture
	{
		// Owned here so it outlives the validator, which keeps a reference to it.
		FSubmitToolParameters Parameters;
		TSharedRef<FSubmitToolServiceProvider> Provider = MakeShared<FSubmitToolServiceProvider>();
		TSharedRef<FFakeJqlQuerySource> Source = MakeShared<FFakeJqlQuerySource>();
		TSharedPtr<FJiraQueryValidatorTestHelper> Validator;

		FFixture()
		{
			Provider->RegisterService<IJqlQuerySource>(Source);
			Validator = MakeShared<FJiraQueryValidatorTestHelper>(Parameters, Provider);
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
	CHECK_EQUALS(TEXT("Popup renders count and hyperlinks"), Fixture.Validator->GetPopupMessageWhenFailedText(),
		FString(TEXT("2: <a id=\"browser\" style=\"Hyperlink\" href=\"https://jira.example.com/browse/PROJ-1\">PROJ-1</> - <a id=\"browser\" style=\"Hyperlink\" href=\"https://jira.example.com/browse/PROJ-2\">PROJ-2</>")));
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::TruncatedCount", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")) };
	Fixture.Source->Response.bTruncated = true;
	Fixture.Validator->Run();

	CHECK_EQUALS(TEXT("Truncation is explained"), Fixture.Validator->GetWarningMessages()[0].Contains(TEXT("beyond the first page")), true);
	CHECK_EQUALS(TEXT("Truncated results report a lower bound"), Fixture.Validator->GetWarningMessages()[1].Contains(TEXT("at least 1")), true);
	CHECK_EQUALS(TEXT("Popup uses the same lower bound and flags the unseen issues"), Fixture.Validator->GetPopupMessageWhenFailedText(),
		FString(TEXT("at least 1: <a id=\"browser\" style=\"Hyperlink\" href=\"https://jira.example.com/browse/PROJ-1\">PROJ-1</> - and more not returned by Jira")));
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::TruncatedPageNeverPasses", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	FJiraTagFixture JiraTag({ TEXT("PROJ-1") });
	Fixture.Source->Response.Issues = { MakeIssue(TEXT("PROJ-1")) };
	Fixture.Source->Response.bTruncated = true;
	Fixture.Validator->Run(JiraTag.AsTags());

	CHECK_EQUALS(TEXT("Every returned issue is addressed, but unseen ones may not be"), Fixture.Validator->GetTestState(), EValidationStates::Failed);
	CHECK_EQUALS(TEXT("Lower bound counts the unseen issues, not the addressed one"), Fixture.Validator->GetWarningMessages()[1].Contains(TEXT("at least 1")), true);
	CHECK_EQUALS(TEXT("Popup still shows so the user is told"), Fixture.Validator->GetShowPopupWhenFailed(), true);
	CHECK_EQUALS(TEXT("Popup carries only the truncation note"), Fixture.Validator->GetPopupMessageWhenFailedText(), FString(TEXT("at least 1: and more not returned by Jira")));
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
	CHECK_EQUALS(TEXT("Count excludes the addressed issue"), Fixture.Validator->GetWarningMessages()[0].Contains(TEXT("1 outstanding")), true);
	CHECK_EQUALS(TEXT("Addressed issue is not listed as outstanding"), Fixture.Validator->GetWarningMessages()[1].Contains(TEXT("PROJ-2")), true);
	CHECK_EQUALS(TEXT("Popup lists only the outstanding issue"), Fixture.Validator->GetPopupMessageWhenFailedText(),
		FString(TEXT("1: <a id=\"browser\" style=\"Hyperlink\" href=\"https://jira.example.com/browse/PROJ-2\">PROJ-2</>")));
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

#endif // WITH_LOW_LEVEL_TESTS
