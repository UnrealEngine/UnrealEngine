// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Covers the Lore tag attributes: how a commit message maps to attribute names and values, the
// SetAttributes requests and retries of FLoreAttributeService against a fake transport, and when the
// changelist service writes them after a commit, push and change request.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "LoreFakes.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Logging/SubmitToolLog.h"
#include "Logic/Services/SubmitToolServiceProvider.h"
#include "Lore/HeadlessSubmitOutcome.h"
#include "Lore/LoreAttributes.h"
#include "Lore/LoreChangelistService.h"
#include "Lore/LoreWebApi.h"
#include "Misc/CommandLine.h"
#include "Models/TagDefinition.h"
#include "Parameters/SubmitToolParameters.h"

namespace LoreAttributesTestHelpers
{
	using LoreTestFakes::FFakeLoreWebApiAccess;
	using LoreTestFakes::FFakeLoreWebApiTransport;

	const TCHAR* const Version = TEXT("SubmitTool-Test-1.0");
	const TCHAR* const RepositoryId = TEXT("0123456789abcdef0123456789abcdef");

	FString Revision() { return FString::ChrN(64, TEXT('a')); }

	FTagDefinition MakeTag(const TCHAR* InTagId, const TCHAR* InInputType = TEXT("FreeText"), const TCHAR* InDelimiter = TEXT(", "))
	{
		FTagDefinition Definition;
		Definition.TagId = InTagId;
		Definition.InputType = InInputType;
		Definition.ValueDelimiter = InDelimiter;
		return Definition;
	}

	TArray<FTagDefinition> MakeTags()
	{
		TArray<FTagDefinition> Tags;
		Tags.Add(MakeTag(TEXT("#jira"), TEXT("JiraIssue")));
		Tags.Add(MakeTag(TEXT("#rb"), TEXT("PerforceUser")));
		Tags.Add(MakeTag(TEXT("#rnx"), TEXT("Boolean")));
		Tags.Add(MakeTag(TEXT("#tests"), TEXT("FreeText"), TEXT(" ")));
		FTagDefinition Disabled = MakeTag(TEXT("#preflight"));
		Disabled.bIsDisabled = true;
		Tags.Add(Disabled);
		return Tags;
	}

	const FLoreAttribute* Find(const FLoreAttributeMapping& InMapping, const TCHAR* InName)
	{
		return InMapping.Attributes.FindByPredicate([InName](const FLoreAttribute& Attribute) { return Attribute.Name.Equals(InName, ESearchCase::CaseSensitive); });
	}

	FString ValuesOf(const FLoreAttributeMapping& InMapping, const TCHAR* InName)
	{
		const FLoreAttribute* Attribute = Find(InMapping, InName);
		return Attribute != nullptr ? FString::Join(Attribute->Values, TEXT("|")) : TEXT("<absent>");
	}

	FSubmitToolParameters MakeParameters()
	{
		FSubmitToolParameters Parameters;
		Parameters.AvailableTags = MakeTags();
		Parameters.LoreParameters.WebApiUrl = TEXT("https://web-api.example.com/rpc");
		Parameters.LoreParameters.RepositoryId = RepositoryId;
		Parameters.LoreParameters.RequestTimeoutSeconds = 7.f;
		Parameters.LoreParameters.bWriteTagAttributes = true;
		return Parameters;
	}

	// A service over a fake transport and token lookup; Parameters must outlive it.
	struct FServiceFixture
	{
		FServiceFixture()
			: Parameters(MakeParameters())
		{
		}

		FLoreAttributeService& Make()
		{
			Service = MakeUnique<FLoreAttributeService>(Parameters, Transport, FFakeLoreWebApiAccess::MakeResolver(Access));
			return *Service;
		}

		// Runs Write and records each completion.
		void Write(const FString& InRevision, const FString& InChangeRequestId, const FString& InDescription, bool bInChangeRequestValidated = true, bool bInChangeRequestMarkerOnly = false)
		{
			Service->Write(InRevision, InChangeRequestId, InDescription, bInChangeRequestValidated, bInChangeRequestMarkerOnly, [this](const FLoreAttributeOutcome& InOutcome)
			{
				++Completions;
				Outcome = InOutcome;
			});
		}

		FString SubjectField(int32 InIndex, const TCHAR* InKind, const TCHAR* InField) const
		{
			FString Value;
			const TSharedPtr<FJsonObject>& Json = Transport->Calls.IsValidIndex(InIndex) ? Transport->Calls[InIndex].Json : nullptr;
			const TSharedPtr<FJsonObject>* Subject = nullptr;
			const TSharedPtr<FJsonObject>* Kind = nullptr;
			if (Json.IsValid() && Json->TryGetObjectField(TEXT("subject"), Subject) && (*Subject)->TryGetObjectField(InKind, Kind))
			{
				(*Kind)->TryGetStringField(InField, Value);
			}
			return Value;
		}

		FSubmitToolParameters Parameters;
		TSharedRef<FFakeLoreWebApiTransport> Transport = MakeShared<FFakeLoreWebApiTransport>();
		TSharedRef<FFakeLoreWebApiAccess> Access = FFakeLoreWebApiAccess::Make(TEXT("test-user"), {});
		TUniquePtr<FLoreAttributeService> Service;
		int32 Completions = 0;
		FLoreAttributeOutcome Outcome;
	};

	const TCHAR* const OkBody = TEXT("{\"attributes\":[]}");
	FString ErrorBody(const TCHAR* InCode, const TCHAR* InMessage)
	{
		return FString::Printf(TEXT("{\"code\":\"%s\",\"message\":\"%s\"}"), InCode, InMessage);
	}
	FString RateLimitedBody(const TCHAR* InDelay)
	{
		return FString::Printf(TEXT("{\"code\":\"resource_exhausted\",\"message\":\"slow down\",\"details\":[")
			TEXT("{\"type\":\"google.rpc.RetryInfo\",\"value\":\"AA==\",\"debug\":{\"retryDelay\":\"%s\"}},")
			TEXT("{\"type\":\"google.rpc.ErrorInfo\",\"value\":\"AA==\",\"debug\":{\"reason\":\"RATE_LIMITED\",\"domain\":\"lore\"}}]}"), InDelay);
	}

	// Fires the retry ticker: its delay is at most FLoreAttributeService::MaxRetryDelaySeconds.
	void FireRetry()
	{
		FTSTicker::GetCoreTicker().Tick(FLoreAttributeService::MaxRetryDelaySeconds + 1.f);
	}
}

