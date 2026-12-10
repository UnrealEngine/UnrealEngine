// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Covers FCrowdReviewService against a fake Lore Web API transport and access lookup: request bodies,
// answer and error parsing, URL building and the create / reuse / reviewer / failure flows.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "HAL/Event.h"
#include "LoreFakes.h"
#include "Lore/CrowdReviewService.h"
#include "Lore/LoreUserDirectory.h"
#include "Lore/LoreWebApi.h"
#include "Parameters/SubmitToolParameters.h"

#include <atomic>

namespace CrowdReviewServiceTestHelpers
{
	using LoreTestFakes::FFakeLoreWebApiAccess;
	using LoreTestFakes::FFakeLoreWebApiTransport;

	const TCHAR* BaseBranch = TEXT("dev/review-base");
	const TCHAR* CompareBranch = TEXT("user.name/feature-tests");
	const TCHAR* WebApiUrl = TEXT("https://web-api.example.com/rpc");
	const TCHAR* RepositoryId = TEXT("0123456789abcdef0123456789abcdef");

	FString BaseId() { return FString::ChrN(32, TEXT('d')); }
	FString CompareId() { return FString::ChrN(32, TEXT('c')); }
	FString SelfId() { return FString::ChrN(32, TEXT('1')); }
	FString AliceId() { return FString::ChrN(32, TEXT('a')); }
	FString BobId() { return FString::ChrN(32, TEXT('b')); }

	FLoreParameters MakeParameters()
	{
		FLoreParameters Parameters;
		Parameters.ReviewBaseBranch = BaseBranch;
		Parameters.WebApiUrl = WebApiUrl;
		Parameters.RequestTimeoutSeconds = 7.f;
		Parameters.RepositoryId = RepositoryId;
		Parameters.WebHost = TEXT("review.example.com");
		Parameters.Organization = TEXT("ExampleOrg");
		Parameters.Repository = TEXT("ExampleRepo");
		Parameters.ReviewUrlTemplate = TEXT("https://{Host}/{Organization}/{Repository}/change-request/{Id}");
		Parameters.ReviewCreateUrlTemplate = TEXT("https://{Host}/{Organization}/{Repository}/change-request/new/{Base}/{Compare}");
		return Parameters;
	}

	FString ChangeRequestUuid(int32 InSequence)
	{
		return FString::Printf(TEXT("01a1d307-8a52-71ea-aed6-%012d"), InSequence);
	}

	// Field names and nesting as ListChangeRequests and CreateChangeRequest answer (recorded 2026-11-20).
	FString ChangeRequestJson(int32 InSequence, const TCHAR* InState = TEXT("CHANGE_REQUEST_STATE_OPEN"), const FString& InBaseId = BaseId(), const FString& InCompareId = CompareId(), const FString& InReviewers = FString())
	{
		const FString Reviewers = InReviewers.IsEmpty() ? FString() : FString::Printf(TEXT(", \"reviewers\": [%s]"), *InReviewers);
		return FString::Printf(TEXT("{\"id\": \"%s\", \"repositoryId\": \"%s\", \"sequence\": \"%d\", \"title\": \"Example change\", \"state\": \"%s\", ")
			TEXT("\"compare\": {\"branchId\": \"%s\", \"branchName\": \"%s\", \"headRevisionId\": \"%s\"}, ")
			TEXT("\"base\": {\"branchId\": \"%s\", \"branchName\": \"%s\", \"headRevisionId\": \"%s\"}, ")
			TEXT("\"authorUserId\": \"%s\", \"type\": \"CHANGE_REQUEST_TYPE_MERGE\", \"checks\": [], \"createTime\": \"2026-11-20T10:00:00Z\"%s}"),
			*ChangeRequestUuid(InSequence), RepositoryId, InSequence, InState,
			*InCompareId, CompareBranch, *FString::ChrN(64, TEXT('e')),
			*InBaseId, BaseBranch, *FString::ChrN(64, TEXT('f')),
			*SelfId(), *Reviewers);
	}

	FString ReviewerJson(const FString& InUserId, const TCHAR* InStatus = TEXT("REVIEWER_STATUS_PENDING"))
	{
		return FString::Printf(TEXT("{\"userId\": \"%s\", \"type\": \"REVIEWER_TYPE_OPTIONAL\", \"status\": \"%s\"}"), *InUserId, InStatus);
	}

	FString ListJson(const FString& InEntries)
	{
		return FString::Printf(TEXT("{\"changeRequests\": [%s], \"totalSize\": 1}"), *InEntries);
	}

	// The server leaves out empty fields, so an empty list is an empty object.
	const TCHAR* EmptyListJson = TEXT("{}");

	FString CreatedJson(const FString& InChangeRequest)
	{
		return FString::Printf(TEXT("{\"changeRequest\": %s}"), *InChangeRequest);
	}

	// Verbatim 409 body for a second create on the same branch pair (recorded 2026-11-20, ids replaced).
	FString ExistsJson(int32 InSequence)
	{
		return FString::Printf(TEXT("{\"code\":\"already_exists\",\"message\":\"Change request #%d is already active for this compare and base branch\",")
			TEXT("\"details\":[{\"type\":\"google.rpc.ErrorInfo\",\"debug\":{\"reason\":\"CHANGE_REQUEST_EXISTS\",\"domain\":\"lore_web\",")
			TEXT("\"metadata\":{\"change_request_id\":\"%s\",\"sequence\":\"%d\"}},\"value\":\"AAAA\"}]}"),
			InSequence, *ChangeRequestUuid(InSequence), InSequence);
	}

	FString FoundUserJson(const FString& InUserId)
	{
		return FString::Printf(TEXT("{\"users\": [{\"id\": \"%s\", \"displayName\": \"Example User\"}]}"), *InUserId);
	}

	const TCHAR* NoUserJson = TEXT("{}");

	struct FCreateCapture
	{
		bool bCalled = false;
		bool bResult = false;
		FString Error;

		OnCreateReviewComplete Delegate()
		{
			return OnCreateReviewComplete::CreateLambda([this](bool bInResult, const FString& InError)
			{
				bCalled = true;
				bResult = bInResult;
				Error = InError;
			});
		}
	};

	// A service on fakes; Parameters must outlive it.
	struct FHarness
	{
		explicit FHarness(const FLoreParameters& InParameters)
			: Transport(MakeShared<FFakeLoreWebApiTransport>())
			, Access(FFakeLoreWebApiAccess::Make(SelfId(), { { BaseBranch, BaseId() }, { CompareBranch, CompareId() } }))
			, Service(InParameters, nullptr, Transport, FFakeLoreWebApiAccess::MakeResolver(Access))
		{
		}

		TSharedRef<FFakeLoreWebApiTransport> Transport;
		TSharedRef<FFakeLoreWebApiAccess> Access;
		FCrowdReviewService Service;
	};

	TArray<FString> SortedKeys(const TSharedPtr<FJsonObject>& InObject)
	{
		TArray<FString> Keys;
		if (InObject.IsValid())
		{
			for (const auto& Pair : InObject->Values)
			{
				Keys.Add(FString(*Pair.Key));
			}
		}
		Keys.Sort();
		return Keys;
	}

