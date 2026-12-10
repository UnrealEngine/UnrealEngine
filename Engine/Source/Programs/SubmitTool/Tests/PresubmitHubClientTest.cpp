// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Logic/PresubmitHubClient.h"

namespace PresubmitHubClientTestConstants
{
	static const FString TwoPicks = TEXT(R"({"shelf":{},"dialog":[
		{"rank":2,"template":"incremental-presubmit-engine-tests","name":"Presubmit Engine","source":"knowledgebase","changes":["Turn on Localization Preview"],"confidence":"moderate","reason":"ran on 21 of 44","parameters":{"additional-tasks.localization-preview":"true"},"launchUrl":"/preflight?stream=x&change=1&templateId=incremental-presubmit-engine-tests&version=2"},
		{"rank":1,"template":"incremental-presubmit-basic","name":"Presubmit Basic"}]})");
}

using namespace PresubmitHubClientTestConstants;

GROUP_TEST_CASE("PresubmitHubClientTest", "SubmitTool::FPresubmitHubClient::ParseSuggestions::OrdersByRank", "[SubmitTool][FPresubmitHubClient]")
{
	TArray<FPresubmitHubPick> Picks;
	FString Error;

	CHECK_EQUALS(TEXT("Picks parse"), FPresubmitHubClient::ParseSuggestions(TwoPicks, Picks, Error), true);
	CHECK_EQUALS(TEXT("Both picks are kept"), Picks.Num(), 2);
	CHECK_EQUALS(TEXT("Rank 1 comes first"), Picks[0].Template, FString(TEXT("incremental-presubmit-basic")));
	CHECK_EQUALS(TEXT("The reason is read"), Picks[1].Reason, FString(TEXT("ran on 21 of 44")));
	CHECK_EQUALS(TEXT("The options are read"), Picks[1].Parameters.FindRef(TEXT("additional-tasks.localization-preview")), FString(TEXT("true")));
}

GROUP_TEST_CASE("PresubmitHubClientTest", "SubmitTool::FPresubmitHubClient::ParseSuggestions::AcceptsABareArray", "[SubmitTool][FPresubmitHubClient]")
{
	TArray<FPresubmitHubPick> Picks;
	FString Error;

	CHECK_EQUALS(TEXT("A bare array parses"), FPresubmitHubClient::ParseSuggestions(TEXT(R"([{"template":"a"},{"template":"b"}])"), Picks, Error), true);
	CHECK_EQUALS(TEXT("Without ranks the hub's order stands"), Picks[0].Template, FString(TEXT("a")));
}

GROUP_TEST_CASE("PresubmitHubClientTest", "SubmitTool::FPresubmitHubClient::ParseSuggestions::RejectsAnswersWithNoPick", "[SubmitTool][FPresubmitHubClient]")
{
	TArray<FPresubmitHubPick> Picks;
	FString Error;

	CHECK_EQUALS(TEXT("Not JSON"), FPresubmitHubClient::ParseSuggestions(TEXT("<html>"), Picks, Error), false);
	CHECK_EQUALS(TEXT("No list"), FPresubmitHubClient::ParseSuggestions(TEXT(R"({"message":"no"})"), Picks, Error), false);
	CHECK_EQUALS(TEXT("An empty list"), FPresubmitHubClient::ParseSuggestions(TEXT(R"({"dialog":[]})"), Picks, Error), false);
	CHECK_EQUALS(TEXT("A pick with no template is dropped"), FPresubmitHubClient::ParseSuggestions(TEXT(R"({"dialog":[{"rank":1}]})"), Picks, Error), false);
	CHECK_EQUALS(TEXT("The reason is reported"), Error.IsEmpty(), false);
}

GROUP_TEST_CASE("PresubmitHubClientTest", "SubmitTool::FPresubmitHubClient::ParseSuggestions::ReportsAProblem", "[SubmitTool][FPresubmitHubClient]")
{
	TArray<FPresubmitHubPick> Picks;
	FString Error;

	CHECK_EQUALS(TEXT("A problem is not a suggestion"), FPresubmitHubClient::ParseSuggestions(TEXT(R"({"problem":{"code":"no-knowledgebase","message":"none yet"}})"), Picks, Error), false);
	CHECK_EQUALS(TEXT("The code is reported"), Error.Contains(TEXT("no-knowledgebase")), true);
}