GROUP_TEST_CASE("LoreAttributes", "SubmitTool::Lore::Attributes::Names and values are made to fit the attribute rules", "[SubmitTool][Lore]")
{
	using namespace LoreAttributesTestHelpers;
	CHECK_EQUALS_SENSITIVE(TEXT("#rb"), FLoreAttributeMapper::MakeName(FString(), TEXT("#rb")), FString(TEXT("rb")));
	CHECK_EQUALS_SENSITIVE(TEXT("space"), FLoreAttributeMapper::MakeName(FString(), TEXT("#robomerge main")), FString(TEXT("robomerge-main")));
	CHECK_EQUALS_SENSITIVE(TEXT("case"), FLoreAttributeMapper::MakeName(FString(), TEXT("#FailedValidations")), FString(TEXT("failedvalidations")));
	CHECK_EQUALS_SENSITIVE(TEXT("prefix"), FLoreAttributeMapper::MakeName(TEXT("st."), TEXT("#jira")), FString(TEXT("st.jira")));
	CHECK_EQUALS_SENSITIVE(TEXT("nothing left"), FLoreAttributeMapper::MakeName(FString(), TEXT("#!!")), FString());
	CHECK_EQUALS(TEXT("name cut"), FLoreAttributeMapper::MakeName(FString(), TEXT("#") + FString::ChrN(200, TEXT('x'))).Len(), FLoreAttributeMapper::MaxNameLength);

	CHECK_EQUALS_SENSITIVE(TEXT("@ dropped"), FLoreAttributeMapper::SanitizeValue(TEXT("@alice")), FString(TEXT("alice")));
	CHECK_EQUALS_SENSITIVE(TEXT("kept"), FLoreAttributeMapper::SanitizeValue(TEXT("ABC-123")), FString(TEXT("ABC-123")));
	CHECK_EQUALS_SENSITIVE(TEXT("url"), FLoreAttributeMapper::SanitizeValue(TEXT("https://example.com/a?b=c&d")), FString(TEXT("https://example.com/a-b=c-d")));
	CHECK_EQUALS_SENSITIVE(TEXT("spaces"), FLoreAttributeMapper::SanitizeValue(TEXT("  two  words ")), FString(TEXT("two-words")));
	CHECK_EQUALS_SENSITIVE(TEXT("nothing left"), FLoreAttributeMapper::SanitizeValue(TEXT("!!!")), FString());
	CHECK_EQUALS(TEXT("value cut"), FLoreAttributeMapper::SanitizeValue(FString::ChrN(300, TEXT('v'))).Len(), FLoreAttributeMapper::MaxValueLength);

	CHECK_EQUALS(TEXT("revision id"), FLoreAttributeMapper::IsRevisionId(Revision()), true);
	CHECK_EQUALS(TEXT("upper case"), FLoreAttributeMapper::IsRevisionId(FString::ChrN(64, TEXT('A'))), false);
	CHECK_EQUALS(TEXT("null revision"), FLoreAttributeMapper::IsRevisionId(FString::ChrN(64, TEXT('0'))), false);
	CHECK_EQUALS(TEXT("short"), FLoreAttributeMapper::IsRevisionId(TEXT("abc")), false);
}

GROUP_TEST_CASE("LoreAttributes", "SubmitTool::Lore::Attributes::Every tag of the message becomes an attribute", "[SubmitTool][Lore]")
{
	using namespace LoreAttributesTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	const FString Description = FString(TEXT("Title line #notatag\n\nBody mentions #jira in passing.\n"))
		+ TEXT("#jira ABC-1, ABC-2, ABC-1\n#rb @alice, bob\n#rnx\n#tests ran the game\n#jira OTHER-9\n")
		+ TEXT("#FailedValidations Assets, Preflight\n#code-analyzed\n# Markdown heading\n#preflight skip\n")
		+ TEXT("#submittool ") + Version + TEXT("\n#review-123 x?y");
	const FLoreAttributeMapping Mapping = FLoreAttributeMapper::BuildAttributes(Description, MakeTags(), Version, FString(), {});

	TArray<FString> Names;
	for (const FLoreAttribute& Attribute : Mapping.Attributes)
	{
		Names.Add(Attribute.Name);
	}
	CHECK_EQUALS_SENSITIVE(TEXT("names in message order"), FString::Join(Names, TEXT(",")),
		FString(TEXT("jira,rb,rnx,tests,failedvalidations,code-analyzed,preflight,submittool,review-123")));
	// The registered #jira parses its first occurrence, as the tag service does, mid-line included.
	CHECK_EQUALS_SENSITIVE(TEXT("jira"), ValuesOf(Mapping, TEXT("jira")), FString(TEXT("in|passing.")));
	CHECK_EQUALS_SENSITIVE(TEXT("rb"), ValuesOf(Mapping, TEXT("rb")), FString(TEXT("alice|bob")));
	CHECK_EQUALS_SENSITIVE(TEXT("boolean"), ValuesOf(Mapping, TEXT("rnx")), FString(TEXT("true")));
	CHECK_EQUALS_SENSITIVE(TEXT("free text split on its delimiter"), ValuesOf(Mapping, TEXT("tests")), FString(TEXT("ran|the|game")));
	CHECK_EQUALS_SENSITIVE(TEXT("unregistered"), ValuesOf(Mapping, TEXT("failedvalidations")), FString(TEXT("Assets|Preflight")));
	CHECK_EQUALS_SENSITIVE(TEXT("unregistered valueless"), ValuesOf(Mapping, TEXT("code-analyzed")), FString(TEXT("true")));
	CHECK_EQUALS_SENSITIVE(TEXT("disabled definition read as unregistered"), ValuesOf(Mapping, TEXT("preflight")), FString(TEXT("skip")));
	CHECK_EQUALS_SENSITIVE(TEXT("submittool"), ValuesOf(Mapping, TEXT("submittool")), FString(TEXT("passed:SubmitTool-Test-1.0")));
	CHECK_EQUALS_SENSITIVE(TEXT("sanitised value"), ValuesOf(Mapping, TEXT("review-123")), FString(TEXT("x-y")));
	CHECK_EQUALS(TEXT("not tags"), Find(Mapping, TEXT("notatag")) == nullptr && Find(Mapping, TEXT("markdown")) == nullptr, true);
	// '@alice' and 'x?y' rewritten, the two #jira lines after the first match dropped.
	CHECK_EQUALS(TEXT("alterations counted"), Mapping.Alterations, 4);
}