	TArray<FString> ReviewerIds(const TSharedPtr<FJsonObject>& InCreateBody)
	{
		TArray<FString> Ids;
		const TArray<TSharedPtr<FJsonValue>>* Reviewers = nullptr;
		if (InCreateBody.IsValid() && InCreateBody->TryGetArrayField(TEXT("reviewers"), Reviewers))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Reviewers)
			{
				Ids.Add(Value->AsObject()->GetStringField(TEXT("userId")));
			}
		}
		return Ids;
	}

	const TCHAR* Description = TEXT("Example title line\n\nBody line one.\nBody line two.\n#rb none\n#jira none");

	// An access query that blocks its worker until released, like a LoreCore call that does not answer.
	struct FBlockedAccessQuery
	{
		FEventRef Release{ EEventMode::ManualReset };
		std::atomic<bool> bFinished = false;
		FLoreWebApiAccess Access;

		static TUniqueFunction<FLoreWebApiAccess()> MakeQuery(const TSharedRef<FBlockedAccessQuery>& InQuery)
		{
			return [InQuery]
			{
				InQuery->Release->Wait();
				FLoreWebApiAccess Result = InQuery->Access;
				InQuery->bFinished = true;
				return Result;
			};
		}

		// Lets the query return and waits for it, so no task outlives the test.
		bool Finish()
		{
			Release->Trigger();
			const double Deadline = FPlatformTime::Seconds() + 10.0;
			while (!bFinished && FPlatformTime::Seconds() < Deadline)
			{
				FPlatformProcess::Sleep(0.005f);
			}
			return bFinished;
		}
	};

	struct FAccessCapture
	{
		int32 Calls = 0;
		FLoreWebApiAccess Access;

		FOnLoreWebApiAccess Delegate()
		{
			return [this](const FLoreWebApiAccess& InAccess)
			{
				++Calls;
				Access = InAccess;
			};
		}
	};
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::Create URL encodes the branch names", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	const FLoreParameters Parameters = MakeParameters();
	FHarness Harness(Parameters);

	CHECK_EQUALS_SENSITIVE(TEXT("create url"), Harness.Service.BuildCreateReviewURL(TEXT("main"), TEXT("user.name/feature-tests")),
		FString(TEXT("https://review.example.com/ExampleOrg/ExampleRepo/change-request/new/main/user.name%2Ffeature-tests")));
	CHECK_EQUALS_SENSITIVE(TEXT("review url"), Harness.Service.BuildReviewURL(TEXT("42")), FString(TEXT("https://review.example.com/ExampleOrg/ExampleRepo/change-request/42")));
	CHECK_EQUALS_SENSITIVE(TEXT("unreserved kept"), FCrowdReviewService::EncodeUrlComponent(TEXT("Az09-._~")), FString(TEXT("Az09-._~")));
	CHECK_EQUALS_SENSITIVE(TEXT("space and slash"), FCrowdReviewService::EncodeUrlComponent(TEXT("a b/c")), FString(TEXT("a%20b%2Fc")));
	CHECK_EQUALS_SENSITIVE(TEXT("utf-8"), FCrowdReviewService::EncodeUrlComponent(TEXT("\u00E9")), FString(TEXT("%C3%A9")));
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::Description splits into title and body", "[SubmitTool][Lore]")
{
	FString Title;
	FString Body;
	FCrowdReviewService::SplitDescription(TEXT("\r\n  Title here  \r\n\r\nLine 1\r\nLine 2\r\n"), Title, Body);
	CHECK_EQUALS_SENSITIVE(TEXT("title"), Title, FString(TEXT("Title here")));
	CHECK_EQUALS_SENSITIVE(TEXT("body"), Body, FString(TEXT("Line 1\nLine 2")));

	FCrowdReviewService::SplitDescription(TEXT("Only a title"), Title, Body);
	CHECK_EQUALS_SENSITIVE(TEXT("single line title"), Title, FString(TEXT("Only a title")));
	CHECK_EQUALS(TEXT("single line body"), Body.IsEmpty(), true);

	FCrowdReviewService::SplitDescription(TEXT("   \n "), Title, Body);
	CHECK_EQUALS(TEXT("blank title"), Title.IsEmpty(), true);
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::Request bodies carry only the fields the server knows", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;

	const TSharedRef<FJsonObject> List = FCrowdReviewService::BuildListRequest(RepositoryId, BaseId(), CompareId());
	CHECK_EQUALS(TEXT("list keys"), SortedKeys(List), TArray<FString>({ TEXT("baseBranchIds"), TEXT("compareBranchIds"), TEXT("pageSize"), TEXT("repositoryId"), TEXT("states") }));
	TArray<FString> States;
	List->TryGetStringArrayField(TEXT("states"), States);
	CHECK_EQUALS(TEXT("active states, drafts included"), States, TArray<FString>({ TEXT("CHANGE_REQUEST_STATE_DRAFT"), TEXT("CHANGE_REQUEST_STATE_OPEN"), TEXT("CHANGE_REQUEST_STATE_MERGING") }));
	TArray<FString> CompareIds;
	List->TryGetStringArrayField(TEXT("compareBranchIds"), CompareIds);
	CHECK_EQUALS(TEXT("filtered by compare"), CompareIds, TArray<FString>({ CompareId() }));

	const TSharedRef<FJsonObject> Create = FCrowdReviewService::BuildCreateRequest(RepositoryId, BaseId(), CompareId(), TEXT("-starts with a dash"), TEXT("Body"), { AliceId() });
	CHECK_EQUALS(TEXT("create keys"), SortedKeys(Create), TArray<FString>({ TEXT("baseBranchId"), TEXT("compareBranchId"), TEXT("description"), TEXT("repositoryId"), TEXT("reviewers"), TEXT("title") }));
	CHECK_EQUALS_SENSITIVE(TEXT("title as given"), Create->GetStringField(TEXT("title")), FString(TEXT("-starts with a dash")));
	CHECK_EQUALS(TEXT("reviewer ids"), ReviewerIds(Create), TArray<FString>({ AliceId() }));
	CHECK_EQUALS_SENSITIVE(TEXT("optional reviewer"), Create->GetArrayField(TEXT("reviewers"))[0]->AsObject()->GetStringField(TEXT("type")), FString(TEXT("REVIEWER_TYPE_OPTIONAL")));

	const TSharedRef<FJsonObject> Bare = FCrowdReviewService::BuildCreateRequest(RepositoryId, BaseId(), CompareId(), TEXT("T"), FString(), {});
	CHECK_EQUALS(TEXT("no empty description or reviewers"), SortedKeys(Bare), TArray<FString>({ TEXT("baseBranchId"), TEXT("compareBranchId"), TEXT("repositoryId"), TEXT("title") }));

	CHECK_EQUALS(TEXT("edit keys"), SortedKeys(FCrowdReviewService::BuildEditRequest(ChangeRequestUuid(17), TEXT("T"), TEXT("B"))), TArray<FString>({ TEXT("changeRequestId"), TEXT("description"), TEXT("title") }));
	CHECK_EQUALS(TEXT("set reviewer keys"), SortedKeys(FCrowdReviewService::BuildSetReviewerRequest(ChangeRequestUuid(17), AliceId())), TArray<FString>({ TEXT("changeRequestId"), TEXT("type"), TEXT("userId") }));
	CHECK_EQUALS(TEXT("find user keys"), SortedKeys(FCrowdReviewService::BuildFindUserRequest(RepositoryId, TEXT("alice"))), TArray<FString>({ TEXT("repositoryId"), TEXT("username") }));
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::Change request answers parse", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	TArray<FCrowdChangeRequest> ChangeRequests;

	FLoreWebApiResponse Response;
	Response.bConnected = true;
	Response.Status = 200;
	Response.Body = EmptyListJson;
	FLoreWebApiResult Result = FLoreWebApiClient::ParseResponse(Response);
	CHECK_EQUALS(TEXT("empty object is a success"), Result.IsSuccess(), true);
	CHECK_EQUALS(TEXT("absent list is empty"), FCrowdReviewService::ParseListResponse(Result.Json, ChangeRequests), true);
	CHECK_EQUALS(TEXT("absent list count"), ChangeRequests.Num(), 0);

	const FString Entries = ChangeRequestJson(1039, TEXT("CHANGE_REQUEST_STATE_DRAFT"), BaseId(), CompareId(), ReviewerJson(AliceId(), TEXT("REVIEWER_STATUS_APPROVED")) + TEXT(", ") + ReviewerJson(BobId()))
		+ TEXT(", ") + ChangeRequestJson(1038, TEXT("CHANGE_REQUEST_STATE_CLOSED"))
		+ TEXT(", {\"title\": \"no id or sequence\"}");
	Response.Body = ListJson(Entries);
	Result = FLoreWebApiClient::ParseResponse(Response);
	REQUIRE(FCrowdReviewService::ParseListResponse(Result.Json, ChangeRequests));
	REQUIRE(ChangeRequests.Num() == 2);
	const FCrowdChangeRequest& Draft = ChangeRequests[0];
	CHECK_EQUALS_SENSITIVE(TEXT("id"), Draft.Id, ChangeRequestUuid(1039));
	CHECK_EQUALS(TEXT("sequence from string"), Draft.Sequence, 1039);
	CHECK_EQUALS(TEXT("draft"), Draft.State == FCrowdChangeRequest::EState::Draft, true);
	CHECK_EQUALS_SENSITIVE(TEXT("draft name"), Draft.GetStateName(), FString(TEXT("draft")));
	CHECK_EQUALS_SENSITIVE(TEXT("base id"), Draft.BaseBranchId, BaseId());
	CHECK_EQUALS_SENSITIVE(TEXT("compare name"), Draft.CompareBranch, FString(CompareBranch));
	CHECK_EQUALS_SENSITIVE(TEXT("author"), Draft.AuthorUserId, SelfId());
	REQUIRE(Draft.Reviewers.Num() == 2);
	CHECK_EQUALS(TEXT("approved"), Draft.Reviewers[0].bApproved, true);
	CHECK_EQUALS(TEXT("pending"), Draft.Reviewers[1].bApproved, false);
	CHECK_EQUALS(TEXT("has reviewer"), Draft.HasReviewer(BobId()), true);
	CHECK_EQUALS(TEXT("closed is not active"), ChangeRequests[1].IsActive(), false);

	FCrowdChangeRequest Numeric;
	TSharedPtr<FJsonObject> Object = FLoreWebApiClient::ParseResponse({ true, 200, TEXT("{\"id\": \"x\", \"sequence\": 9}") }).Json;
	CHECK_EQUALS(TEXT("numeric sequence"), FCrowdReviewService::ParseChangeRequest(Object, Numeric) && Numeric.Sequence == 9, true);
	CHECK_EQUALS(TEXT("unknown state is active"), Numeric.IsActive() && Numeric.State == FCrowdChangeRequest::EState::Active, true);
	Object = FLoreWebApiClient::ParseResponse({ true, 200, TEXT("{\"sequence\": \"9\"}") }).Json;
	CHECK_EQUALS(TEXT("no id"), FCrowdReviewService::ParseChangeRequest(Object, Numeric), false);

	CHECK_EQUALS_SENSITIVE(TEXT("found user"), FCrowdReviewService::ParseFoundUserId(FLoreWebApiClient::ParseResponse({ true, 200, FoundUserJson(AliceId()) }).Json), AliceId());
	CHECK_EQUALS(TEXT("no user"), FCrowdReviewService::ParseFoundUserId(FLoreWebApiClient::ParseResponse({ true, 200, NoUserJson }).Json).IsEmpty(), true);
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::Error answers parse", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	FLoreWebApiClient Client(MakeShared<FFakeLoreWebApiTransport>(), WebApiUrl, 7.f);

	const FLoreWebApiResult Exists = FLoreWebApiClient::ParseResponse({ true, 409, ExistsJson(1040) });
	CHECK_EQUALS(TEXT("not a success"), Exists.IsSuccess(), false);
	CHECK_EQUALS_SENSITIVE(TEXT("code"), Exists.Error.Code, FString(TEXT("already_exists")));
	CHECK_EQUALS_SENSITIVE(TEXT("reason"), Exists.Error.Reason, FString(TEXT("CHANGE_REQUEST_EXISTS")));
	FCrowdChangeRequest Existing;
	REQUIRE(FCrowdReviewService::ReadExistingChangeRequest(Exists, Existing));
	CHECK_EQUALS_SENSITIVE(TEXT("existing id"), Existing.Id, ChangeRequestUuid(1040));
	CHECK_EQUALS(TEXT("existing sequence"), Existing.Sequence, 1040);
	CHECK_EQUALS(TEXT("existing is active"), Existing.IsActive(), true);

	const FLoreWebApiResult NoMetadata = FLoreWebApiClient::ParseResponse({ true, 409, TEXT("{\"code\":\"already_exists\",\"message\":\"exists\"}") });
	CHECK_EQUALS(TEXT("no metadata, no change request"), FCrowdReviewService::ReadExistingChangeRequest(NoMetadata, Existing), false);

	const FLoreWebApiResult Unauthenticated = FLoreWebApiClient::ParseResponse({ true, 401, TEXT("{\"code\":\"unauthenticated\",\"message\":\"Bad JWT token\"}") });
	const FString UnauthenticatedText = Client.DescribeFailure(FLoreWebApiClient::CreateChangeRequest, Unauthenticated);
	CHECK_EQUALS(TEXT("status and code"), UnauthenticatedText.Contains(TEXT("HTTP 401 unauthenticated: Bad JWT token")), true);
	CHECK_EQUALS(TEXT("login hint"), UnauthenticatedText.Contains(TEXT("lore auth login")), true);

	const FString Offline = Client.DescribeFailure(FLoreWebApiClient::ListChangeRequests, FLoreWebApiClient::ParseResponse(FLoreWebApiResponse()));
	CHECK_EQUALS(TEXT("no answer"), Offline.Contains(TEXT("no answer from https://web-api.example.com/rpc/")), true);

	const FLoreWebApiResult Gateway = FLoreWebApiClient::ParseResponse({ true, 502, TEXT("<html>Bad gateway</html>") });
	CHECK_EQUALS(TEXT("not json"), Gateway.Json.IsValid(), false);
	CHECK_EQUALS(TEXT("raw body shown"), Client.DescribeFailure(FLoreWebApiClient::ListChangeRequests, Gateway).Contains(TEXT("HTTP 502, unexpected answer: <html>Bad gateway</html>")), true);
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::Active change request lookup is per branch pair", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	TArray<FCrowdChangeRequest> ChangeRequests;
	const FString OtherBase = FString::ChrN(32, TEXT('9'));
	const FString Entries = ChangeRequestJson(5, TEXT("CHANGE_REQUEST_STATE_OPEN"), OtherBase)
		+ TEXT(", ") + ChangeRequestJson(6, TEXT("CHANGE_REQUEST_STATE_MERGED"))
		+ TEXT(", ") + ChangeRequestJson(7, TEXT("CHANGE_REQUEST_STATE_DRAFT"));
	REQUIRE(FCrowdReviewService::ParseListResponse(FLoreWebApiClient::ParseResponse({ true, 200, ListJson(Entries) }).Json, ChangeRequests));

	const FCrowdChangeRequest* Found = FCrowdReviewService::FindActiveChangeRequest(ChangeRequests, BaseId(), CompareId());
	REQUIRE(Found != nullptr);
	CHECK_EQUALS(TEXT("draft for the base is found"), Found->Sequence, 7);
	CHECK_EQUALS(TEXT("ids compare without case"), FCrowdReviewService::FindActiveChangeRequest(ChangeRequests, BaseId().ToUpper(), CompareId()) != nullptr, true);
	CHECK_EQUALS(TEXT("other compare not found"), FCrowdReviewService::FindActiveChangeRequest(ChangeRequests, BaseId(), AliceId()) == nullptr, true);

	CHECK_EQUALS(TEXT("user id"), FCrowdReviewService::IsUserId(AliceId()), true);
	CHECK_EQUALS(TEXT("login"), FCrowdReviewService::IsUserId(TEXT("alice")), false);
	CHECK_EQUALS_SENSITIVE(TEXT("reviewer decoration"), FCrowdReviewService::NormalizeReviewer(TEXT("  @alice ")), FString(TEXT("alice")));
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::Creates a change request", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	const FLoreParameters Parameters = MakeParameters();
	FHarness Harness(Parameters);
	FFakeLoreWebApiTransport& Transport = *Harness.Transport;

	Transport.Queue(200, EmptyListJson);
	Transport.Queue(200, CreatedJson(ChangeRequestJson(1040)));

	FCreateCapture Capture;
	Harness.Service.CreateReviewFor(CompareBranch, Description, {}, Capture.Delegate());

	CHECK_EQUALS(TEXT("completed"), Capture.bCalled, true);
	CHECK_EQUALS(TEXT("succeeded"), Capture.bResult, true);
	REQUIRE(Harness.Access->Requests.Num() == 1);
	CHECK_EQUALS(TEXT("ids of both branches asked"), Harness.Access->Requests[0], TArray<FString>({ CompareBranch, BaseBranch }));
	CHECK_EQUALS(TEXT("list then create"), Transport.Methods(), TArray<FString>({ TEXT("ListChangeRequests"), TEXT("CreateChangeRequest") }));
	REQUIRE(Transport.Calls.Num() == 2);
	CHECK_EQUALS_SENSITIVE(TEXT("url"), Transport.Urls[1], FString(TEXT("https://web-api.example.com/rpc/lore_web.changerequest.v1.ChangeRequestService/CreateChangeRequest")));
	CHECK_EQUALS_SENSITIVE(TEXT("token"), Transport.Calls[1].Token, FString(TEXT("test-token")));
	CHECK_EQUALS(TEXT("timeout"), Transport.Timeouts[1], 7.f);
	CHECK_EQUALS_SENSITIVE(TEXT("repository"), Transport.StringField(1, TEXT("repositoryId")), FString(RepositoryId));
	CHECK_EQUALS_SENSITIVE(TEXT("base id"), Transport.StringField(1, TEXT("baseBranchId")), BaseId());
	CHECK_EQUALS_SENSITIVE(TEXT("compare id"), Transport.StringField(1, TEXT("compareBranchId")), CompareId());
	CHECK_EQUALS_SENSITIVE(TEXT("title is the first line"), Transport.StringField(1, TEXT("title")), FString(TEXT("Example title line")));
	CHECK_EQUALS_SENSITIVE(TEXT("body is the rest"), Transport.StringField(1, TEXT("description")), FString(TEXT("Body line one.\nBody line two.\n#rb none\n#jira none")));
	CHECK_EQUALS(TEXT("no reviewers"), Transport.Calls[1].Json->HasField(TEXT("reviewers")), false);

	const FReviewOutcome Outcome = Harness.Service.GetLastOutcome();
	CHECK_EQUALS(TEXT("attempted"), Outcome.bAttempted, true);
	CHECK_EQUALS(TEXT("outcome succeeded"), Outcome.bSucceeded, true);
	CHECK_EQUALS(TEXT("not reused"), Outcome.bReused, false);
	CHECK_EQUALS_SENSITIVE(TEXT("id"), Outcome.Id, FString(TEXT("1040")));
	CHECK_EQUALS_SENSITIVE(TEXT("backend id"), Outcome.BackendId, ChangeRequestUuid(1040));
	CHECK_EQUALS_SENSITIVE(TEXT("review url"), Outcome.Url, FString(TEXT("https://review.example.com/ExampleOrg/ExampleRepo/change-request/1040")));
	CHECK_EQUALS(TEXT("no fallback on success"), Outcome.FallbackCreateUrl.IsEmpty(), true);
	FString BranchUrl;
	FString BranchId;
	CHECK_EQUALS(TEXT("created for the pushed branch"), Harness.Service.GetReviewForBranch(CompareBranch, BranchUrl, BranchId) && BranchUrl == Outcome.Url, true);
	CHECK_EQUALS_SENSITIVE(TEXT("branch lookup gives the backend id"), BranchId, Outcome.BackendId);
	CHECK_EQUALS(TEXT("no warning"), Outcome.ErrorMessage.IsEmpty(), true);
	REQUIRE(Harness.Service.GetReview().IsValid());
	CHECK_EQUALS(TEXT("review id"), Harness.Service.GetReview()->Id, 1040);
	CHECK_EQUALS(TEXT("state known"), Harness.Service.IsReviewStateKnown(), true);
	CHECK_EQUALS(TEXT("not running"), Harness.Service.IsRequestRunning(), false);
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::AlreadyExists reuses the change request it names", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	const FLoreParameters Parameters = MakeParameters();
	FHarness Harness(Parameters);
	FFakeLoreWebApiTransport& Transport = *Harness.Transport;

	// A draft is not in the first list when it was opened in between; the 409 names it.
	Transport.Queue(200, EmptyListJson);
	Transport.Queue(409, ExistsJson(1041));

	FCreateCapture Capture;
	Harness.Service.CreateReviewFor(CompareBranch, Description, {}, Capture.Delegate());

	CHECK_EQUALS(TEXT("succeeded"), Capture.bResult, true);
	CHECK_EQUALS(TEXT("no second list"), Transport.Methods(), TArray<FString>({ TEXT("ListChangeRequests"), TEXT("CreateChangeRequest") }));
	const FReviewOutcome Outcome = Harness.Service.GetLastOutcome();
	CHECK_EQUALS(TEXT("reused"), Outcome.bReused, true);
	CHECK_EQUALS_SENSITIVE(TEXT("id"), Outcome.Id, FString(TEXT("1041")));
	CHECK_EQUALS(TEXT("no error"), Outcome.ErrorMessage.IsEmpty(), true);

	// Edits address the change request by its id.
	FLoreParameters UpdateParameters = MakeParameters();
	UpdateParameters.bUpdateReviewOnResubmit = true;
	FHarness Update(UpdateParameters);
	Update.Transport->Queue(200, EmptyListJson);
	Update.Transport->Queue(409, ExistsJson(1041));
	Update.Transport->Queue(200, CreatedJson(ChangeRequestJson(1041)));
	FCreateCapture UpdateCapture;
	Update.Service.CreateReviewFor(CompareBranch, Description, {}, UpdateCapture.Delegate());
	CHECK_EQUALS(TEXT("edit after the exists error"), Update.Transport->Method(2), FString(TEXT("EditChangeRequest")));
	CHECK_EQUALS_SENSITIVE(TEXT("edit by id"), Update.Transport->StringField(2, TEXT("changeRequestId")), ChangeRequestUuid(1041));
	CHECK_EQUALS(TEXT("update succeeded"), UpdateCapture.bResult && Update.Service.GetLastOutcome().bReused, true);
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::AlreadyExists without the id lists again", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	const FLoreParameters Parameters = MakeParameters();
	{
		FHarness Harness(Parameters);
		Harness.Transport->Queue(200, EmptyListJson);
		Harness.Transport->Queue(409, TEXT("{\"code\":\"already_exists\",\"message\":\"exists\"}"));
		Harness.Transport->Queue(200, ListJson(ChangeRequestJson(1042)));

		FCreateCapture Capture;
		Harness.Service.CreateReviewFor(CompareBranch, Description, {}, Capture.Delegate());
		CHECK_EQUALS(TEXT("list, create, list"), Harness.Transport->Methods(), TArray<FString>({ TEXT("ListChangeRequests"), TEXT("CreateChangeRequest"), TEXT("ListChangeRequests") }));
		CHECK_EQUALS(TEXT("reused"), Capture.bResult && Harness.Service.GetLastOutcome().bReused, true);
		CHECK_EQUALS_SENSITIVE(TEXT("id"), Harness.Service.GetLastOutcome().Id, FString(TEXT("1042")));
	}
	{
		FHarness Harness(Parameters);
		Harness.Transport->Queue(200, EmptyListJson);
		Harness.Transport->Queue(409, TEXT("{\"code\":\"already_exists\",\"message\":\"exists\"}"));
		Harness.Transport->Queue(200, EmptyListJson);

		FCreateCapture Capture;
		Harness.Service.CreateReviewFor(CompareBranch, Description, {}, Capture.Delegate());
		CHECK_EQUALS(TEXT("not found to reuse fails"), Capture.bCalled && !Capture.bResult, true);
		CHECK_EQUALS(TEXT("says so"), Capture.Error.Contains(TEXT("already exists but could not be found")), true);
		CHECK_EQUALS(TEXT("fallback set"), Harness.Service.GetLastOutcome().FallbackCreateUrl.IsEmpty(), false);
	}
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::A failed list still creates", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	const FLoreParameters Parameters = MakeParameters();
	{
		FHarness Harness(Parameters);
		Harness.Transport->QueueDisconnected();
		Harness.Transport->Queue(200, CreatedJson(ChangeRequestJson(1043)));

		FCreateCapture Capture;
		Harness.Service.CreateReviewFor(CompareBranch, Description, {}, Capture.Delegate());
		CHECK_EQUALS(TEXT("list then create"), Harness.Transport->Methods(), TArray<FString>({ TEXT("ListChangeRequests"), TEXT("CreateChangeRequest") }));
		CHECK_EQUALS(TEXT("created"), Capture.bResult && !Harness.Service.GetLastOutcome().bReused, true);
	}
	{
		FHarness Harness(Parameters);
		Harness.Transport->Queue(503, TEXT("{\"code\":\"unavailable\",\"message\":\"try later\"}"));
		Harness.Transport->Queue(409, ExistsJson(1044));

		FCreateCapture Capture;
		Harness.Service.CreateReviewFor(CompareBranch, Description, {}, Capture.Delegate());
		CHECK_EQUALS(TEXT("reused from the exists error"), Capture.bResult && Harness.Service.GetLastOutcome().bReused, true);
		CHECK_EQUALS_SENSITIVE(TEXT("id"), Harness.Service.GetLastOutcome().Id, FString(TEXT("1044")));
		CHECK_EQUALS(TEXT("two requests"), Harness.Transport->Calls.Num(), 2);
	}
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::An open change request found by list is reused unchanged by default", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	const FLoreParameters Parameters = MakeParameters();
	CHECK_EQUALS(TEXT("off by default"), Parameters.bUpdateReviewOnResubmit, false);
	FHarness Harness(Parameters);
	Harness.Transport->Queue(200, ListJson(ChangeRequestJson(1042)));

	FCreateCapture Capture;
	Harness.Service.CreateReviewFor(CompareBranch, Description, {}, Capture.Delegate());

	CHECK_EQUALS(TEXT("succeeded"), Capture.bResult, true);
	CHECK_EQUALS(TEXT("only the list ran, no edit"), Harness.Transport->Calls.Num(), 1);
	CHECK_EQUALS(TEXT("reused"), Harness.Service.GetLastOutcome().bReused, true);
	CHECK_EQUALS_SENSITIVE(TEXT("id"), Harness.Service.GetLastOutcome().Id, FString(TEXT("1042")));
	CHECK_EQUALS(TEXT("no warning"), Harness.Service.GetLastOutcome().ErrorMessage.IsEmpty(), true);
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::bUpdateReviewOnResubmit updates the reused change request", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	FLoreParameters Parameters = MakeParameters();
	Parameters.bUpdateReviewOnResubmit = true;
	FHarness Harness(Parameters);
	Harness.Transport->Queue(200, ListJson(ChangeRequestJson(1042)));
	Harness.Transport->Queue(200, CreatedJson(ChangeRequestJson(1042)));

	FCreateCapture Capture;
	Harness.Service.CreateReviewFor(CompareBranch, Description, {}, Capture.Delegate());

	CHECK_EQUALS(TEXT("succeeded"), Capture.bResult, true);
	CHECK_EQUALS(TEXT("list then edit"), Harness.Transport->Methods(), TArray<FString>({ TEXT("ListChangeRequests"), TEXT("EditChangeRequest") }));
	CHECK_EQUALS_SENSITIVE(TEXT("edit id"), Harness.Transport->StringField(1, TEXT("changeRequestId")), ChangeRequestUuid(1042));
	CHECK_EQUALS_SENSITIVE(TEXT("edit title"), Harness.Transport->StringField(1, TEXT("title")), FString(TEXT("Example title line")));
	CHECK_EQUALS(TEXT("reused"), Harness.Service.GetLastOutcome().bReused, true);
	CHECK_EQUALS_SENSITIVE(TEXT("url"), Harness.Service.GetLastOutcome().Url, FString(TEXT("https://review.example.com/ExampleOrg/ExampleRepo/change-request/1042")));
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::An update asked for edits the reused change request whatever bUpdateReviewOnResubmit says", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	const FLoreParameters Parameters = MakeParameters();
	REQUIRE(!Parameters.bUpdateReviewOnResubmit);
	FHarness Harness(Parameters);
	Harness.Transport->Queue(200, ListJson(ChangeRequestJson(1042)));
	Harness.Transport->Queue(200, CreatedJson(ChangeRequestJson(1042)));

	FCreateCapture Capture;
	Harness.Service.CreateReviewForBranch(CompareBranch, Description, true, {}, Capture.Delegate());

	CHECK_EQUALS(TEXT("succeeded"), Capture.bResult, true);
	CHECK_EQUALS(TEXT("list then edit"), Harness.Transport->Methods(), TArray<FString>({ TEXT("ListChangeRequests"), TEXT("EditChangeRequest") }));
	CHECK_EQUALS_SENSITIVE(TEXT("edit title"), Harness.Transport->StringField(1, TEXT("title")), FString(TEXT("Example title line")));
	CHECK_EQUALS(TEXT("reused"), Harness.Service.GetLastOutcome().bReused, true);
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::A failed edit that was asked for fails the call", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	FLoreParameters Parameters = MakeParameters();
	Parameters.bUpdateReviewOnResubmit = true;
	FHarness Harness(Parameters);
	Harness.Transport->Queue(200, ListJson(ChangeRequestJson(1042)));
	Harness.Transport->Queue(403, TEXT("{\"code\":\"permission_denied\",\"message\":\"not yours\"}"));

	FCreateCapture Capture;
	Harness.Service.CreateReviewForBranch(CompareBranch, Description, true, {}, Capture.Delegate());

	CHECK_EQUALS(TEXT("failed"), Capture.bCalled && !Capture.bResult, true);
	CHECK_EQUALS(TEXT("outcome failed"), Harness.Service.GetLastOutcome().bAttempted && !Harness.Service.GetLastOutcome().bSucceeded, true);
	CHECK_EQUALS(TEXT("names the change request"), Harness.Service.GetLastOutcome().ErrorMessage.Contains(TEXT("#1042")), true);
	CHECK_EQUALS(TEXT("no create link for an existing change request"), Harness.Service.GetLastOutcome().FallbackCreateUrl.IsEmpty(), true);
	CHECK_EQUALS(TEXT("list then edit, no reviewer calls"), Harness.Transport->Methods(), TArray<FString>({ TEXT("ListChangeRequests"), TEXT("EditChangeRequest") }));
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::A failed edit still reuses the change request", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	FLoreParameters Parameters = MakeParameters();
	Parameters.bUpdateReviewOnResubmit = true;
	FHarness Harness(Parameters);
	Harness.Transport->Queue(200, ListJson(ChangeRequestJson(1043, TEXT("CHANGE_REQUEST_STATE_DRAFT"))));
	Harness.Transport->Queue(403, TEXT("{\"code\":\"permission_denied\",\"message\":\"not the author\"}"));

	FCreateCapture Capture;
	Harness.Service.CreateReviewFor(CompareBranch, Description, {}, Capture.Delegate());

	CHECK_EQUALS(TEXT("succeeded"), Capture.bResult, true);
	CHECK_EQUALS(TEXT("reused"), Harness.Service.GetLastOutcome().bReused, true);
	CHECK_EQUALS(TEXT("warning kept"), Harness.Service.GetLastOutcome().ErrorMessage.Contains(TEXT("permission_denied: not the author")), true);
	CHECK_EQUALS_SENSITIVE(TEXT("draft state"), Harness.Service.GetReview()->State, FString(TEXT("draft")));
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::Reviewers are looked up by login and the author is left out", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	const FLoreParameters Parameters = MakeParameters();
	FHarness Harness(Parameters);
	FFakeLoreWebApiTransport& Transport = *Harness.Transport;

	Transport.Queue(200, EmptyListJson);
	Transport.Queue(200, FoundUserJson(AliceId()));
	Transport.Queue(200, NoUserJson);
	Transport.Queue(200, FoundUserJson(SelfId()));
	Transport.Queue(200, CreatedJson(ChangeRequestJson(1045)));

	FCreateCapture Capture;
	Harness.Service.CreateReviewFor(CompareBranch, Description, { TEXT("@alice"), TEXT("nobody"), TEXT(" "), TEXT("me"), BobId(), TEXT("alice") }, Capture.Delegate());

	CHECK_EQUALS(TEXT("succeeded"), Capture.bResult, true);
	CHECK_EQUALS(TEXT("one lookup per login, none for an id"), Transport.Methods(),
		TArray<FString>({ TEXT("ListChangeRequests"), TEXT("FindUser"), TEXT("FindUser"), TEXT("FindUser"), TEXT("CreateChangeRequest") }));
	CHECK_EQUALS_SENSITIVE(TEXT("login without @"), Transport.StringField(1, TEXT("username")), FString(TEXT("alice")));
	CHECK_EQUALS(TEXT("found ones, not the author"), ReviewerIds(Transport.Calls[4].Json), TArray<FString>({ AliceId(), BobId() }));
	CHECK_EQUALS(TEXT("miss reported"), Harness.Service.GetLastOutcome().ErrorMessage.Contains(TEXT("Reviewer 'nobody' was not added")), true);
	CHECK_EQUALS(TEXT("still a success"), Harness.Service.GetLastOutcome().bSucceeded, true);
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::A reused change request gets the missing reviewers", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	const FLoreParameters Parameters = MakeParameters();
	FHarness Harness(Parameters);
	FFakeLoreWebApiTransport& Transport = *Harness.Transport;

	Transport.Queue(200, ListJson(ChangeRequestJson(1046, TEXT("CHANGE_REQUEST_STATE_OPEN"), BaseId(), CompareId(), ReviewerJson(AliceId()))));
	Transport.Queue(200, TEXT("{}"));

	FCreateCapture Capture;
	Harness.Service.CreateReviewFor(CompareBranch, Description, { AliceId(), BobId(), SelfId() }, Capture.Delegate());

	CHECK_EQUALS(TEXT("succeeded"), Capture.bResult, true);
	CHECK_EQUALS(TEXT("one assignment"), Transport.Methods(), TArray<FString>({ TEXT("ListChangeRequests"), TEXT("SetReviewer") }));
	CHECK_EQUALS_SENSITIVE(TEXT("for bob"), Transport.StringField(1, TEXT("userId")), BobId());
	CHECK_EQUALS_SENSITIVE(TEXT("on the change request"), Transport.StringField(1, TEXT("changeRequestId")), ChangeRequestUuid(1046));
	CHECK_EQUALS(TEXT("reused"), Harness.Service.GetLastOutcome().bReused, true);
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::No access token fails with the login hint and no request", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	const FLoreParameters Parameters = MakeParameters();
	FHarness Harness(Parameters);
	Harness.Access->Access.Token.Reset();
	Harness.Access->Access.Error = TEXT("no Lore access token for this repository (status 111); run 'lore auth login' and try again");

	FCreateCapture Capture;
	Harness.Service.CreateReviewFor(CompareBranch, Description, {}, Capture.Delegate());

	CHECK_EQUALS(TEXT("failed"), Capture.bCalled && !Capture.bResult, true);
	CHECK_EQUALS(TEXT("no request"), Harness.Transport->Calls.Num(), 0);
	CHECK_EQUALS(TEXT("hint"), Capture.Error.Contains(TEXT("lore auth login")), true);
	CHECK_EQUALS_SENSITIVE(TEXT("fallback url"), Harness.Service.GetLastOutcome().FallbackCreateUrl,
		FString(TEXT("https://review.example.com/ExampleOrg/ExampleRepo/change-request/new/dev%2Freview-base/user.name%2Ffeature-tests")));
	CHECK_EQUALS(TEXT("not running"), Harness.Service.IsRequestRunning(), false);

	// A branch Lore does not know (not pushed) has no id.
	FHarness Unknown(Parameters);
	Unknown.Access->Access.BranchIds.Remove(CompareBranch);
	FCreateCapture UnknownCapture;
	Unknown.Service.CreateReviewFor(CompareBranch, Description, {}, UnknownCapture.Delegate());
	CHECK_EQUALS(TEXT("unknown branch fails"), UnknownCapture.bCalled && !UnknownCapture.bResult, true);
	CHECK_EQUALS(TEXT("unknown branch, no request"), Unknown.Transport->Calls.Num(), 0);
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::Failing or unreadable create gives the fallback URL", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	const FLoreParameters Parameters = MakeParameters();
	{
		FHarness Harness(Parameters);
		Harness.Transport->Queue(200, EmptyListJson);
		Harness.Transport->Queue(401, TEXT("{\"code\":\"unauthenticated\",\"message\":\"Bad JWT token\"}"));

		FCreateCapture Capture;
		Harness.Service.CreateReviewFor(CompareBranch, Description, {}, Capture.Delegate());
		CHECK_EQUALS(TEXT("unauthenticated fails"), Capture.bResult, false);
		CHECK_EQUALS(TEXT("login hint"), Harness.Service.GetLastOutcome().ErrorMessage.Contains(TEXT("lore auth login")), true);
		CHECK_EQUALS(TEXT("error passed to the delegate"), Capture.Error, Harness.Service.GetLastOutcome().ErrorMessage);
		CHECK_EQUALS(TEXT("fallback set"), Harness.Service.GetLastOutcome().FallbackCreateUrl.IsEmpty(), false);
		CHECK_EQUALS(TEXT("no review"), Harness.Service.GetReview().IsValid(), false);
	}
	{
		FHarness Harness(Parameters);
		Harness.Transport->Queue(200, EmptyListJson);
		Harness.Transport->Queue(200, TEXT("{\"changeRequest\": {\"title\": \"no id\"}}"));

		FCreateCapture Capture;
		Harness.Service.CreateReviewFor(CompareBranch, Description, {}, Capture.Delegate());
		CHECK_EQUALS(TEXT("unreadable answer reaches the delegate"), Capture.bCalled, true);
		CHECK_EQUALS(TEXT("unreadable answer fails"), Capture.bResult, false);
		CHECK_EQUALS(TEXT("fallback set"), Harness.Service.GetLastOutcome().FallbackCreateUrl.IsEmpty(), false);
	}
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::Refuses without a request", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	FLoreParameters Parameters = MakeParameters();
	FHarness Harness(Parameters);

	FCreateCapture EmptyDescription;
	Harness.Service.CreateReviewFor(CompareBranch, TEXT("  \n"), {}, EmptyDescription.Delegate());
	CHECK_EQUALS(TEXT("empty description fails"), EmptyDescription.bCalled && !EmptyDescription.bResult, true);

	FCreateCapture SameBranch;
	Harness.Service.CreateReviewFor(BaseBranch, Description, {}, SameBranch.Delegate());
	CHECK_EQUALS(TEXT("compare equal to base fails"), SameBranch.bCalled && !SameBranch.bResult, true);

	FCreateCapture NoBranch;
	Harness.Service.CreateReviewFor(FString(), Description, {}, NoBranch.Delegate());
	CHECK_EQUALS(TEXT("unknown branch fails"), NoBranch.bCalled && !NoBranch.bResult, true);
	CHECK_EQUALS(TEXT("unknown branch has no fallback"), Harness.Service.GetLastOutcome().FallbackCreateUrl.IsEmpty(), true);

	Parameters.ReviewBaseBranch.Reset();
	FCreateCapture NoBase;
	Harness.Service.CreateReviewFor(CompareBranch, Description, {}, NoBase.Delegate());
	CHECK_EQUALS(TEXT("no base fails"), NoBase.bCalled && !NoBase.bResult, true);
	CHECK_EQUALS(TEXT("no base error"), Harness.Service.GetLastOutcome().ErrorMessage.Contains(TEXT("ReviewBaseBranch")), true);
	Parameters.ReviewBaseBranch = BaseBranch;

	Parameters.RepositoryId.Reset();
	FCreateCapture NoRepository;
	Harness.Service.CreateReviewFor(CompareBranch, Description, {}, NoRepository.Delegate());
	CHECK_EQUALS(TEXT("no repository id fails"), NoRepository.bCalled && !NoRepository.bResult, true);
	CHECK_EQUALS(TEXT("names the key"), NoRepository.Error.Contains(TEXT("RepositoryId")), true);

	FLoreParameters NoUrlParameters = MakeParameters();
	NoUrlParameters.WebApiUrl.Reset();
	FHarness NoUrl(NoUrlParameters);
	FCreateCapture NoUrlCapture;
	NoUrl.Service.CreateReviewFor(CompareBranch, Description, {}, NoUrlCapture.Delegate());
	CHECK_EQUALS(TEXT("no web API fails"), NoUrlCapture.bCalled && !NoUrlCapture.bResult, true);
	CHECK_EQUALS(TEXT("names the key"), NoUrlCapture.Error.Contains(TEXT("WebApiUrl")), true);
	CHECK_EQUALS(TEXT("fallback still offered"), NoUrl.Service.GetLastOutcome().FallbackCreateUrl.IsEmpty(), false);

	CHECK_EQUALS(TEXT("access never asked"), Harness.Access->Requests.Num() + NoUrl.Access->Requests.Num(), 0);
	CHECK_EQUALS(TEXT("no request"), Harness.Transport->Calls.Num() + NoUrl.Transport->Calls.Num(), 0);
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::Fetch finds the change request of the branch", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	const FLoreParameters Parameters = MakeParameters();
	FHarness Harness(Parameters);

	CHECK_EQUALS(TEXT("unknown before fetching"), Harness.Service.IsReviewStateKnown(), false);

	Harness.Transport->Queue(200, ListJson(ChangeRequestJson(1044)));
	int32 FoundId = 0;
	Harness.Service.FetchReviewFor(CompareBranch, OnGetReviewComplete::CreateLambda([&FoundId](const TUniquePtr<FSwarmReview>& InReview, const FString&)
	{
		FoundId = InReview.IsValid() ? InReview->Id : -1;
	}));

	CHECK_EQUALS(TEXT("found id"), FoundId, 1044);
	CHECK_EQUALS(TEXT("state known"), Harness.Service.IsReviewStateKnown(), true);
	CHECK_EQUALS(TEXT("not in flight"), Harness.Service.IsReviewFetchInFlight(), false);
	FString Url;
	CHECK_EQUALS(TEXT("has url"), Harness.Service.GetCurrentReviewUrl(Url), true);
	CHECK_EQUALS_SENSITIVE(TEXT("url"), Url, FString(TEXT("https://review.example.com/ExampleOrg/ExampleRepo/change-request/1044")));
	CHECK_EQUALS(TEXT("fetch is not an attempt"), Harness.Service.GetLastOutcome().bAttempted, false);
	FString BranchUrl;
	FString BranchId;
	CHECK_EQUALS(TEXT("url for the fetched branch"), Harness.Service.GetReviewForBranch(CompareBranch, BranchUrl, BranchId), true);
	CHECK_EQUALS_SENSITIVE(TEXT("same url"), BranchUrl, Url);
	CHECK_EQUALS(TEXT("backend id for the fetched branch"), BranchId.IsEmpty(), false);
	CHECK_EQUALS(TEXT("none for another branch"), Harness.Service.GetReviewForBranch(TEXT("user.name/other"), BranchUrl, BranchId), false);

	Harness.Transport->Queue(200, EmptyListJson);
	Harness.Service.FetchReviewFor(CompareBranch, OnGetReviewComplete::CreateLambda([&FoundId](const TUniquePtr<FSwarmReview>& InReview, const FString&)
	{
		FoundId = InReview.IsValid() ? InReview->Id : -1;
	}));
	CHECK_EQUALS(TEXT("none found"), FoundId, -1);
	CHECK_EQUALS(TEXT("known empty"), Harness.Service.IsReviewStateKnown(), true);
	CHECK_EQUALS(TEXT("none once the branch has none"), Harness.Service.GetReviewForBranch(CompareBranch, BranchUrl, BranchId), false);

	Harness.Transport->QueueDisconnected();
	FString FetchError;
	Harness.Service.FetchReviewFor(CompareBranch, OnGetReviewComplete::CreateLambda([&FetchError](const TUniquePtr<FSwarmReview>&, const FString& InError)
	{
		FetchError = InError;
	}));
	CHECK_EQUALS(TEXT("failure reported"), FetchError.IsEmpty(), false);
	CHECK_EQUALS(TEXT("a failed lookup does not block creating a review"), Harness.Service.IsReviewStateKnown(), true);

	Harness.Access->Access.Token.Reset();
	FetchError.Reset();
	Harness.Service.FetchReviewFor(CompareBranch, OnGetReviewComplete::CreateLambda([&FetchError](const TUniquePtr<FSwarmReview>&, const FString& InError)
	{
		FetchError = InError;
	}));
	CHECK_EQUALS(TEXT("no token reported"), FetchError.IsEmpty(), false);
	CHECK_EQUALS(TEXT("no token, no request"), Harness.Transport->Calls.Num(), 3);
	CHECK_EQUALS(TEXT("no token still known"), Harness.Service.IsReviewStateKnown(), true);
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::Fetch keys participants by login for #rb", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	FLoreParameters Parameters = MakeParameters();
	Parameters.UserLoginPattern = TEXT("{first}.{last}");
	FHarness Harness(Parameters);
	const TSharedRef<FFakeLoreWebApiTransport> DirectoryTransport = MakeShared<FFakeLoreWebApiTransport>();
	Harness.Service.SetUserDirectory(MakeShared<FLoreUserDirectory>(Parameters, DirectoryTransport, FFakeLoreWebApiAccess::MakeResolver(Harness.Access), FString()));

	DirectoryTransport->Queue(200, FString::Printf(TEXT("{\"users\": [{\"id\": \"%s\", \"displayName\": \"Self Person\"}, {\"id\": \"%s\", \"displayName\": \"Alice Example\"}, {\"id\": \"%s\", \"displayName\": \"Bob Builder\"}]}"), *SelfId(), *AliceId(), *BobId()));
	DirectoryTransport->Queue(200, FoundUserJson(SelfId()));
	DirectoryTransport->Queue(200, FoundUserJson(AliceId()));
	DirectoryTransport->Queue(200, FoundUserJson(BobId()));
	Harness.Transport->Queue(200, ListJson(ChangeRequestJson(1045, TEXT("CHANGE_REQUEST_STATE_OPEN"), BaseId(), CompareId(), ReviewerJson(AliceId(), TEXT("REVIEWER_STATUS_APPROVED")) + TEXT(", ") + ReviewerJson(BobId()))));

	TMap<FString, int32> Votes;
	FString Author;
	Harness.Service.FetchReviewFor(CompareBranch, OnGetReviewComplete::CreateLambda([&Votes, &Author](const TUniquePtr<FSwarmReview>& InReview, const FString&)
	{
		if (InReview.IsValid())
		{
			Author = InReview->Author;
			for (const TPair<FString, FSwarmReviewParticipant>& Participant : InReview->Participants)
			{
				Votes.Add(Participant.Key, Participant.Value.Vote.Value);
			}
		}
	}));

	CHECK_EQUALS_SENSITIVE(TEXT("author login"), Author, FString(TEXT("self.person")));
	CHECK_EQUALS(TEXT("two participants"), Votes.Num(), 2);
	CHECK_EQUALS(TEXT("approved"), Votes.FindRef(TEXT("alice.example")), 1);
	CHECK_EQUALS(TEXT("pending"), Votes.Contains(TEXT("bob.builder")) && Votes.FindRef(TEXT("bob.builder")) == 0, true);
	CHECK_EQUALS(TEXT("state known"), Harness.Service.IsReviewStateKnown(), true);

	// Logins are known now, so a second fetch looks up nobody.
	Harness.Transport->Queue(200, ListJson(ChangeRequestJson(1045, TEXT("CHANGE_REQUEST_STATE_OPEN"), BaseId(), CompareId(), ReviewerJson(AliceId(), TEXT("REVIEWER_STATUS_APPROVED")))));
	const int32 DirectoryRequests = DirectoryTransport->Calls.Num();
	Votes.Reset();
	Harness.Service.FetchReviewFor(CompareBranch, OnGetReviewComplete::CreateLambda([&Votes](const TUniquePtr<FSwarmReview>& InReview, const FString&)
	{
		for (const TPair<FString, FSwarmReviewParticipant>& Participant : InReview->Participants)
		{
			Votes.Add(Participant.Key, Participant.Value.Vote.Value);
		}
	}));
	CHECK_EQUALS(TEXT("no lookups"), DirectoryTransport->Calls.Num(), DirectoryRequests);
	CHECK_EQUALS(TEXT("one participant"), Votes.Num(), 1);
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::Description update needs a change request", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	const FLoreParameters Parameters = MakeParameters();
	FHarness Harness(Parameters);

	bool bUpdated = true;
	Harness.Service.UpdateReviewDescription(TDelegate<void(bool)>::CreateLambda([&bUpdated](bool bInResult) { bUpdated = bInResult; }), Description);
	CHECK_EQUALS(TEXT("no change request"), bUpdated, false);
	CHECK_EQUALS(TEXT("no request"), Harness.Transport->Calls.Num(), 0);

	Harness.Transport->Queue(200, ListJson(ChangeRequestJson(1045)));
	Harness.Service.FetchReviewFor(CompareBranch, OnGetReviewComplete());
	Harness.Transport->Queue(200, CreatedJson(ChangeRequestJson(1045)));
	Harness.Service.UpdateReviewDescription(TDelegate<void(bool)>::CreateLambda([&bUpdated](bool bInResult) { bUpdated = bInResult; }), TEXT("New title\nNew body"));
	CHECK_EQUALS(TEXT("updated"), bUpdated, true);
	CHECK_EQUALS(TEXT("edit sent"), Harness.Transport->Method(1), FString(TEXT("EditChangeRequest")));
	CHECK_EQUALS_SENSITIVE(TEXT("by id"), Harness.Transport->StringField(1, TEXT("changeRequestId")), ChangeRequestUuid(1045));
	CHECK_EQUALS_SENSITIVE(TEXT("new title"), Harness.Transport->StringField(1, TEXT("title")), FString(TEXT("New title")));
	CHECK_EQUALS_SENSITIVE(TEXT("new body"), Harness.Transport->StringField(1, TEXT("description")), FString(TEXT("New body")));

	Harness.Transport->Queue(404, TEXT("{\"code\":\"not_found\",\"message\":\"gone\"}"));
	Harness.Service.UpdateReviewDescription(TDelegate<void(bool)>::CreateLambda([&bUpdated](bool bInResult) { bUpdated = bInResult; }), TEXT("Title"));
	CHECK_EQUALS(TEXT("failed edit reported"), bUpdated, false);
	CHECK_EQUALS(TEXT("not running"), Harness.Service.IsRequestRunning(), false);

	// A cancel answers the update its caller waits on.
	Harness.Transport->bDefer = true;
	int32 Answers = 0;
	bUpdated = true;
	Harness.Service.UpdateReviewDescription(TDelegate<void(bool)>::CreateLambda([&bUpdated, &Answers](bool bInResult) { bUpdated = bInResult; ++Answers; }), TEXT("Title"));
	CHECK_EQUALS(TEXT("update running"), Harness.Service.IsRequestRunning() && Answers == 0, true);
	Harness.Service.CancelOperations();
	CHECK_EQUALS(TEXT("cancel answers the update"), Answers == 1 && !bUpdated, true);
	CHECK_EQUALS(TEXT("nothing left to answer"), Harness.Transport->CompleteNext(), false);
	CHECK_EQUALS(TEXT("answered once"), Answers, 1);
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::Only create and update count as running requests", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	const FLoreParameters Parameters = MakeParameters();
	FHarness Harness(Parameters);
	FFakeLoreWebApiTransport& Transport = *Harness.Transport;
	Transport.bDefer = true;

	Transport.Queue(200, EmptyListJson);
	Harness.Service.FetchReviewFor(CompareBranch, OnGetReviewComplete());
	CHECK_EQUALS(TEXT("fetch in flight"), Harness.Service.IsReviewFetchInFlight(), true);
	CHECK_EQUALS(TEXT("fetch is not a blocking request"), Harness.Service.IsRequestRunning(), false);
	CHECK_EQUALS(TEXT("state unknown while fetching"), Harness.Service.IsReviewStateKnown(), false);
	CHECK_EQUALS(TEXT("fetch answered"), Transport.CompleteNext(), true);

	// A create supersedes the lookup, whose delegate still fires.
	bool bFetchCompleted = false;
	Transport.Queue(200, EmptyListJson);
	Harness.Service.FetchReviewFor(CompareBranch, OnGetReviewComplete::CreateLambda([&bFetchCompleted](const TUniquePtr<FSwarmReview>&, const FString&) { bFetchCompleted = true; }));
	Transport.Queue(200, EmptyListJson);
	Transport.Queue(200, CreatedJson(ChangeRequestJson(1046)));
	FCreateCapture Capture;
	Harness.Service.CreateReviewFor(CompareBranch, Description, {}, Capture.Delegate());
	CHECK_EQUALS(TEXT("superseded fetch completed"), bFetchCompleted, true);
	CHECK_EQUALS(TEXT("superseded fetch cancelled"), Transport.CancelCalls > 0, true);
	CHECK_EQUALS(TEXT("create counts as running"), Harness.Service.IsRequestRunning(), true);
	CHECK_EQUALS(TEXT("superseded fetch leaves the state known"), Harness.Service.IsReviewStateKnown(), true);

	FCreateCapture Second;
	const int32 CallsBefore = Transport.Calls.Num();
	Harness.Service.CreateReviewFor(CompareBranch, Description, {}, Second.Delegate());
	CHECK_EQUALS(TEXT("second create refused"), Second.bCalled && !Second.bResult, true);
	CHECK_EQUALS(TEXT("second create sent nothing"), Transport.Calls.Num(), CallsBefore);
	CHECK_EQUALS(TEXT("first create still pending"), Capture.bCalled, false);

	CHECK_EQUALS(TEXT("list answered"), Transport.CompleteNext(), true);
	CHECK_EQUALS(TEXT("still running after the list"), Harness.Service.IsRequestRunning(), true);
	CHECK_EQUALS(TEXT("create answered"), Transport.CompleteNext(), true);
	CHECK_EQUALS(TEXT("create completed"), Capture.bResult, true);
	CHECK_EQUALS(TEXT("not running after completion"), Harness.Service.IsRequestRunning(), false);
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::An access answer after a cancel is dropped", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	const FLoreParameters Parameters = MakeParameters();
	FHarness Harness(Parameters);
	Harness.Access->bDefer = true;

	FCreateCapture Capture;
	Harness.Service.CreateReviewFor(CompareBranch, Description, {}, Capture.Delegate());
	CHECK_EQUALS(TEXT("waiting on access"), Harness.Service.IsRequestRunning() && !Capture.bCalled, true);

	Harness.Service.CancelOperations();
	CHECK_EQUALS(TEXT("cancel answers the create"), Capture.bCalled && !Capture.bResult, true);
	CHECK_EQUALS(TEXT("cancel says so"), Capture.Error.Contains(TEXT("cancelled")), true);

	Capture = FCreateCapture();
	CHECK_EQUALS(TEXT("late access answer"), Harness.Access->CompleteNext(), true);
	CHECK_EQUALS(TEXT("no request after the cancel"), Harness.Transport->Calls.Num(), 0);
	CHECK_EQUALS(TEXT("not answered twice"), Capture.bCalled, false);
	CHECK_EQUALS(TEXT("not running"), Harness.Service.IsRequestRunning(), false);
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::No lookup on the review base branch", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	const FLoreParameters Parameters = MakeParameters();
	FHarness Harness(Parameters);

	bool bCompleted = false;
	Harness.Service.FetchReviewFor(BaseBranch, OnGetReviewComplete::CreateLambda([&bCompleted](const TUniquePtr<FSwarmReview>&, const FString&) { bCompleted = true; }));
	CHECK_EQUALS(TEXT("completed"), bCompleted, true);
	CHECK_EQUALS(TEXT("no request"), Harness.Transport->Calls.Num(), 0);
	CHECK_EQUALS(TEXT("state known"), Harness.Service.IsReviewStateKnown(), true);
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::WebApi::An access lookup that never answers times out once", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	TSharedRef<FBlockedAccessQuery> Query = MakeShared<FBlockedAccessQuery>();
	Query->Access.Token = TEXT("late-token");
	FAccessCapture Capture;
	FLoreWebApiAccessQuery::ResolveWith(FBlockedAccessQuery::MakeQuery(Query), 2.f, Capture.Delegate());

	FTSTicker::GetCoreTicker().Tick(1.f);
	CHECK_EQUALS(TEXT("no answer before the deadline"), Capture.Calls, 0);
	FTSTicker::GetCoreTicker().Tick(1.5f);
	CHECK_EQUALS(TEXT("one answer at the deadline"), Capture.Calls, 1);
	CHECK_EQUALS(TEXT("no access"), Capture.Access.IsValid(), false);
	CHECK_EQUALS(TEXT("says it timed out"), Capture.Access.Error.Contains(TEXT("did not answer within 2 s")), true);

	REQUIRE(Query->Finish());
	FPlatformProcess::Sleep(0.2f);
	FTSTicker::GetCoreTicker().Tick(1.f);
	CHECK_EQUALS(TEXT("late result dropped"), Capture.Calls, 1);
	CHECK_EQUALS(TEXT("late token not delivered"), Capture.Access.Token.IsEmpty(), true);
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::WebApi::An access lookup that answers in time is delivered", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	TSharedRef<FBlockedAccessQuery> Query = MakeShared<FBlockedAccessQuery>();
	Query->Access.Token = TEXT("in-time-token");
	FAccessCapture Capture;
	FLoreWebApiAccessQuery::ResolveWith(FBlockedAccessQuery::MakeQuery(Query), 2.f, Capture.Delegate());
	REQUIRE(Query->Finish());

	// Zero deltas: only the task's completion can answer.
	const double Deadline = FPlatformTime::Seconds() + 10.0;
	while (Capture.Calls == 0 && FPlatformTime::Seconds() < Deadline)
	{
		FTSTicker::GetCoreTicker().Tick(0.f);
		FPlatformProcess::Sleep(0.005f);
	}
	CHECK_EQUALS(TEXT("one answer"), Capture.Calls, 1);
	CHECK_EQUALS_SENSITIVE(TEXT("token as returned"), Capture.Access.Token, FString(TEXT("in-time-token")));
	CHECK_EQUALS(TEXT("no error"), Capture.Access.Error.IsEmpty(), true);
}

