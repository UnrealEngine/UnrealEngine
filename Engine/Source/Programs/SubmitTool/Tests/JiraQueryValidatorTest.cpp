// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Async/TaskGraphInterfaces.h"
#include "Logic/Validators/JiraQueryValidator.h"
#include "Logic/Services/SubmitToolServiceProvider.h"
#include "Parameters/SubmitToolParameters.h"

namespace
{
	/// Answers QueryJql with a canned response, synchronously unless bDeferred.
	class FFakeJqlQuerySource : public IJqlQuerySource
	{
	public:
		FJqlQueryResponse Response{ EJqlQueryResult::Success };
		bool bDeferred = false;
		TSharedPtr<FJqlQueryOperation> LastOp;
		FOnJiraCredentialsStateChanged CredentialsChanged;

		virtual FOnJiraCredentialsStateChanged& OnJiraCredentialsStateChanged() override { return CredentialsChanged; }
		virtual TSharedPtr<FJqlQueryOperation> QueryJql(const FString&, int32, const TArray<FString>&, TFunction<void(const FJqlQueryResponse&)> InOnComplete) override
		{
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

		void Run()
		{
			State = EValidationStates::Running;
			RunTime = 0;
			Validate(TEXT(""), {}, {});
		}
		EValidationStates GetTestState() const { return State; }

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

	CHECK_EQUALS(TEXT("Truncated results report a lower bound"), Fixture.Validator->GetWarningMessages()[0].Contains(TEXT("more than 1")), true);
	CHECK_EQUALS(TEXT("Popup uses the same lower bound"), Fixture.Validator->GetPopupMessageWhenFailedText().StartsWith(TEXT("more than 1: ")), true);
}

GROUP_TEST_CASE("JiraQueryValidatorTest", "SubmitTool::Logic::Validators::FJiraQueryValidator::NoIssues", "[SubmitTool][Logic][Validators][FJiraQueryValidator]")
{
	FFixture Fixture;
	Fixture.Validator->Run();

	CHECK_EQUALS(TEXT("Empty result passes"), Fixture.Validator->GetTestState(), EValidationStates::Valid);
	CHECK_EQUALS(TEXT("No warnings"), Fixture.Validator->GetWarningMessages().Num(), 0);
	CHECK_EQUALS(TEXT("No popup"), Fixture.Validator->GetShowPopupWhenFailed(), false);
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