GROUP_TEST_CASE("LoreAttributes", "SubmitTool::Lore::Attributes::Mapping limits, exclusions and #submittool", "[SubmitTool][Lore]")
{
	using namespace LoreAttributesTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	{
		const FLoreAttributeMapping Mapping = FLoreAttributeMapper::BuildAttributes(TEXT("Title\n#jira A, A, a\n#tests x\n#FailedValidations Assets\n#fyi bob"), MakeTags(), Version, FString(), { TEXT("#tests"), TEXT("failedvalidations") });
		CHECK_EQUALS_SENSITIVE(TEXT("duplicates dropped, case kept"), ValuesOf(Mapping, TEXT("jira")), FString(TEXT("A|a")));
		CHECK_EQUALS(TEXT("excluded by id"), Find(Mapping, TEXT("tests")) == nullptr, true);
		CHECK_EQUALS(TEXT("excluded by name"), Find(Mapping, TEXT("failedvalidations")) == nullptr, true);
		CHECK_EQUALS_SENSITIVE(TEXT("others kept"), ValuesOf(Mapping, TEXT("fyi")), FString(TEXT("bob")));
	}
	{
		const FLoreAttributeMapping Mapping = FLoreAttributeMapper::BuildAttributes(TEXT("Title\n#jira\n#rnx"), MakeTags(), Version, TEXT("st-"), {});
		CHECK_EQUALS(TEXT("an empty non-boolean tag is left out"), Find(Mapping, TEXT("st-jira")) == nullptr, true);
		CHECK_EQUALS_SENSITIVE(TEXT("prefixed"), ValuesOf(Mapping, TEXT("st-rnx")), FString(TEXT("true")));
	}
	{
		FString Values;
		for (int32 Index = 0; Index < 40; ++Index)
		{
			Values += FString::Printf(TEXT("%sV%d"), Index == 0 ? TEXT("") : TEXT(", "), Index);
		}
		const FLoreAttributeMapping Mapping = FLoreAttributeMapper::BuildAttributes(TEXT("Title\n#jira ") + Values, MakeTags(), Version, FString(), {});
		REQUIRE(Find(Mapping, TEXT("jira")) != nullptr);
		CHECK_EQUALS(TEXT("first 32 values"), Find(Mapping, TEXT("jira"))->Values.Num(), FLoreAttributeMapper::MaxValues);
		CHECK_EQUALS_SENSITIVE(TEXT("in order"), Find(Mapping, TEXT("jira"))->Values.Last(), FString(TEXT("V31")));
		CHECK_EQUALS(TEXT("8 dropped"), Mapping.Alterations, 8);
	}
	{
		FString Description = TEXT("Title");
		for (int32 Index = 0; Index < 70; ++Index)
		{
			Description += FString::Printf(TEXT("\n#tag%d"), Index);
		}
		const FLoreAttributeMapping Mapping = FLoreAttributeMapper::BuildAttributes(Description, TArray<FTagDefinition>(), Version, FString(), {});
		CHECK_EQUALS(TEXT("at most 64 attributes"), Mapping.Attributes.Num(), FLoreAttributeMapper::MaxAttributes);
		CHECK_EQUALS(TEXT("6 dropped"), Mapping.Alterations, 6);
	}
	{
		// The model keeps an older line, and attributes are written only after this version passed.
		CHECK_EQUALS_SENSITIVE(TEXT("other version"), ValuesOf(FLoreAttributeMapper::BuildAttributes(TEXT("T\n#submittool SubmitTool-Old-0.9"), {}, Version, FString(), {}), TEXT("submittool")), FString(TEXT("passed:SubmitTool-Test-1.0")));
		CHECK_EQUALS_SENSITIVE(TEXT("typed by hand"), ValuesOf(FLoreAttributeMapper::BuildAttributes(TEXT("T\n#submittool skip, more"), {}, Version, FString(), {}), TEXT("submittool")), FString(TEXT("passed:SubmitTool-Test-1.0")));
		CHECK_EQUALS_SENSITIVE(TEXT("no version known"), ValuesOf(FLoreAttributeMapper::BuildAttributes(TEXT("T\n#submittool v1"), {}, FString(), FString(), {}), TEXT("submittool")), FString(TEXT("v1")));
		CHECK_EQUALS_SENSITIVE(TEXT("absent"), ValuesOf(FLoreAttributeMapper::BuildAttributes(TEXT("T\n#rb none"), {}, Version, FString(), {}), TEXT("submittool")), FString(TEXT("<absent>")));
		CHECK_EQUALS(TEXT("no tags"), FLoreAttributeMapper::BuildAttributes(TEXT("Just a title\n\nand a body"), MakeTags(), Version, FString(), {}).Attributes.Num(), 0);
		CHECK_EQUALS_SENSITIVE(TEXT("CRLF"), ValuesOf(FLoreAttributeMapper::BuildAttributes(TEXT("T\r\n#rb none\r\n#jira X-1"), MakeTags(), Version, FString(), {}), TEXT("rb")), FString(TEXT("none")));
	}
}

GROUP_TEST_CASE("LoreAttributes", "SubmitTool::Lore::Attributes::Request bodies for both subjects", "[SubmitTool][Lore]")
{
	using namespace LoreAttributesTestHelpers;
	const TArray<FLoreAttribute> Attributes = { { TEXT("jira"), { TEXT("ABC-1"), TEXT("ABC-2") } }, { TEXT("submittool"), { TEXT("passed:v1") } } };
	CHECK_EQUALS_SENSITIVE(TEXT("revision subject"), FLoreWebApiClient::ToJson(FLoreAttributeMapper::BuildSetRequest(FLoreAttributeMapper::MakeRevisionSubject(RepositoryId, Revision()), Attributes)),
		FString::Printf(TEXT("{\"subject\":{\"revision\":{\"repositoryId\":\"%s\",\"revisionId\":\"%s\"}},\"attributes\":[{\"name\":\"jira\",\"values\":[\"ABC-1\",\"ABC-2\"]},{\"name\":\"submittool\",\"values\":[\"passed:v1\"]}]}"), RepositoryId, *Revision()));
	CHECK_EQUALS_SENSITIVE(TEXT("change request subject"), FLoreWebApiClient::ToJson(FLoreAttributeMapper::BuildListRequest(FLoreAttributeMapper::MakeChangeRequestSubject(TEXT("01a1d307-8a52-71ea-aed6-e09894e7f35e")))),
		FString(TEXT("{\"subject\":{\"changeRequest\":{\"changeRequestId\":\"01a1d307-8a52-71ea-aed6-e09894e7f35e\"}}}")));

	TArray<FLoreAttribute> Parsed;
	CHECK_EQUALS(TEXT("answer parses"), FLoreAttributeMapper::ParseAttributes(FLoreWebApiClient::ParseResponse({ true, 200, TEXT("{\"attributes\":[{\"name\":\"jira\",\"values\":[\"A\",\"B\"],\"writerUserId\":\"u\",\"writeTime\":\"2026-11-23T17:36:58.804Z\"}]}") }).Json, Parsed), true);
	CHECK_EQUALS(TEXT("one attribute"), Parsed.Num() == 1 && Parsed[0].Name == TEXT("jira") && Parsed[0].Values.Num() == 2, true);
	CHECK_EQUALS(TEXT("empty answer"), FLoreAttributeMapper::ParseAttributes(FLoreWebApiClient::ParseResponse({ true, 200, TEXT("{}") }).Json, Parsed) && Parsed.IsEmpty(), true);
}