GROUP_TEST_CASE("CrowdReview", "SubmitTool::Lore::CrowdReview::A timed-out access lookup fails the create with the fallback URL", "[SubmitTool][Lore]")
{
	using namespace CrowdReviewServiceTestHelpers;
	const FLoreParameters Parameters = MakeParameters();
	TSharedRef<FBlockedAccessQuery> Query = MakeShared<FBlockedAccessQuery>();
	Query->Access = FFakeLoreWebApiAccess::Make(SelfId(), { { BaseBranch, BaseId() }, { CompareBranch, CompareId() } })->Access;
	TSharedRef<FFakeLoreWebApiTransport> Transport = MakeShared<FFakeLoreWebApiTransport>();
	FCrowdReviewService Service(Parameters, nullptr, Transport, [Query](const TArray<FString>&, FOnLoreWebApiAccess InOnComplete)
	{
		FLoreWebApiAccessQuery::ResolveWith(FBlockedAccessQuery::MakeQuery(Query), 2.f, MoveTemp(InOnComplete));
	});

	FCreateCapture Capture;
	Service.CreateReviewFor(CompareBranch, Description, {}, Capture.Delegate());
	FTSTicker::GetCoreTicker().Tick(1.f);
	CHECK_EQUALS(TEXT("waiting on access"), Service.IsRequestRunning() && !Capture.bCalled, true);

	FTSTicker::GetCoreTicker().Tick(1.5f);
	CHECK_EQUALS(TEXT("create failed at the deadline"), Capture.bCalled && !Capture.bResult, true);
	CHECK_EQUALS(TEXT("says it timed out"), Capture.Error.Contains(TEXT("did not answer within")), true);
	CHECK_EQUALS_SENSITIVE(TEXT("fallback url"), Service.GetLastOutcome().FallbackCreateUrl,
		FString(TEXT("https://review.example.com/ExampleOrg/ExampleRepo/change-request/new/dev%2Freview-base/user.name%2Ffeature-tests")));
	CHECK_EQUALS(TEXT("not running"), Service.IsRequestRunning(), false);
	CHECK_EQUALS(TEXT("no request"), Transport->Calls.Num(), 0);

	Capture = FCreateCapture();
	REQUIRE(Query->Finish());
	FPlatformProcess::Sleep(0.2f);
	FTSTicker::GetCoreTicker().Tick(1.f);
	CHECK_EQUALS(TEXT("late access answer dropped"), Capture.bCalled, false);
	CHECK_EQUALS(TEXT("still no request"), Transport->Calls.Num(), 0);
}

#endif // WITH_LOW_LEVEL_TESTS