GROUP_TEST_CASE("PresubmitHubClientTest", "SubmitTool::FPresubmitHubClient::ParseSuggestions::ReadsTheLaunchUrl", "[SubmitTool][FPresubmitHubClient]")
{
	TArray<FPresubmitHubPick> Picks;
	FString Error;

	CHECK_EQUALS(TEXT("Picks parse"), FPresubmitHubClient::ParseSuggestions(TwoPicks, Picks, Error), true);
	CHECK_EQUALS(TEXT("A pick with a link keeps it"), Picks[1].LaunchUrl.StartsWith(TEXT("/preflight?")), true);
	CHECK_EQUALS(TEXT("A pick without one has none"), Picks[0].LaunchUrl.IsEmpty(), true);
	CHECK_EQUALS(TEXT("The source is read"), Picks[1].Source, FString(TEXT("knowledgebase")));
	CHECK_EQUALS(TEXT("The changes are read"), Picks[1].Changes.Num(), 1);

	// The real hub puts the link on suggestion.picks, not on the dialog entries
	const FString Json = TEXT(R"({"dialog":[{"rank":1,"template":"a"}],"suggestion":{"picks":[{"template":"a","launchUrl":"/preflight?x=1"}]}})");
	CHECK_EQUALS(TEXT("The detail's link is read"), FPresubmitHubClient::ParseSuggestions(Json, Picks, Error), true);
	CHECK_EQUALS(TEXT("The link comes from the detail"), Picks[0].LaunchUrl, FString(TEXT("/preflight?x=1")));
}

GROUP_TEST_CASE("PresubmitHubClientTest", "SubmitTool::FPresubmitHubClient::ParseSuggestions::ReadsTheEvidence", "[SubmitTool][FPresubmitHubClient]")
{
	const FString Json = TEXT(R"({"dialog":[{"rank":1,"template":"a"},{"rank":2,"template":"b"}],"suggestion":{"picks":[
		{"template":"a","evidence":{"signal":"ext:.cpp","lift":1.67,"n":60,"k":31,"failed":13},"submittool":{"nMatched":12},"agreement":{"level":"moderate","rate":0.48,"base":0.29}},
		{"template":"b"}]}})");
	TArray<FPresubmitHubPick> Picks;
	FString Error;

	CHECK_EQUALS(TEXT("Picks parse"), FPresubmitHubClient::ParseSuggestions(Json, Picks, Error), true);
	CHECK_EQUALS(TEXT("The signal is read"), Picks[0].Signal, FString(TEXT("ext:.cpp")));
	CHECK_EQUALS(TEXT("The lift is read"), FMath::IsNearlyEqual(Picks[0].Lift, 1.67), true);
	CHECK_EQUALS(TEXT("The matched files are counted"), Picks[0].MatchedFileCount, 12);
	CHECK_EQUALS(TEXT("The similar shelves are counted"), Picks[0].SimilarShelves, 60);
	CHECK_EQUALS(TEXT("The shelves that ran it are counted"), Picks[0].RanShelves, 31);
	CHECK_EQUALS(TEXT("The shelves it failed on are counted"), Picks[0].FailedShelves, 13);
	CHECK_EQUALS(TEXT("The agreement level is read"), Picks[0].AgreementLevel, FString(TEXT("moderate")));
	CHECK_EQUALS(TEXT("The first pick scores by its agreement"), FMath::IsNearlyEqual(Picks[0].Score, 0.48), true);
	CHECK_EQUALS(TEXT("A pick without detail has none"),Picks[1].Signal.IsEmpty(), true);
}

GROUP_TEST_CASE("PresubmitHubClientTest", "SubmitTool::FPresubmitHubClient::MakeQueryParams::PrefixesEachOption", "[SubmitTool][FPresubmitHubClient]")
{
	FPresubmitHubPick Pick;
	CHECK_EQUALS(TEXT("No options, no query"), FPresubmitHubClient::MakeQueryParams(Pick), FString());

	Pick.Parameters.Add(TEXT("additional-tasks.localization-preview"), TEXT("true"));
	CHECK_EQUALS(TEXT("Horde's start page reads id- options"), FPresubmitHubClient::MakeQueryParams(Pick), FString(TEXT("&id-additional-tasks.localization-preview=true")));
}

#endif // WITH_LOW_LEVEL_TESTS