GROUP_TEST_CASE("LoreAttributes", "SubmitTool::Lore::Attributes::Answers as the server gives them", "[SubmitTool][Lore]")
{
	using namespace LoreAttributesTestHelpers;
	// Bodies recorded 2026-11-23 from SetAttributes, ListAttributes and refused SetAttributes; ids replaced.
	TArray<FLoreAttribute> Parsed;
	const FLoreWebApiResult Set = FLoreWebApiClient::ParseResponse({ true, 200, TEXT("{\"attributes\":[{\"name\":\"submittool-probe\",\"values\":[\"a\",\"b\",\"passed:SubmitTool-Probe-1.0\"],\"writerUserId\":\"01930000000000000000000000000001\",\"writeTime\":\"2026-11-23T17:36:58.804Z\"}]}") });
	CHECK_EQUALS(TEXT("set: success"), Set.IsSuccess(), true);
	CHECK_EQUALS(TEXT("set: parses"), FLoreAttributeMapper::ParseAttributes(Set.Json, Parsed), true);
	REQUIRE(Parsed.Num() == 1);
	CHECK_EQUALS_SENSITIVE(TEXT("set: name"), Parsed[0].Name, FString(TEXT("submittool-probe")));
	CHECK_EQUALS_SENSITIVE(TEXT("set: values"), FString::Join(Parsed[0].Values, TEXT("|")), FString(TEXT("a|b|passed:SubmitTool-Probe-1.0")));
	CHECK_EQUALS(TEXT("list of none"), FLoreAttributeMapper::ParseAttributes(FLoreWebApiClient::ParseResponse({ true, 200, TEXT("{}") }).Json, Parsed) && Parsed.IsEmpty(), true);

	struct FRefusal
	{
		int32 Status;
		const TCHAR* Body;
		const TCHAR* Code;
	};
	const FRefusal Refusals[] = {
		{ 400, TEXT("{\"code\":\"invalid_argument\",\"message\":\"ATTRIBUTE name must be 1 to 128 characters of [A-Za-z0-9._-]\"}"), TEXT("invalid_argument") },
		{ 400, TEXT("{\"code\":\"invalid_argument\",\"message\":\"ATTRIBUTE value must be 1 to 256 characters of [A-Za-z0-9._:/=-]\"}"), TEXT("invalid_argument") },
		{ 400, TEXT("{\"code\":\"invalid_argument\",\"message\":\"revision_id is not a full lowercase revision id\"}"), TEXT("invalid_argument") },
		{ 404, TEXT("{\"code\":\"not_found\",\"message\":\"Change Request does not exist\"}"), TEXT("not_found") },
	};
	for (const FRefusal& Refusal : Refusals)
	{
		const FLoreWebApiResult Refused = FLoreWebApiClient::ParseResponse({ true, Refusal.Status, Refusal.Body });
		CHECK_EQUALS_SENSITIVE(Refusal.Body, Refused.Error.Code, FString(Refusal.Code));
		CHECK_EQUALS(Refusal.Body, Refused.Error.Message.IsEmpty(), false);
		float Delay = 0.f;
		CHECK_EQUALS(Refusal.Body, FLoreAttributeService::ClassifyFailure(Refused, Delay) == FLoreAttributeService::ERetry::None, true);
	}
}

GROUP_TEST_CASE("LoreAttributes", "SubmitTool::Lore::Attributes::RetryInfo and retry decisions", "[SubmitTool][Lore]")
{
	using namespace LoreAttributesTestHelpers;
	const FLoreWebApiResult Limited = FLoreWebApiClient::ParseResponse({ true, 429, RateLimitedBody(TEXT("3.500s")) });
	CHECK_EQUALS_SENSITIVE(TEXT("code"), Limited.Error.Code, FString(TEXT("resource_exhausted")));
	CHECK_EQUALS_SENSITIVE(TEXT("ErrorInfo after RetryInfo"), Limited.Error.Reason, FString(TEXT("RATE_LIMITED")));
	CHECK_EQUALS(TEXT("delay"), Limited.Error.RetryDelaySeconds, 3.5f);
	CHECK_EQUALS(TEXT("whole seconds"), FLoreWebApiClient::ParseDurationSeconds(TEXT("2s")), 2.f);
	CHECK_EQUALS(TEXT("no unit"), FLoreWebApiClient::ParseDurationSeconds(TEXT("2")), 0.f);
	CHECK_EQUALS(TEXT("not a number"), FLoreWebApiClient::ParseDurationSeconds(TEXT("soon")), 0.f);

	float Delay = -1.f;
	CHECK(FLoreAttributeService::ClassifyFailure(Limited, Delay) == FLoreAttributeService::ERetry::AfterDelay);
	CHECK_EQUALS(TEXT("server delay"), Delay, 3.5f);
	CHECK(FLoreAttributeService::ClassifyFailure(FLoreWebApiClient::ParseResponse({ true, 429, RateLimitedBody(TEXT("60s")) }), Delay) == FLoreAttributeService::ERetry::AfterDelay);
	CHECK_EQUALS(TEXT("clamped high"), Delay, FLoreAttributeService::MaxRetryDelaySeconds);
	CHECK(FLoreAttributeService::ClassifyFailure(FLoreWebApiClient::ParseResponse({ true, 429, RateLimitedBody(TEXT("0.1s")) }), Delay) == FLoreAttributeService::ERetry::AfterDelay);
	CHECK_EQUALS(TEXT("clamped low"), Delay, FLoreAttributeService::MinRetryDelaySeconds);
	CHECK(FLoreAttributeService::ClassifyFailure(FLoreWebApiClient::ParseResponse({ true, 429, ErrorBody(TEXT("resource_exhausted"), TEXT("busy")) }), Delay) == FLoreAttributeService::ERetry::AfterDelay);
	CHECK_EQUALS(TEXT("default delay"), Delay, FLoreAttributeService::DefaultRetryDelaySeconds);
	CHECK(FLoreAttributeService::ClassifyFailure(FLoreWebApiClient::ParseResponse({ true, 409, ErrorBody(TEXT("aborted"), TEXT("changed")) }), Delay) == FLoreAttributeService::ERetry::Now);
	CHECK(FLoreAttributeService::ClassifyFailure(FLoreWebApiClient::ParseResponse({ true, 503, ErrorBody(TEXT("unavailable"), TEXT("down")) }), Delay) == FLoreAttributeService::ERetry::AfterDelay);
	CHECK(FLoreAttributeService::ClassifyFailure(FLoreWebApiClient::ParseResponse({ false, 0, FString() }), Delay) == FLoreAttributeService::ERetry::AfterDelay);
	for (const TCHAR* Code : { TEXT("failed_precondition"), TEXT("invalid_argument"), TEXT("permission_denied"), TEXT("unauthenticated"), TEXT("not_found"), TEXT("unimplemented") })
	{
		CHECK_EQUALS(Code, FLoreAttributeService::ClassifyFailure(FLoreWebApiClient::ParseResponse({ true, 400, ErrorBody(Code, TEXT("no")) }), Delay) == FLoreAttributeService::ERetry::None, true);
	}
	CHECK_EQUALS(TEXT("phase bound"), FLoreAttributeService::GetMaxDurationSeconds(30.f, 3, 1), 30.0 * 4 + 10.0 * 2 + 10.0);
	CHECK_EQUALS(TEXT("phase bound, two subjects, default timeout"), FLoreAttributeService::GetMaxDurationSeconds(0.f, 1, 2), 120.0 * 3 + 10.0);
}

