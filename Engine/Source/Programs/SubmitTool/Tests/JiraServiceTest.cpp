// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Logic/JiraService.h"
#include "Parameters/SubmitToolParameters.h"
#include "Dom/JsonObject.h"
#include "HttpServerRequest.h"
#include "HttpServerResponse.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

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

GROUP_TEST_CASE("JiraServiceTest", "SubmitTool::Logic::FJiraService::TryGetNextPageCursor", "[SubmitTool][Logic][FJiraService]")
{
	auto Parse = [](const TCHAR* InBody)
	{
		TSharedPtr<FJsonObject> Root;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(InBody), Root);
		return Root;
	};
	FString Cursor;

	CHECK_EQUALS(TEXT("Cloud page with a token continues"), FJiraService::TryGetNextPageCursor(Parse(TEXT(R"({"issues":[{}],"nextPageToken":"abc=","isLast":false})")), 1, Cursor), true);
	CHECK_EQUALS(TEXT("Cloud cursor is the token"), Cursor, FString(TEXT("abc=")));
	CHECK_EQUALS(TEXT("Cloud isLast stops even with a token"), FJiraService::TryGetNextPageCursor(Parse(TEXT(R"({"issues":[{}],"nextPageToken":"abc","isLast":true})")), 1, Cursor), false);
	CHECK_EQUALS(TEXT("Cloud isLast leaves no cursor"), Cursor.IsEmpty(), true);
	CHECK_EQUALS(TEXT("Cloud empty token stops"), FJiraService::TryGetNextPageCursor(Parse(TEXT(R"({"issues":[{}],"nextPageToken":"","isLast":false})")), 1, Cursor), false);
	CHECK_EQUALS(TEXT("Empty cloud page stops even with a token"), FJiraService::TryGetNextPageCursor(Parse(TEXT(R"({"issues":[],"nextPageToken":"abc","isLast":false})")), 0, Cursor), false);
	CHECK_EQUALS(TEXT("Cloud last page has no token"), FJiraService::TryGetNextPageCursor(Parse(TEXT(R"({"issues":[{}],"isLast":true})")), 1, Cursor), false);

	CHECK_EQUALS(TEXT("On-prem page short of total continues"), FJiraService::TryGetNextPageCursor(Parse(TEXT(R"({"startAt":100,"maxResults":100,"total":250,"issues":[]})")), 50, Cursor), true);
	CHECK_EQUALS(TEXT("On-prem cursor advances by the returned count, not maxResults"), Cursor, FString(TEXT("150")));
	CHECK_EQUALS(TEXT("On-prem page reaching total stops"), FJiraService::TryGetNextPageCursor(Parse(TEXT(R"({"startAt":200,"total":250,"issues":[]})")), 50, Cursor), false);
	CHECK_EQUALS(TEXT("Empty on-prem page stops even below total"), FJiraService::TryGetNextPageCursor(Parse(TEXT(R"({"startAt":0,"total":250,"issues":[]})")), 0, Cursor), false);
	CHECK_EQUALS(TEXT("No paging fields stops"), FJiraService::TryGetNextPageCursor(Parse(TEXT(R"({"issues":[]})")), 10, Cursor), false);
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

GROUP_TEST_CASE("JiraServiceTest", "SubmitTool::Logic::FJiraService::MakeOAuthCallbackResponse", "[SubmitTool][Logic][FJiraService]")
{
	FHttpServerRequest Request;
	bool bStateMatched = false;

	Request.QueryParams.Add(TEXT("state"), TEXT("abc"));
	Request.QueryParams.Add(TEXT("code"), TEXT("xyz"));
	TUniquePtr<FHttpServerResponse> Response = FJiraService::MakeOAuthCallbackResponse(Request, TEXT("abc"), bStateMatched);
	CHECK_EQUALS(TEXT("Matching state is ours"), bStateMatched, true);
	CHECK_EQUALS(TEXT("Matching state answers 200"), Response->Code == EHttpServerResponseCodes::Ok, true);

	Request.QueryParams.Remove(TEXT("code"));
	Response = FJiraService::MakeOAuthCallbackResponse(Request, TEXT("abc"), bStateMatched);
	CHECK_EQUALS(TEXT("Matching state without a code is ours"), bStateMatched, true);
	CHECK_EQUALS(TEXT("Matching state without a code answers 400"), Response->Code == EHttpServerResponseCodes::BadRequest, true);
	Request.QueryParams.Add(TEXT("code"), TEXT("xyz"));

	Request.QueryParams.Add(TEXT("state"), TEXT("other"));
	Response = FJiraService::MakeOAuthCallbackResponse(Request, TEXT("abc"), bStateMatched);
	CHECK_EQUALS(TEXT("A link from another attempt is not ours"), bStateMatched, false);
	CHECK_EQUALS(TEXT("A link from another attempt answers 400"), Response->Code == EHttpServerResponseCodes::BadRequest, true);

	Request.QueryParams.Remove(TEXT("state"));
	Response = FJiraService::MakeOAuthCallbackResponse(Request, TEXT("abc"), bStateMatched);
	CHECK_EQUALS(TEXT("A missing state is not ours"), bStateMatched, false);
	CHECK_EQUALS(TEXT("A missing state answers 400"), Response->Code == EHttpServerResponseCodes::BadRequest, true);
}

#endif // WITH_LOW_LEVEL_TESTS
