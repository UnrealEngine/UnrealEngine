// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Logic/JiraService.h"
#include "Parameters/SubmitToolParameters.h"

GROUP_TEST_CASE("JiraServiceTest", "SubmitTool::Logic::FJiraService::BuildSearchUrl", "[SubmitTool][Logic][FJiraService]")
{
	FJiraParameters Parameters;
	Parameters.ServerAddress = TEXT("jira.example.com");
	Parameters.CloudID = TEXT("cloud-id");
	const FString Jql = TEXT("filter = 42 AND assignee = currentUser()");
	const FString Query = TEXT("?maxResults=25&jql=filter%20%3D%2042%20AND%20assignee%20%3D%20currentUser%28%29&fields=key,summary");

	CHECK_EQUALS(TEXT("Basic auth uses the on-prem search endpoint"), FJiraService::BuildSearchUrl(Parameters, Jql, 25, { TEXT("key"), TEXT("summary") }), TEXT("https://jira.example.com/rest/api/2/search") + Query);
	Parameters.OAuthClientId = TEXT("client-id");
	CHECK_EQUALS(TEXT("OAuth uses the Atlassian cloud endpoint"), FJiraService::BuildSearchUrl(Parameters, Jql, 25, { TEXT("key"), TEXT("summary") }), TEXT("https://api.atlassian.com/ex/jira/cloud-id/rest/api/2/search/jql") + Query);
}

GROUP_TEST_CASE("JiraServiceTest", "SubmitTool::Logic::FJiraService::ClassifySearchResponse::Success", "[SubmitTool][Logic][FJiraService]")
{
	FJqlQueryResponse Response;
	const FString Body = TEXT(R"({"issues":[{"key":"PROJ-123","fields":{"summary":"Skipped merge","status":{"name":"Open"}}}],"isLast":false})");
	CHECK_EQUALS(TEXT("Well-formed envelope is accepted"), FJiraService::ClassifySearchResponse(Body, 25, TEXT("jira.example.com"), Response), true);
	CHECK_EQUALS(TEXT("Result is Success"), Response.Result, EJqlQueryResult::Success);
	CHECK_EQUALS(TEXT("Issues are parsed"), Response.Issues.Num(), 1);
	CHECK_EQUALS(TEXT("Key"), Response.Issues[0].Key, FString(TEXT("PROJ-123")));
	CHECK_EQUALS(TEXT("Summary"), Response.Issues[0].Summary, FString(TEXT("Skipped merge")));
	CHECK_EQUALS(TEXT("Status"), Response.Issues[0].Status, FString(TEXT("Open")));
	CHECK_EQUALS(TEXT("Link is an https browse URL"), Response.Issues[0].Link, FString(TEXT("https://jira.example.com/browse/PROJ-123")));
	CHECK_EQUALS(TEXT("isLast=false marks the page as truncated"), Response.bTruncated, true);

	CHECK_EQUALS(TEXT("Empty page is a success with no issues"), FJiraService::ClassifySearchResponse(TEXT(R"({"issues":[]})"), 25, TEXT("jira.example.com"), Response), true);
	CHECK_EQUALS(TEXT("No issues"), Response.Issues.Num(), 0);
	CHECK_EQUALS(TEXT("Without isLast, a short page is not truncated"), Response.bTruncated, false);
}

GROUP_TEST_CASE("JiraServiceTest", "SubmitTool::Logic::FJiraService::ClassifySearchResponse::MalformedIsError", "[SubmitTool][Logic][FJiraService]")
{
	// None of these may be mistaken for "no matching issues".
	for (const FString& Body : { FString(TEXT("not json")), FString(TEXT("{}")), FString(TEXT(R"({"issues":[{}]})")), FString(TEXT(R"({"issues":[],"isLast":"false"})")) })
	{
		FJqlQueryResponse Response;
		CHECK_EQUALS(TEXT("Malformed body is rejected"), FJiraService::ClassifySearchResponse(Body, 25, TEXT("jira.example.com"), Response), false);
		CHECK_EQUALS(TEXT("Result is Error"), Response.Result, EJqlQueryResult::Error);
		CHECK_EQUALS(TEXT("No issues are returned"), Response.Issues.Num(), 0);
	}
}

GROUP_TEST_CASE("JiraServiceTest", "SubmitTool::Logic::FJiraService::DescribeHttpError", "[SubmitTool][Logic][FJiraService]")
{
	CHECK_EQUALS(TEXT("Jira error envelope surfaces its first message"), FJiraService::DescribeHttpError(400, TEXT(R"({"errorMessages":["A value with ID '42' does not exist for the field 'filter'."],"errors":{}})")), FString(TEXT("HTTP 400: A value with ID '42' does not exist for the field 'filter'.")));
	CHECK_EQUALS(TEXT("Non-JSON body falls back to the code"), FJiraService::DescribeHttpError(502, TEXT("<html>Bad Gateway</html>")), FString(TEXT("HTTP 502")));
	CHECK_EQUALS(TEXT("Empty errorMessages falls back to the code"), FJiraService::DescribeHttpError(400, TEXT(R"({"errorMessages":[],"errors":{"jql":"bad"}})")), FString(TEXT("HTTP 400")));
}

GROUP_TEST_CASE("JiraServiceTest", "SubmitTool::Logic::FJiraService::JqlOperation::CancelSuppressesCallback", "[SubmitTool][Logic][FJiraService]")
{
	int32 Completions = 0;
	TSharedRef<FJqlQueryOperation> Op = MakeShared<FJqlQueryOperation>();
	Op->OnComplete = [&Completions](const FJqlQueryResponse&) { ++Completions; };

	Op->Cancel();
	Op->Complete({ EJqlQueryResult::Success });
	CHECK_EQUALS(TEXT("A cancelled operation never calls back"), Completions, 0);

	TSharedRef<FJqlQueryOperation> Once = MakeShared<FJqlQueryOperation>();
	Once->OnComplete = [&Completions](const FJqlQueryResponse&) { ++Completions; };
	Once->Complete({ EJqlQueryResult::Success });
	Once->Complete({ EJqlQueryResult::Success });
	CHECK_EQUALS(TEXT("An operation completes at most once"), Completions, 1);
}

#endif // WITH_LOW_LEVEL_TESTS