GROUP_TEST_CASE("LoreAttributes", "SubmitTool::Lore::Attributes::The service writes each subject once and retries what can pass", "[SubmitTool][Lore]")
{
	using namespace LoreAttributesTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	const FString Description = FString(TEXT("Title\n#jira ABC-1\n#submittool ")) + Version;
	{
		FServiceFixture Fixture;
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Make();
		Fixture.Write(Revision().ToUpper(), FString(), Description);
		REQUIRE(Fixture.Transport->Calls.Num() == 1);
		CHECK_EQUALS_SENSITIVE(TEXT("success: SetAttributes"), Fixture.Transport->Method(0), FString(TEXT("SetAttributes")));
		CHECK_EQUALS_SENSITIVE(TEXT("success: token"), Fixture.Transport->Calls[0].Token, FString(TEXT("test-token")));
		CHECK_EQUALS_SENSITIVE(TEXT("success: repository"), Fixture.SubjectField(0, TEXT("revision"), TEXT("repositoryId")), FString(RepositoryId));
		CHECK_EQUALS_SENSITIVE(TEXT("success: lower-case revision"), Fixture.SubjectField(0, TEXT("revision"), TEXT("revisionId")), Revision());
		CHECK_EQUALS(TEXT("success: one completion"), Fixture.Completions, 1);
		CHECK_EQUALS(TEXT("success: written"), Fixture.Outcome.IsSuccess() && Fixture.Outcome.Revision.bWritten, true);
		CHECK_EQUALS(TEXT("success: count"), Fixture.Outcome.NumAttributes, 2);
		CHECK_EQUALS(TEXT("success: no change request"), Fixture.Outcome.ChangeRequest.IsRequested(), false);
		CHECK_EQUALS(TEXT("success: idle"), Fixture.Service->IsRequestRunning(), false);
	}
	{
		FServiceFixture Fixture;
		Fixture.Transport->Queue(429, RateLimitedBody(TEXT("1s")));
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Make();
		Fixture.Write(Revision(), FString(), Description);
		CHECK_EQUALS(TEXT("rate limited: waits"), Fixture.Transport->Calls.Num() == 1 && Fixture.Completions == 0 && Fixture.Service->IsRequestRunning(), true);
		FireRetry();
		CHECK_EQUALS(TEXT("rate limited: retried"), Fixture.Transport->Calls.Num(), 2);
		CHECK_EQUALS(TEXT("rate limited: written"), Fixture.Completions == 1 && Fixture.Outcome.IsSuccess(), true);
	}
	{
		FServiceFixture Fixture;
		Fixture.Transport->Queue(409, ErrorBody(TEXT("aborted"), TEXT("changed")));
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Make();
		Fixture.Write(Revision(), FString(), Description);
		CHECK_EQUALS(TEXT("aborted: retried at once"), Fixture.Transport->Calls.Num() == 2 && Fixture.Outcome.IsSuccess(), true);
	}
	{
		FServiceFixture Fixture;
		for (int32 Index = 0; Index < 4; ++Index)
		{
			Fixture.Transport->Queue(503, ErrorBody(TEXT("unavailable"), TEXT("Lore is down")));
		}
		Fixture.Make();
		Fixture.Write(Revision(), FString(), Description);
		FireRetry();
		FireRetry();
		FireRetry();
		CHECK_EQUALS(TEXT("unavailable: AttributeMaxAttempts requests"), Fixture.Transport->Calls.Num(), 3);
		CHECK_EQUALS(TEXT("unavailable: failed once"), Fixture.Completions == 1 && !Fixture.Outcome.IsSuccess(), true);
		CHECK_EQUALS(TEXT("unavailable: server text"), Fixture.Outcome.Revision.Error.Contains(TEXT("Lore is down")), true);
	}
	{
		FServiceFixture Fixture;
		Fixture.Transport->Queue(400, ErrorBody(TEXT("failed_precondition"), TEXT("ATTRIBUTEs aren't available here yet")));
		Fixture.Make();
		Fixture.Write(Revision(), FString(), Description);
		CHECK_EQUALS(TEXT("failed_precondition: one call"), Fixture.Transport->Calls.Num(), 1);
		CHECK_EQUALS(TEXT("failed_precondition: reported"), Fixture.Completions == 1 && Fixture.Outcome.Revision.Error.Contains(TEXT("failed_precondition")), true);
	}
	{
		FServiceFixture Fixture;
		Fixture.Parameters.LoreParameters.AttributeMaxAttempts = 1;
		Fixture.Make();
		Fixture.Write(Revision(), FString(), Description);
		CHECK_EQUALS(TEXT("no answer: one attempt allowed"), Fixture.Transport->Calls.Num(), 1);
		CHECK_EQUALS(TEXT("no answer: reported"), Fixture.Completions == 1 && Fixture.Outcome.Revision.Error.Contains(TEXT("no answer")), true);
	}
	{
		FServiceFixture Fixture;
		Fixture.Access->Access.Token.Reset();
		Fixture.Access->Access.Error = TEXT("no Lore access token for this repository");
		Fixture.Make();
		Fixture.Write(Revision(), FString(), Description);
		CHECK_EQUALS(TEXT("no token: nothing sent"), Fixture.Transport->Calls.Num(), 0);
		CHECK_EQUALS(TEXT("no token: reported"), Fixture.Completions == 1 && Fixture.Outcome.Revision.Error.Contains(TEXT("no Lore access token")), true);
	}
	{
		FServiceFixture Fixture;
		Fixture.Transport->bDefer = true;
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Make();
		Fixture.Write(Revision(), FString(), Description);
		CHECK_EQUALS(TEXT("cancel: in flight"), Fixture.Service->IsRequestRunning(), true);
		Fixture.Service->CancelOperations();
		CHECK_EQUALS(TEXT("cancel: answered once"), Fixture.Completions, 1);
		CHECK_EQUALS(TEXT("cancel: not written"), Fixture.Outcome.Revision.Error.Contains(TEXT("cancelled")), true);
		CHECK_EQUALS(TEXT("cancel: late answer dropped"), Fixture.Transport->CompleteNext(), false);
		CHECK_EQUALS(TEXT("cancel: still once"), Fixture.Completions, 1);
	}
	{
		FServiceFixture Fixture;
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Make();
		Fixture.Write(Revision(), TEXT("01a1d307-8a52-71ea-aed6-e09894e7f35e"), Description);
		CHECK_EQUALS(TEXT("both: two calls"), Fixture.Transport->Calls.Num(), 2);
		CHECK_EQUALS_SENSITIVE(TEXT("both: revision first"), Fixture.SubjectField(0, TEXT("revision"), TEXT("revisionId")), Revision());
		CHECK_EQUALS_SENSITIVE(TEXT("both: then the change request"), Fixture.SubjectField(1, TEXT("changeRequest"), TEXT("changeRequestId")), FString(TEXT("01a1d307-8a52-71ea-aed6-e09894e7f35e")));
		CHECK_EQUALS(TEXT("both: written"), Fixture.Outcome.IsSuccess() && Fixture.Outcome.ChangeRequest.bWritten, true);
	}
	{
		FServiceFixture Fixture;
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Make();
		Fixture.Write(TEXT("abc"), TEXT("cr-id"), Description);
		CHECK_EQUALS(TEXT("bad revision: only the change request is sent"), Fixture.Transport->Calls.Num() == 1 && !Fixture.SubjectField(0, TEXT("changeRequest"), TEXT("changeRequestId")).IsEmpty(), true);
		CHECK_EQUALS(TEXT("bad revision: reported"), Fixture.Outcome.Revision.Error.Contains(TEXT("not a full revision id")) && !Fixture.Outcome.IsSuccess(), true);
	}
}

GROUP_TEST_CASE("LoreAttributes", "SubmitTool::Lore::Attributes::Nothing is sent when off, without a subject or without tags", "[SubmitTool][Lore]")
{
	using namespace LoreAttributesTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	const auto Run = [](TFunction<void(FSubmitToolParameters&)> InSetup, const FString& InRevision, const FString& InDescription)
	{
		FServiceFixture Fixture;
		InSetup(Fixture.Parameters);
		Fixture.Make();
		Fixture.Write(InRevision, FString(), InDescription);
		return Fixture.Transport->Calls.IsEmpty() && Fixture.Completions == 1 && !Fixture.Outcome.bAttempted;
	};
	const FString Description = TEXT("Title\n#jira ABC-1");
	CHECK_EQUALS(TEXT("off"), Run([](FSubmitToolParameters& P) { P.LoreParameters.bWriteTagAttributes = false; }, Revision(), Description), true);
	CHECK_EQUALS(TEXT("no URL"), Run([](FSubmitToolParameters& P) { P.LoreParameters.WebApiUrl.Reset(); }, Revision(), Description), true);
	CHECK_EQUALS(TEXT("no repository"), Run([](FSubmitToolParameters& P) { P.LoreParameters.RepositoryId.Reset(); }, Revision(), Description), true);
	CHECK_EQUALS(TEXT("no subject"), Run([](FSubmitToolParameters&) {}, FString(), Description), true);
	CHECK_EQUALS(TEXT("no tags"), Run([](FSubmitToolParameters&) {}, Revision(), TEXT("Title only")), true);
}

GROUP_TEST_CASE("LoreAttributes", "SubmitTool::Lore::Attributes::The change request carries submittool only when its head was validated", "[SubmitTool][Lore]")
{
	using namespace LoreAttributesTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	{
		TArray<FLoreAttribute> Attributes = { { TEXT("jira"), { TEXT("ABC-1") } }, { TEXT("submittool"), { TEXT("passed:old") } } };
		CHECK_EQUALS(TEXT("passed: set"), FLoreAttributeMapper::SetSubmitToolAttribute(Attributes, true, Version, FString(), {}), true);
		REQUIRE(Attributes.Num() == 2);
		CHECK_EQUALS_SENSITIVE(TEXT("passed: replaced, not added"), Attributes[1].Values[0], FString(TEXT("passed:")) + Version);
		CHECK_EQUALS(TEXT("not passed: set"), FLoreAttributeMapper::SetSubmitToolAttribute(Attributes, false, Version, FString(), {}), true);
		CHECK_EQUALS(TEXT("not passed: dropped"), Attributes.Num() == 1 && Attributes[0].Name == TEXT("jira"), true);
		TArray<FLoreAttribute> Prefixed;
		FLoreAttributeMapper::SetSubmitToolAttribute(Prefixed, true, Version, TEXT("st."), {});
		CHECK_EQUALS_SENSITIVE(TEXT("prefixed name"), Prefixed.Num() == 1 ? Prefixed[0].Name : FString(), FString(TEXT("st.submittool")));
		TArray<FLoreAttribute> Excluded;
		CHECK_EQUALS(TEXT("excluded: refused"), FLoreAttributeMapper::SetSubmitToolAttribute(Excluded, true, Version, FString(), { TEXT("#submittool") }), false);
		CHECK_EQUALS(TEXT("excluded: unchanged"), Excluded.IsEmpty(), true);
		TArray<FLoreAttribute> Full;
		for (int32 Index = 0; Index < FLoreAttributeMapper::MaxAttributes; ++Index)
		{
			Full.Add({ FString::Printf(TEXT("tag%d"), Index), { TEXT("true") } });
		}
		FLoreAttributeMapper::SetSubmitToolAttribute(Full, true, Version, FString(), {});
		CHECK_EQUALS(TEXT("full: still at the limit"), Full.Num(), FLoreAttributeMapper::MaxAttributes);
		CHECK_EQUALS_SENSITIVE(TEXT("full: submittool kept"), Full.Last().Name, FString(TEXT("submittool")));
	}
	{
		const TSharedRef<FJsonObject> Remove = FLoreAttributeMapper::BuildRemoveRequest(FLoreAttributeMapper::MakeChangeRequestSubject(TEXT("cr-id")), { TEXT("submittool") });
		const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
		CHECK_EQUALS(TEXT("remove: names"), Remove->TryGetArrayField(TEXT("names"), Names) && Names->Num() == 1 && (*Names)[0]->AsString() == TEXT("submittool"), true);
		CHECK_EQUALS(TEXT("remove: subject"), Remove->HasField(TEXT("subject")), true);
	}

	const FString Description = FString(TEXT("Title\n#jira ABC-1\n#submittool ")) + Version;
	const FString ChangeRequest = TEXT("01a1d307-8a52-71ea-aed6-e09894e7f35e");
	{
		FServiceFixture Fixture;
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Make();
		Fixture.Write(Revision(), ChangeRequest, TEXT("Title\n#jira ABC-1"), true);
		REQUIRE(Fixture.Transport->Calls.Num() == 2);
		TArray<FLoreAttribute> Sent;
		FLoreAttributeMapper::ParseAttributes(Fixture.Transport->Calls[1].Json, Sent);
		const FLoreAttribute* SubmitTool = Sent.FindByPredicate([](const FLoreAttribute& InAttribute) { return InAttribute.Name == TEXT("submittool"); });
		CHECK_EQUALS(TEXT("validated: submittool on the change request"), SubmitTool != nullptr && !SubmitTool->Values.IsEmpty() && SubmitTool->Values[0].StartsWith(TEXT("passed:")), true);
		TArray<FLoreAttribute> OnRevision;
		FLoreAttributeMapper::ParseAttributes(Fixture.Transport->Calls[0].Json, OnRevision);
		CHECK_EQUALS(TEXT("validated: the revision keeps the message's tags"), OnRevision.Num(), 1);
		CHECK_EQUALS(TEXT("validated: written"), Fixture.Outcome.IsSuccess(), true);
	}
	{
		FServiceFixture Fixture;
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Make();
		Fixture.Write(Revision(), ChangeRequest, Description, false);
		REQUIRE(Fixture.Transport->Calls.Num() == 3);
		CHECK_EQUALS(TEXT("not validated: set, set, remove"), Fixture.Transport->Method(0) == TEXT("SetAttributes") && Fixture.Transport->Method(1) == TEXT("SetAttributes") && Fixture.Transport->Method(2) == TEXT("RemoveAttributes"), true);
		TArray<FLoreAttribute> OnChangeRequest;
		FLoreAttributeMapper::ParseAttributes(Fixture.Transport->Calls[1].Json, OnChangeRequest);
		CHECK_EQUALS(TEXT("not validated: no submittool set"), OnChangeRequest.ContainsByPredicate([](const FLoreAttribute& InAttribute) { return InAttribute.Name == TEXT("submittool"); }), false);
		CHECK_EQUALS_SENSITIVE(TEXT("not validated: removed from the change request"), Fixture.SubjectField(2, TEXT("changeRequest"), TEXT("changeRequestId")), ChangeRequest);
		const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
		CHECK_EQUALS(TEXT("not validated: removes submittool"), Fixture.Transport->Calls[2].Json.IsValid() && Fixture.Transport->Calls[2].Json->TryGetArrayField(TEXT("names"), Names)
			&& Names->Num() == 1 && (*Names)[0]->AsString() == TEXT("submittool"), true);
		CHECK_EQUALS(TEXT("not validated: written"), Fixture.Outcome.IsSuccess() && Fixture.Outcome.ChangeRequest.bWritten, true);
	}
	{
		FServiceFixture Fixture;
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Transport->Queue(400, ErrorBody(TEXT("invalid_argument"), TEXT("bad tag")));
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Make();
		Fixture.Write(Revision(), ChangeRequest, Description, false);
		CHECK_EQUALS(TEXT("failed set: the removal still runs"), Fixture.Transport->Calls.Num() == 3 && Fixture.Transport->Method(2) == TEXT("RemoveAttributes"), true);
		CHECK_EQUALS(TEXT("failed set: change request not written"), !Fixture.Outcome.ChangeRequest.bWritten && Fixture.Outcome.ChangeRequest.Error.Contains(TEXT("bad tag")), true);
	}
	{
		FServiceFixture Fixture;
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Transport->Queue(400, ErrorBody(TEXT("invalid_argument"), TEXT("no")));
		Fixture.Make();
		Fixture.Write(Revision(), ChangeRequest, Description, false);
		CHECK_EQUALS(TEXT("failed removal: tried once"), Fixture.Transport->Calls.Num(), 3);
		CHECK_EQUALS(TEXT("failed removal: change request not written"), !Fixture.Outcome.ChangeRequest.bWritten && !Fixture.Outcome.ChangeRequest.Error.IsEmpty(), true);
		CHECK_EQUALS(TEXT("failed removal: revision written"), Fixture.Outcome.Revision.bWritten, true);
	}
	{
		// The change request alone, without a tag: only the removal is sent.
		FServiceFixture Fixture;
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Make();
		Fixture.Write(FString(), ChangeRequest, TEXT("Title only"), false);
		CHECK_EQUALS(TEXT("no tags: one removal"), Fixture.Transport->Calls.Num() == 1 && Fixture.Transport->Method(0) == TEXT("RemoveAttributes"), true);
		CHECK_EQUALS(TEXT("no tags: written"), Fixture.Outcome.IsSuccess(), true);
	}
	{
		FServiceFixture Fixture;
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Make();
		Fixture.Write(Revision(), ChangeRequest, Description, false, true);
		CHECK_EQUALS(TEXT("marker only: revision set, change request removal"), Fixture.Transport->Calls.Num() == 2 && Fixture.Transport->Method(0) == TEXT("SetAttributes")
			&& Fixture.Transport->Method(1) == TEXT("RemoveAttributes"), true);
		CHECK_EQUALS_SENSITIVE(TEXT("marker only: removed from the change request"), Fixture.SubjectField(1, TEXT("changeRequest"), TEXT("changeRequestId")), ChangeRequest);
		CHECK_EQUALS(TEXT("marker only: written"), Fixture.Outcome.IsSuccess() && Fixture.Outcome.ChangeRequest.bWritten, true);
	}
	{
		FServiceFixture Fixture;
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Make();
		Fixture.Write(Revision(), ChangeRequest, Description, true, true);
		CHECK_EQUALS(TEXT("marker only, validated: only the revision"), Fixture.Transport->Calls.Num() == 1 && Fixture.Transport->Method(0) == TEXT("SetAttributes")
			&& !Fixture.SubjectField(0, TEXT("revision"), TEXT("revisionId")).IsEmpty(), true);
		CHECK_EQUALS(TEXT("marker only, validated: change request not asked for"), Fixture.Outcome.IsSuccess() && !Fixture.Outcome.ChangeRequest.IsRequested(), true);
	}
}

namespace LoreAttributesTestHelpers
{
	// A changelist service with no workspace root, the fake review service and an attribute service over
	// a fake transport, so the steps after a commit can be driven directly.
	struct FSubmitStepFixture
	{
		FSubmitStepFixture()
			: Parameters(MakeParameters())
		{
			FCommandLine::Set(TEXT(""));
			Provider = MakeShared<FSubmitToolServiceProvider>();
			Review = MakeShared<LoreTestFakes::FFakeReviewService>();
			Review->Outcome.bSucceeded = true;
			Review->Outcome.BackendId = TEXT("01a1d307-8a52-71ea-aed6-e09894e7f35e");
			Provider->RegisterService<IReviewService>(Review.ToSharedRef());
			Attributes = MakeShared<FLoreAttributeService>(Parameters, Transport, FFakeLoreWebApiAccess::MakeResolver(FFakeLoreWebApiAccess::Make(TEXT("test-user"), {})));
			Provider->RegisterService<FLoreAttributeService>(Attributes.ToSharedRef());
			Changelist = MakeShared<FLoreChangelistService>(Parameters, FString(), Provider, ReadyCallback, RefreshCallback);
			Changelist->SetCLDescription(TEXT("Title\n#jira ABC-1"));
		}

		static FLoreSubmitResult Pushed()
		{
			FLoreSubmitResult Result;
			Result.bCommitted = true;
			Result.bPushed = true;
			Result.Revision = Revision();
			Result.RevisionNumber = 42;
			return Result;
		}

		FString SubjectKind(int32 InIndex) const
		{
			const TSharedPtr<FJsonObject>& Json = Transport->Calls.IsValidIndex(InIndex) ? Transport->Calls[InIndex].Json : nullptr;
			const TSharedPtr<FJsonObject>* Subject = nullptr;
			if (Json.IsValid() && Json->TryGetObjectField(TEXT("subject"), Subject))
			{
				return (*Subject)->HasField(TEXT("revision")) ? TEXT("revision") : TEXT("changeRequest");
			}
			return FString();
		}

		FString ChangeRequestId(int32 InIndex) const
		{
			FString Id;
			const TSharedPtr<FJsonObject>& Json = Transport->Calls.IsValidIndex(InIndex) ? Transport->Calls[InIndex].Json : nullptr;
			const TSharedPtr<FJsonObject>* Subject = nullptr;
			const TSharedPtr<FJsonObject>* ChangeRequest = nullptr;
			if (Json.IsValid() && Json->TryGetObjectField(TEXT("subject"), Subject) && (*Subject)->TryGetObjectField(TEXT("changeRequest"), ChangeRequest))
			{
				(*ChangeRequest)->TryGetStringField(TEXT("changeRequestId"), Id);
			}
			return Id;
		}

		FSubmitToolParameters Parameters;
		FOnChangeListReadyDelegate ReadyCallback;
		FOnChangelistRefreshDelegate RefreshCallback;
		TSharedRef<FFakeLoreWebApiTransport> Transport = MakeShared<FFakeLoreWebApiTransport>();
		TSharedPtr<FSubmitToolServiceProvider> Provider;
		TSharedPtr<LoreTestFakes::FFakeReviewService> Review;
		TSharedPtr<FLoreAttributeService> Attributes;
		TSharedPtr<FLoreChangelistService> Changelist;
	};
}

GROUP_TEST_CASE("LoreAttributes", "SubmitTool::Lore::Attributes::After which commit and push the changelist service writes", "[SubmitTool][Lore]")
{
	using namespace LoreAttributesTestHelpers;
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	{
		FSubmitStepFixture Fixture;
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Changelist->OnCommitAndPushFinished(FSubmitStepFixture::Pushed(), false);
		CHECK_EQUALS(TEXT("pushed: the revision"), Fixture.Transport->Calls.Num() == 1 && Fixture.SubjectKind(0) == TEXT("revision"), true);
		CHECK_EQUALS(TEXT("pushed: phase over"), Fixture.Changelist->IsAttributePhaseInFlight(), false);
	}
	{
		FSubmitStepFixture Fixture;
		Fixture.Transport->Queue(200, OkBody);
		FLoreSubmitResult Committed = FSubmitStepFixture::Pushed();
		Committed.bPushed = false;
		Fixture.Changelist->OnCommitAndPushFinished(MoveTemp(Committed), false, false);
		CHECK_EQUALS(TEXT("commit only: the unpushed revision"), Fixture.Transport->Calls.Num() == 1 && Fixture.SubjectKind(0) == TEXT("revision"), true);
	}
	{
		FSubmitStepFixture Fixture;
		FLoreSubmitResult Failed = FSubmitStepFixture::Pushed();
		Failed.bPushed = false;
		Failed.Failure = ELoreSubmitFailure::Push;
		Failed.Errors.Add(TEXT("push: rejected"));
		Fixture.Changelist->OnCommitAndPushFinished(MoveTemp(Failed), true);
		CHECK_EQUALS(TEXT("failed push: nothing"), Fixture.Transport->Calls.Num(), 0);
		CHECK_EQUALS(TEXT("failed push: no change request"), Fixture.Review->CreateCalls, 0);
	}
	{
		FSubmitStepFixture Fixture;
		Fixture.Changelist->OnCommitAndPushFinished(FSubmitStepFixture::Pushed(), false, true, true);
		CHECK_EQUALS(TEXT("GUI push of unvalidated revisions: nothing"), Fixture.Transport->Calls.Num(), 0);
	}
	{
		// The change request comes first; a failed one still gets the revision written.
		FSubmitStepFixture Fixture;
		Fixture.Review->Outcome.bSucceeded = false;
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Changelist->OnCommitAndPushFinished(FSubmitStepFixture::Pushed(), true);
		CHECK_EQUALS(TEXT("failed change request: one create"), Fixture.Review->CreateCalls, 1);
		CHECK_EQUALS(TEXT("failed change request: revision written"), Fixture.Transport->Calls.Num() == 1 && Fixture.SubjectKind(0) == TEXT("revision"), true);
	}
	{
		FSubmitStepFixture Fixture;
		Fixture.Parameters.LoreParameters.bWriteTagAttributesOnChangeRequest = true;
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Changelist->OnCommitAndPushFinished(FSubmitStepFixture::Pushed(), true);
		CHECK_EQUALS(TEXT("change request on: both"), Fixture.Transport->Calls.Num() == 2 && Fixture.SubjectKind(1) == TEXT("changeRequest"), true);
		CHECK_EQUALS_SENSITIVE(TEXT("change request on: its id"), Fixture.ChangeRequestId(1), Fixture.Review->Outcome.BackendId);
	}
	{
		// A failed write ends the phase like a successful one.
		FSubmitStepFixture Fixture;
		Fixture.Parameters.LoreParameters.AttributeMaxAttempts = 1;
		Fixture.Changelist->OnCommitAndPushFinished(FSubmitStepFixture::Pushed(), true);
		CHECK_EQUALS(TEXT("failed write: change request off for attributes, revision only"), Fixture.Transport->Calls.Num() == 1 && Fixture.SubjectKind(0) == TEXT("revision"), true);
		CHECK_EQUALS(TEXT("failed write: reported"), Fixture.Attributes->GetLastOutcome().IsSuccess(), false);
		CHECK_EQUALS(TEXT("failed write: phase over"), Fixture.Changelist->IsAttributePhaseInFlight(), false);
		CHECK_EQUALS(TEXT("failed write: no submit left in flight"), Fixture.Changelist->IsSubmitInFlight(), false);
	}
	{
		// Headless: the submit completes at the push, the attributes are their own phase.
		FSubmitStepFixture Fixture;
		Fixture.Transport->bDefer = true;
		Fixture.Transport->Queue(200, OkBody);
		Fixture.Changelist->SetCompleteSubmitAtPush(true);
		Fixture.Changelist->OnCommitAndPushFinished(FSubmitStepFixture::Pushed(), true);
		CHECK_EQUALS(TEXT("separate phase: submit complete"), Fixture.Changelist->IsSubmitInFlight(), false);
		CHECK_EQUALS(TEXT("separate phase: review done"), Fixture.Changelist->IsReviewPhaseInFlight(), false);
		CHECK_EQUALS(TEXT("separate phase: attributes in flight"), Fixture.Changelist->IsAttributePhaseInFlight(), true);
		Fixture.Transport->CompleteNext();
		CHECK_EQUALS(TEXT("separate phase: attributes done"), Fixture.Changelist->IsAttributePhaseInFlight(), false);
		CHECK_EQUALS(TEXT("separate phase: written"), Fixture.Attributes->GetLastOutcome().IsSuccess(), true);
	}
}

GROUP_TEST_CASE("LoreAttributes", "SubmitTool::Headless::result.attributes reports the write without touching the verdict", "[SubmitTool][Lore]")
{
	using namespace LoreAttributesTestHelpers;
	FLoreAttributeOutcome Outcome;
	Outcome.bAttempted = true;
	Outcome.NumAttributes = 3;
	Outcome.Alterations = 1;
	Outcome.Revision.Id = Revision();
	Outcome.Revision.Error = TEXT("SetAttributes: HTTP 400 failed_precondition: not here");
	const TSharedRef<FJsonObject> Failed = FHeadlessSubmitOutcomeMapper::BuildResultAttributes(Outcome, true);
	CHECK_EQUALS(TEXT("not succeeded"), Failed->GetBoolField(TEXT("succeeded")), false);
	CHECK_EQUALS(TEXT("count"), Failed->GetIntegerField(TEXT("count")), 3);
	CHECK_EQUALS(TEXT("alterations"), Failed->GetIntegerField(TEXT("alterations")), 1);
	CHECK_EQUALS(TEXT("timed out"), Failed->GetBoolField(TEXT("timed_out")), true);
	CHECK_EQUALS_SENSITIVE(TEXT("revision error"), Failed->GetObjectField(TEXT("revision"))->GetStringField(TEXT("error")), Outcome.Revision.Error);
	CHECK_EQUALS(TEXT("no change request"), Failed->HasField(TEXT("change_request")), false);

	Outcome.Revision.bWritten = true;
	Outcome.Revision.Error.Reset();
	const TSharedRef<FJsonObject> Written = FHeadlessSubmitOutcomeMapper::BuildResultAttributes(Outcome, false);
	CHECK_EQUALS(TEXT("succeeded"), Written->GetBoolField(TEXT("succeeded")), true);
	CHECK_EQUALS(TEXT("no timed_out"), Written->HasField(TEXT("timed_out")), false);
	CHECK_EQUALS(TEXT("no error when written"), Written->GetObjectField(TEXT("revision"))->HasField(TEXT("error")), false);

	// The verdict comes from the push alone.
	FHeadlessSubmitObservation Observation;
	Observation.bEnteredSubmitting = true;
	Observation.bSubmitDone = true;
	Observation.bSubmitSuccess = true;
	Observation.bLoreMode = true;
	Observation.bLorePushed = true;
	const FHeadlessSubmitOutcome Mapped = FHeadlessSubmitOutcomeMapper::Map(Observation);
	CHECK(Mapped.ExitCode == EValidateExitCode::Passed);
	CHECK_EQUALS_SENSITIVE(TEXT("verdict"), FString(Mapped.Verdict), FString(TEXT("SUBMITTED")));
}

#endif // WITH_LOW_LEVEL_TESTS
