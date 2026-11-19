// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

#include "ArtifactDownloadManagerLimits.h"
#include "ArtifactDownloadManagerSettings.h"
#include "ArtifactDownloadManagerTestFixture.h"
#include "ArtifactDownloadManagerTypes.h"
#include "ArtifactMockServer.h"
#include "ArtifactService.h"

// Service client tests against the Python mock, as timed latent steps.

namespace UE::ArtifactDownloadManager::ServiceTestPrivate
{
using namespace UE::ArtifactDownloadManager::Tests;

/** Retry-After of the RetryAfter test. */
constexpr double RetryAfterSeconds = 5.0;

/** Longest wait for Offline. Three connection retries would wait at least 14 s. */
constexpr double OfflineMaxSeconds = 5.0;

/** The real numbers with another retry count. */
FArtifactLimits WithRetries(const int32 Retries)
{
	FArtifactLimits Limits;
	Limits.ServiceCallRetries = Retries;
	return Limits;
}

FString DescribeError(const FArtifactError& Error)
{
	return FString::Printf(
	    TEXT("%s, HTTP %d, detail '%s', message '%s', %d agreements"),
	    *UEnum::GetValueAsString(Error.Code),
	    Error.HttpStatus,
	    *Error.Detail,
	    *Error.ServiceMessage,
	    Error.Agreements.Num()
	);
}

FString DescribeRequests(const TArray<FArtifactMockRequest>& Requests)
{
	if (Requests.IsEmpty())
	{
		return TEXT("(no requests)");
	}
	FString Text;
	for (const FArtifactMockRequest& Request : Requests)
	{
		Text += FString::Printf(TEXT("[%s %s -> %d] "), *Request.Call, *Request.Id, Request.Status);
	}
	return Text;
}

/** What came back from one call. */
struct FReplyBase
{
	TOptional<FArtifactError> Error;

	/** Callbacks seen. More than one is a bug. */
	int32 Fired = 0;

	/** Clock at the call and at the callback. */
	double StartedAt = 0.0;
	double FiredAt = 0.0;

	bool IsSet() const
	{
		return Fired > 0;
	}

	double ElapsedSeconds() const
	{
		return FiredAt - StartedAt;
	}

	void Reset()
	{
		Error.Reset();
		Fired = 0;
		StartedAt = FPlatformTime::Seconds();
		FiredAt = 0.0;
	}

protected:
	void MarkFired()
	{
		++Fired;
		FiredAt = FPlatformTime::Seconds();
	}
};

template<typename TValue>
struct TReply : public FReplyBase
{
	TOptional<TValue> Value;

	void Reset()
	{
		FReplyBase::Reset();
		Value.Reset();
	}

	void Set(const TValueOrError<TValue, FArtifactError>& Result)
	{
		if (const TValue* ResultValue = Result.TryGetValue())
		{
			Value.Emplace(*ResultValue);
		}
		if (const FArtifactError* ResultError = Result.TryGetError())
		{
			Error.Emplace(*ResultError);
		}
		MarkFired();
	}
};

struct FAcceptReply : public FReplyBase
{
	void Set(const FArtifactAgreementAcceptResult& Result)
	{
		if (const FArtifactError* ResultError = Result.TryGetError())
		{
			Error.Emplace(*ResultError);
		}
		MarkFired();
	}
};

/** A run with one reply per service call. */
class FServiceTestRun : public FTestRun
{
public:
	explicit FServiceTestRun(FAutomationTestBase& InTest, const FArtifactLimits& InLimits = FArtifactLimits())
	    : FTestRun(InTest, InLimits)
	{
	}

	/** Start makes a call that fills Reply. OnDone runs after the callback. */
	void Call(const FString& Name, TFunction<void()> Start, const FReplyBase& Reply, TFunction<void()> OnDone, const double TimeoutSeconds = StepTimeoutSeconds)
	{
		const FReplyBase* ReplyPtr = &Reply;
		Step(
		    Name,
		    MoveTemp(Start),
		    [ReplyPtr]()
		    {
			    return ReplyPtr->IsSet();
		    },
		    [this, Name, ReplyPtr, OnDone = MoveTemp(OnDone)]()
		    {
			    if (OnDone)
			    {
				    OnDone();
			    }
			    Test.TestEqual(*(Name + TEXT(": the callback fired once")), ReplyPtr->Fired, 1);
		    },
		    TimeoutSeconds
		);
	}

	// Delegates for the service calls. Each resets its reply and holds the run weakly.

	FOnArtifactItemInfo OnItemInfo()
	{
		ItemInfo.Reset();
		const TWeakPtr<FServiceTestRun> WeakRun = SharedThis(this);
		return FOnArtifactItemInfo::CreateLambda(
		    [WeakRun](const FArtifactItemInfoResult& Result)
		    {
			    if (const TSharedPtr<FServiceTestRun> Pinned = WeakRun.Pin())
			    {
				    Pinned->ItemInfo.Set(Result);
			    }
		    }
		);
	}

	FOnArtifactLink OnLink()
	{
		Link.Reset();
		const TWeakPtr<FServiceTestRun> WeakRun = SharedThis(this);
		return FOnArtifactLink::CreateLambda(
		    [WeakRun](const FArtifactLinkResult& Result)
		    {
			    if (const TSharedPtr<FServiceTestRun> Pinned = WeakRun.Pin())
			    {
				    if (const FArtifactLink* LinkValue = Result.TryGetValue())
				    {
					    Pinned->SeenLinks.Add(LinkValue->Url);
				    }
				    Pinned->Link.Set(Result);
			    }
		    }
		);
	}

	FOnArtifactAgreement OnAgreement()
	{
		Agreement.Reset();
		const TWeakPtr<FServiceTestRun> WeakRun = SharedThis(this);
		return FOnArtifactAgreement::CreateLambda(
		    [WeakRun](const FArtifactAgreementResult& Result)
		    {
			    if (const TSharedPtr<FServiceTestRun> Pinned = WeakRun.Pin())
			    {
				    Pinned->Agreement.Set(Result);
			    }
		    }
		);
	}

	FOnArtifactAgreementCheck OnCheck()
	{
		Check.Reset();
		const TWeakPtr<FServiceTestRun> WeakRun = SharedThis(this);
		return FOnArtifactAgreementCheck::CreateLambda(
		    [WeakRun](const FArtifactAgreementCheckResult& Result)
		    {
			    if (const TSharedPtr<FServiceTestRun> Pinned = WeakRun.Pin())
			    {
				    Pinned->Check.Set(Result);
			    }
		    }
		);
	}

	FOnArtifactAgreementAccept OnAccept()
	{
		Accept.Reset();
		const TWeakPtr<FServiceTestRun> WeakRun = SharedThis(this);
		return FOnArtifactAgreementAccept::CreateLambda(
		    [WeakRun](const FArtifactAgreementAcceptResult& Result)
		    {
			    if (const TSharedPtr<FServiceTestRun> Pinned = WeakRun.Pin())
			    {
				    Pinned->Accept.Set(Result);
			    }
		    }
		);
	}

	/** Download info for version 1.0.0. */
	void GetLink(const FString& ItemId, const bool bPartOnDisk = false)
	{
		Service->GetDownloadInfo(ItemId, TEXT("1.0.0"), TEXT("MetaHumanSDK"), bPartOnDisk, OnLink());
	}

	TReply<FArtifactItemInfo> ItemInfo;
	TReply<FArtifactLink> Link;
	TReply<FArtifactAgreement> Agreement;
	TReply<FArtifactAgreementCheck> Check;
	FAcceptReply Accept;
};

/** The value of the last reply, or null with a test error when the call failed. */
template<typename TValue>
const TValue* ExpectValue(FServiceTestRun& Run, const TReply<TValue>& Reply, const FString& What)
{
	if (!Reply.Value.IsSet())
	{
		const FString Why = Reply.Error.IsSet() ? DescribeError(Reply.Error.GetValue()) : FString(TEXT("no value and no error"));
		Run.Test.AddError(FString::Printf(TEXT("%s: the call failed: %s."), *What, *Why));
		return nullptr;
	}
	return &Reply.Value.GetValue();
}

/** The error the client makes when there is no token. */
void CheckSignedOut(FServiceTestRun& Run, const FString& What, const FReplyBase& Reply)
{
	if (CheckError(Run.Test, What, Reply.Error, EArtifactOutcome::NotSignedIn, 0))
	{
		Run.Test.TestEqual(*(What + TEXT(": Detail")), Reply.Error->Detail, FString(TEXT("Not signed in")));
	}
	Run.Test.TestEqual(*(What + TEXT(": one callback")), Reply.Fired, 1);
}

/** Returns the token until the mock logs a request, then empty. */
FArtifactTokenGetter TokenUntilFirstRequest(const TSharedRef<FServiceTestRun>& Run, const FString& Token)
{
	const TWeakPtr<FServiceTestRun> WeakRun = Run;
	return [WeakRun, Token]()
	{
		const TSharedPtr<FServiceTestRun> Pinned = WeakRun.Pin();
		if (!Pinned.IsValid())
		{
			return FString();
		}
		TArray<FArtifactMockRequest> Seen;
		Pinned->Mock.GetRequests(Seen);
		return Seen.IsEmpty() ? Token : FString();
	};
}

/** One expected service error, on download-info. Name is the item id of its fault rule. */
struct FErrorRow
{
	const TCHAR* Name;

	/** The fault rule's effect keys, single-quoted JSON without braces. */
	const TCHAR* Fault;

	int32 HttpStatus;
	EArtifactOutcome Outcome;
	const TCHAR* Detail;
	const TCHAR* Message;
	int32 AgreementCount;
};

// clang-format off
const FErrorRow ErrorRows[] = {
	// A known code picks the outcome.
	{ TEXT("agreement-not-accepted"), TEXT("'status':403,'code':'agreement_not_accepted','detail':'Accept the licence.'"),
	  403, EArtifactOutcome::LicenseRequired, TEXT("HTTP 403, agreement_not_accepted: Accept the licence."), TEXT("Accept the licence."), 0 },
	{ TEXT("token-invalid"), TEXT("'status':401,'code':'token_invalid','detail':'Invalid access token.'"),
	  401, EArtifactOutcome::NotSignedIn, TEXT("HTTP 401, token_invalid: Invalid access token."), TEXT("Invalid access token."), 0 },
	{ TEXT("country-restricted"), TEXT("'status':451,'code':'country_restricted','detail':'Not in your country.'"),
	  451, EArtifactOutcome::Refused, TEXT("HTTP 451, country_restricted: Not in your country."), TEXT("Not in your country."), 0 },
	{ TEXT("disabled"), TEXT("'status':403,'code':'disabled'"),
	  403, EArtifactOutcome::NotFound, TEXT("HTTP 403, disabled: Injected error."), TEXT("Injected error."), 0 },
	{ TEXT("withdrawn"), TEXT("'status':410,'code':'withdrawn'"),
	  410, EArtifactOutcome::NotFound, TEXT("HTTP 410, withdrawn: Injected error."), TEXT("Injected error."), 0 },

	// A code this client does not know: by status, and not in Detail.
	{ TEXT("new-code-418"), TEXT("'status':418,'code':'brand_new'"),
	  418, EArtifactOutcome::ServiceError, TEXT("HTTP 418: Injected error."), TEXT("Injected error."), 0 },

	// Without a code, as gamedev today.
	{ TEXT("nocode-401"), TEXT("'status':401,'detail':'Invalid access token.'"),
	  401, EArtifactOutcome::NotSignedIn, TEXT("HTTP 401: Invalid access token."), TEXT("Invalid access token."), 0 },
	{ TEXT("nocode-403"), TEXT("'status':403,'detail':'This file is not available in your region.'"),
	  403, EArtifactOutcome::Refused, TEXT("HTTP 403: This file is not available in your region."), TEXT("This file is not available in your region."), 0 },
	{ TEXT("nocode-451"), TEXT("'status':451,'detail':'Not here.'"),
	  451, EArtifactOutcome::Refused, TEXT("HTTP 451: Not here."), TEXT("Not here."), 0 },
	{ TEXT("nocode-404"), TEXT("'status':404,'detail':'Not found.'"),
	  404, EArtifactOutcome::NotFound, TEXT("HTTP 404: Not found."), TEXT("Not found."), 0 },
	{ TEXT("nocode-410"), TEXT("'status':410,'detail':'Gone.'"),
	  410, EArtifactOutcome::NotFound, TEXT("HTTP 410: Gone."), TEXT("Gone."), 0 },
	{ TEXT("nocode-502"), TEXT("'status':502,'detail':'Bad gateway.'"),
	  502, EArtifactOutcome::ServiceError, TEXT("HTTP 502: Bad gateway."), TEXT("Bad gateway."), 0 },
	{ TEXT("nocode-503"), TEXT("'status':503,'retryAfter':20"),
	  503, EArtifactOutcome::ServiceError, TEXT("HTTP 503"), TEXT(""), 0 },
};
// clang-format on

void CheckErrorRow(FServiceTestRun& Run, const FErrorRow& Row)
{
	FAutomationTestBase& Test = Run.Test;
	const FString Prefix = FString::Printf(TEXT("Row '%s'"), Row.Name);
	if (!CheckError(Test, Prefix, Run.Link.Error, Row.Outcome, Row.HttpStatus))
	{
		return;
	}
	const FArtifactError& Error = Run.Link.Error.GetValue();
	const FString Seen = FString::Printf(TEXT("%s (%s)"), *Prefix, *DescribeError(Error));
	Test.TestEqual(*(Seen + TEXT(": Detail")), Error.Detail, FString(Row.Detail));
	Test.TestEqual(*(Seen + TEXT(": ServiceMessage")), Error.ServiceMessage, FString(Row.Message));
	Test.TestEqual(*(Seen + TEXT(": Agreements")), Error.Agreements.Num(), Row.AgreementCount);

	// One request, no retry.
	const TArray<FArtifactMockRequest> Requests = Run.Requests(TEXT("download-info"));
	if (Test.TestEqual(*FString::Printf(TEXT("%s: one request, saw %s"), *Prefix, *DescribeRequests(Requests)), Requests.Num(), 1))
	{
		Test.TestEqual(*(Prefix + TEXT(": item id in the request")), Requests[0].Id, FString(Row.Name));
		Test.TestEqual(*(Prefix + TEXT(": mock status")), Requests[0].Status, Row.HttpStatus);
	}
}
} // namespace UE::ArtifactDownloadManager::ServiceTestPrivate

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactHttpLinkIsRefusedTest, "ArtifactDownloadManager.HttpLinkIsRefused", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactHttpLinkIsRefusedTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::ServiceTestPrivate;

	// A custom service URL over plain http is refused. The URL is not logged.
	AddExpectedErrorPlain(TEXT("The custom service URL must start with https://"), EAutomationExpectedErrorFlags::Contains, 1);
	UArtifactDownloadManagerSettings* const Settings = NewObject<UArtifactDownloadManagerSettings>();
	Settings->Environment = EArtifactServiceEnvironment::CustomUrl;
	Settings->CustomUrl = TEXT("http://cdn.example.com");
	FString Url;
	TestFalse(TEXT("A custom http URL is refused"), Settings->GetServiceUrl(Url));
	TestTrue(TEXT("A refused custom URL gives no URL"), Url.IsEmpty());
	Settings->CustomUrl = TEXT("https://cdn.example.com/");
	TestTrue(TEXT("A custom https URL is used"), Settings->GetServiceUrl(Url));
	TestEqual(TEXT("The custom https URL"), Url, FString(TEXT("https://cdn.example.com")));

	// download-info hands out a plain http link to another host.
	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this);
	const FString Config = Json(TEXT("{'items':{'mh':{'files':[{'version':'1.0.0','size':8}]}},")
	                                TEXT("'faults':[{'call':'download-info','id':'mh','linkUrl':'http://cdn.example.com/mh.bin?cf_token=adm-link'}]}"));
	if (!Run->StartMock(Config, FixedToken(SecretToken)))
	{
		return false;
	}

	Run->Call(
	    TEXT("Link over http"),
	    [Run]()
	    {
		    Run->Mock.ClearRequests();
		    Run->GetLink(TEXT("mh"));
	    },
	    Run->Link,
	    [Run]()
	    {
		    if (CheckError(Run->Test, TEXT("Link over http"), Run->Link.Error, EArtifactOutcome::ServiceError, 200))
		    {
			    Run->Test.TestTrue(
			        *FString::Printf(TEXT("Link over http: Detail names the origin, saw '%s'"), *Run->Link.Error->Detail),
			        Run->Link.Error->Detail.Contains(TEXT("link is not https: http://cdn.example.com"))
			    );
		    }
		    const TArray<FArtifactMockRequest> Requests = Run->Requests(TEXT("storage"));
		    Run->Test.TestEqual(TEXT("Link over http: nothing fetched"), Requests.Num(), 0);
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactServiceErrorMappingTest, "ArtifactDownloadManager.Service.ErrorMapping", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceErrorMappingTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::ServiceTestPrivate;

	// No retries: the 5xx rows map at once.
	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this, WithRetries(0));

	FString Faults;
	for (const FErrorRow& Row : ErrorRows)
	{
		Faults += FString::Printf(TEXT("%s{'call':'download-info','id':'%s',%s}"), Faults.IsEmpty() ? TEXT("") : TEXT(","), Row.Name, Row.Fault);
	}
	if (!Run->StartMock(Json(FString::Printf(TEXT("{'faults':[%s]}"), *Faults)), FixedToken(SecretToken)))
	{
		return false;
	}

	for (const FErrorRow& Row : ErrorRows)
	{
		const FErrorRow* RowPtr = &Row;
		Run->Call(
		    Row.Name,
		    [Run, RowPtr]()
		    {
			    Run->Mock.ClearRequests();
			    Run->GetLink(RowPtr->Name);
		    },
		    Run->Link,
		    [Run, RowPtr]()
		    {
			    CheckErrorRow(*Run, *RowPtr);
		    }
		);
	}
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactServiceOfflineTest, "ArtifactDownloadManager.Service.Offline", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceOfflineTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::ServiceTestPrivate;

	// Status retries on, so only the connection limit of 0 keeps this fast.
	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this, WithRetries(3));
	if (!Run->StartMock(TEXT("{}"), FixedToken(SecretToken)))
	{
		return false;
	}

	Run->Call(
	    TEXT("Item info with the mock stopped"),
	    [Run]()
	    {
		    // The port is known, nothing listens on it any more.
		    Run->Mock.Stop();
		    Run->Service->FetchItemInfo(TEXT("mh"), Run->OnItemInfo());
	    },
	    Run->ItemInfo,
	    [Run]()
	    {
		    if (CheckError(Run->Test, TEXT("Connection failure"), Run->ItemInfo.Error, EArtifactOutcome::Offline, 0))
		    {
			    Run->Test.TestTrue(TEXT("Connection failure: Detail says no reply"), Run->ItemInfo.Error->Detail.StartsWith(TEXT("No reply")));
		    }
		    Run->Test.TestTrue(
		        *FString::Printf(TEXT("Connection failure: not retried (%.1f s)"), Run->ItemInfo.ElapsedSeconds()),
		        Run->ItemInfo.ElapsedSeconds() < OfflineMaxSeconds
		    );
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactServiceRetriesThenSucceedsTest,
    "ArtifactDownloadManager.Service.RetriesThenSucceeds",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceRetriesThenSucceedsTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::ServiceTestPrivate;

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this, WithRetries(3));
	const FString Config = Json(TEXT("{'items':{'flaky':{'files':[{'version':'1.0.0','size':8}]}},")
	                                TEXT("'faults':[{'call':'item','id':'flaky','status':500,'times':2}]}"));
	if (!Run->StartMock(Config, FixedToken(SecretToken)))
	{
		return false;
	}

	// Default backoff: 2 to 4 s, then 4 to 8 s.
	Run->Call(
	    TEXT("Item info after two 500s"),
	    [Run]()
	    {
		    Run->Service->FetchItemInfo(TEXT("flaky"), Run->OnItemInfo());
	    },
	    Run->ItemInfo,
	    [Run]()
	    {
		    FAutomationTestBase& Test = Run->Test;
		    if (const FArtifactItemInfo* Info = ExpectValue(*Run, Run->ItemInfo, TEXT("Third attempt")))
		    {
			    Test.TestEqual(TEXT("Third attempt: item id"), Info->Id, FString(TEXT("flaky")));
			    Test.TestEqual(TEXT("Third attempt: files"), Info->Files.Num(), 1);
		    }
		    const TArray<FArtifactMockRequest> Requests = Run->Requests(TEXT("item"));
		    if (Test.TestEqual(*FString::Printf(TEXT("Three requests in the mock's log, saw %s"), *DescribeRequests(Requests)), Requests.Num(), 3))
		    {
			    Test.TestEqual(TEXT("First reply"), Requests[0].Status, 500);
			    Test.TestEqual(TEXT("Second reply"), Requests[1].Status, 500);
			    Test.TestEqual(TEXT("Third reply"), Requests[2].Status, 200);
		    }
	    },
	    30.0
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactServiceRetryAfterTest, "ArtifactDownloadManager.Service.RetryAfter", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceRetryAfterTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::ServiceTestPrivate;

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this, WithRetries(3));

	// As the service: no body, the wait in the header only.
	const FString Config = Json(TEXT("{'items':{'busy':{'files':[{'version':'1.0.0','size':8}]}},")
	                                TEXT("'faults':[{'call':'download-info','id':'busy','status':503,'retryAfter':5,'times':1}]}"));
	if (!Run->StartMock(Config, FixedToken(SecretToken)))
	{
		return false;
	}

	Run->Call(
	    TEXT("Download info after a 503 with Retry-After"),
	    [Run]()
	    {
		    Run->Mock.ClearRequests();
		    Run->GetLink(TEXT("busy"));
	    },
	    Run->Link,
	    [Run]()
	    {
		    FAutomationTestBase& Test = Run->Test;
		    ExpectValue(*Run, Run->Link, TEXT("Retry-After"));
		    const TArray<FArtifactMockRequest> Requests = Run->Requests(TEXT("download-info"));
		    if (Test.TestEqual(*FString::Printf(TEXT("Retry-After: two requests, saw %s"), *DescribeRequests(Requests)), Requests.Num(), 2))
		    {
			    Test.TestEqual(TEXT("Retry-After: first reply"), Requests[0].Status, 503);
			    Test.TestEqual(TEXT("Retry-After: second reply"), Requests[1].Status, 200);
		    }
		    // Backoff would be 2 to 4 s.
		    const double Elapsed = Run->Link.ElapsedSeconds();
		    Test.TestTrue(
		        *FString::Printf(TEXT("Retry-After: waited for Retry-After, not the backoff: %.2f s"), Elapsed),
		        Elapsed >= RetryAfterSeconds - 0.5 && Elapsed < RetryAfterSeconds + 3.0
		    );
	    },
	    RetryAfterSeconds + 15.0
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactServiceNotFoundWithPartTest,
    "ArtifactDownloadManager.Service.NotFoundWithPart",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceNotFoundWithPartTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::ServiceTestPrivate;

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this, WithRetries(3));

	// No item 'gone': every call is a 404. Retry-After keeps the retries short.
	const FString Config = Json(TEXT("{'faults':[{'call':'download-info','id':'gone','status':404,'detail':'Not found.','retryAfter':1}]}"));
	if (!Run->StartMock(Config, FixedToken(SecretToken)))
	{
		return false;
	}

	Run->Call(
	    TEXT("404 with a part on disk"),
	    [Run]()
	    {
		    Run->Mock.ClearRequests();
		    Run->GetLink(TEXT("gone"), true);
	    },
	    Run->Link,
	    [Run]()
	    {
		    CheckError(Run->Test, TEXT("Part on disk"), Run->Link.Error, EArtifactOutcome::NotFound, 404);
		    const TArray<FArtifactMockRequest> Requests = Run->Requests(TEXT("download-info"));
		    Run->Test.TestEqual(*FString::Printf(TEXT("Part on disk: retried 3 times, saw %s"), *DescribeRequests(Requests)), Requests.Num(), 4);
	    },
	    60.0
	);

	Run->Call(
	    TEXT("404 with no part"),
	    [Run]()
	    {
		    Run->Mock.ClearRequests();
		    Run->GetLink(TEXT("gone"));
	    },
	    Run->Link,
	    [Run]()
	    {
		    CheckError(Run->Test, TEXT("No part"), Run->Link.Error, EArtifactOutcome::NotFound, 404);
		    const TArray<FArtifactMockRequest> Requests = Run->Requests(TEXT("download-info"));
		    Run->Test.TestEqual(*FString::Printf(TEXT("No part: one request, saw %s"), *DescribeRequests(Requests)), Requests.Num(), 1);
	    }
	);

	Run->Call(
	    TEXT("Item info 404 is never retried"),
	    [Run]()
	    {
		    Run->Mock.ClearRequests();
		    Run->Service->FetchItemInfo(TEXT("gone"), Run->OnItemInfo());
	    },
	    Run->ItemInfo,
	    [Run]()
	    {
		    const TArray<FArtifactMockRequest> Requests = Run->Requests(TEXT("item"));
		    Run->Test.TestEqual(*FString::Printf(TEXT("Item info 404: one request, saw %s"), *DescribeRequests(Requests)), Requests.Num(), 1);
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactServiceDownloadInfoTest, "ArtifactDownloadManager.Service.DownloadInfo", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceDownloadInfoTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::ServiceTestPrivate;

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this);

	// The mock answers 1.2.1 for ^1.0.0. Item mh-cdn hands out an https link.
	const FString Config =
	    Json(TEXT("{'agreements':{'eula':{'version':2,'body':'Text of eula'}},'items':{")
	             TEXT("'mh':{'ranges':{'^1.0.0':'1.2.1'},'files':[{'version':'1.1.0','size':10},{'version':'1.2.0','size':20},")
	                 TEXT("{'version':'1.2.1','size':30},{'version':'2.0.0','size':40}]},") TEXT("'mh-cdn':{'files':[{'version':'1.0.0','size':5}]},")
	                     TEXT("'mh-eula':{'agreements':['eula'],'files':[{'version':'1.0.0','size':5}]}},")
	                         TEXT("'faults':[{'call':'download-info','id':'mh-cdn','linkUrl':'https://cdn.example.com/mh.bin?cf_token=abc'}]}"));
	if (!Run->StartMock(Config, FixedToken(SecretToken)))
	{
		return false;
	}

	Run->Call(
	    TEXT("Range ^1.0.0"),
	    [Run]()
	    {
		    Run->Service->GetDownloadInfo(TEXT("mh"), TEXT("^1.0.0"), TEXT("MetaHumanSDK"), false, Run->OnLink());
	    },
	    Run->Link,
	    [Run]()
	    {
		    FAutomationTestBase& Test = Run->Test;
		    if (const FArtifactLink* LinkValue = ExpectValue(*Run, Run->Link, TEXT("Range ^1.0.0")))
		    {
			    Test.TestEqual(TEXT("Range ^1.0.0: the service's pick"), LinkValue->Version, FString(TEXT("1.2.1")));
			    Test.TestEqual(TEXT("Range ^1.0.0: size of 1.2.1"), LinkValue->Size, static_cast<int64>(30));
			    Test.TestFalse(TEXT("Range ^1.0.0: sha256"), LinkValue->Sha256.IsEmpty());
			    Test.TestTrue(TEXT("Range ^1.0.0: the mock's http link to 127.0.0.1 is kept"), LinkValue->Url.StartsWith(TEXT("http://127.0.0.1:")));
		    }
	    }
	);

	Run->Call(
	    TEXT("Exact version"),
	    [Run]()
	    {
		    Run->Service->GetDownloadInfo(TEXT("mh"), TEXT("1.2.0"), TEXT("MetaHumanSDK"), false, Run->OnLink());
	    },
	    Run->Link,
	    [Run]()
	    {
		    if (const FArtifactLink* LinkValue = ExpectValue(*Run, Run->Link, TEXT("Exact 1.2.0")))
		    {
			    Run->Test.TestEqual(TEXT("Exact 1.2.0: version"), LinkValue->Version, FString(TEXT("1.2.0")));
			    Run->Test.TestEqual(TEXT("Exact 1.2.0: size"), LinkValue->Size, static_cast<int64>(20));
		    }
	    }
	);

	Run->Call(
	    TEXT("An https link"),
	    [Run]()
	    {
		    Run->GetLink(TEXT("mh-cdn"));
	    },
	    Run->Link,
	    [Run]()
	    {
		    if (const FArtifactLink* LinkValue = ExpectValue(*Run, Run->Link, TEXT("https link")))
		    {
			    Run->Test.TestEqual(TEXT("https link: url"), LinkValue->Url, FString(TEXT("https://cdn.example.com/mh.bin?cf_token=abc")));
		    }
	    }
	);

	Run->Call(
	    TEXT("Version nobody has"),
	    [Run]()
	    {
		    Run->Service->GetDownloadInfo(TEXT("mh"), TEXT("3.0.0"), TEXT("MetaHumanSDK"), false, Run->OnLink());
	    },
	    Run->Link,
	    [Run]()
	    {
		    CheckError(Run->Test, TEXT("Version 3.0.0"), Run->Link.Error, EArtifactOutcome::NotFound, 404);
	    }
	);

	Run->Call(
	    TEXT("Item with an agreement not accepted"),
	    [Run]()
	    {
		    Run->GetLink(TEXT("mh-eula"));
	    },
	    Run->Link,
	    [Run]()
	    {
		    FAutomationTestBase& Test = Run->Test;
		    if (CheckError(Test, TEXT("Agreement not accepted"), Run->Link.Error, EArtifactOutcome::LicenseRequired, 403))
		    {
			    // As gamedev: the code and a sentence, no list.
			    const FArtifactError& Error = Run->Link.Error.GetValue();
			    Test.TestTrue(
			        *FString::Printf(TEXT("Agreement not accepted: Detail has the code, saw '%s'"), *Error.Detail),
			        Error.Detail.StartsWith(TEXT("HTTP 403, agreement_not_accepted: Show the user version 2 of the agreement eula"))
			    );
			    Test.TestEqual(TEXT("Agreement not accepted: no agreements listed"), Error.Agreements.Num(), 0);
		    }
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactServiceItemInfoTest, "ArtifactDownloadManager.Service.ItemInfo", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceItemInfoTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::ServiceTestPrivate;

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this);
	const FString Config =
	    Json(TEXT("{'agreements':{'eula-a':{'version':1},'eula-b':{'version':3}},'items':{")
	             TEXT("'three':{'agreements':['eula-a','eula-b'],'files':[{'version':'1.9.0','size':10},")
	                 TEXT("{'version':'1.2.1','size':300,'labels':['LIVE']},{'version':'1.10.0','size':20}]},")
	                     TEXT("'newest':{'files':[{'version':'1.0.0','size':1},{'version':'2.0.0','size':2,'labels':['LIVE']}]},")
	                         TEXT("'nolive':{'files':[{'version':'1.0.0','size':1},{'version':'1.1.0','size':2,'labels':['BETA']}]}}}"));
	if (!Run->StartMock(Config, FixedToken(SecretToken)))
	{
		return false;
	}

	// LIVE on an older file: the label decides, not the version.
	Run->Call(
	    TEXT("Item with three versions"),
	    [Run]()
	    {
		    Run->Service->FetchItemInfo(TEXT("three"), Run->OnItemInfo());
	    },
	    Run->ItemInfo,
	    [Run]()
	    {
		    FAutomationTestBase& Test = Run->Test;
		    const FArtifactItemInfo* Info = ExpectValue(*Run, Run->ItemInfo, TEXT("Three versions"));
		    if (!Info)
		    {
			    return;
		    }
		    Test.TestEqual(TEXT("Three versions: id"), Info->Id, FString(TEXT("three")));
		    if (Test.TestTrue(TEXT("Three versions: live version is set"), Info->LiveVersion.IsSet()))
		    {
			    Test.TestEqual(TEXT("Three versions: live version"), Info->LiveVersion.GetValue(), FString(TEXT("1.2.1")));
		    }

		    struct FExpectedFile
		    {
			    const TCHAR* Version;
			    int64 Size;
		    };
		    // In the service's order.
		    const FExpectedFile ExpectedFiles[] = {
			    { TEXT("1.9.0"),  10  },
			    { TEXT("1.2.1"),  300 },
			    { TEXT("1.10.0"), 20  },
		    };
		    if (Test.TestEqual(TEXT("Three versions: file count"), Info->Files.Num(), 3))
		    {
			    for (int32 Index = 0; Index < 3; ++Index)
			    {
				    const FArtifactFileInfo& File = Info->Files[Index];
				    Test.TestEqual(*FString::Printf(TEXT("Three versions: file %d"), Index), File.Version, FString(ExpectedFiles[Index].Version));
				    Test.TestEqual(*FString::Printf(TEXT("Three versions: size of %s"), *File.Version), File.Size, ExpectedFiles[Index].Size);
				    Test.TestFalse(*FString::Printf(TEXT("Three versions: sha256 of %s"), *File.Version), File.Sha256.IsEmpty());
			    }
		    }

		    if (Test.TestEqual(TEXT("Three versions: agreement ids"), Info->Agreements.Num(), 2))
		    {
			    Test.TestEqual(TEXT("Three versions: first agreement id"), Info->Agreements[0].Id, FString(TEXT("eula-a")));
			    Test.TestEqual(TEXT("Three versions: second agreement id"), Info->Agreements[1].Id, FString(TEXT("eula-b")));
			    Test.TestEqual(TEXT("Three versions: ids only, no version yet"), Info->Agreements[0].Version, 0);
			    Test.TestTrue(TEXT("Three versions: ids only, no text yet"), Info->Agreements[0].Text.IsEmpty());
		    }
	    }
	);

	Run->Call(
	    TEXT("Item with the newest file live"),
	    [Run]()
	    {
		    Run->Service->FetchItemInfo(TEXT("newest"), Run->OnItemInfo());
	    },
	    Run->ItemInfo,
	    [Run]()
	    {
		    const FArtifactItemInfo* Info = ExpectValue(*Run, Run->ItemInfo, TEXT("Newest live"));
		    if (Info && Run->Test.TestTrue(TEXT("Newest live: live version is set"), Info->LiveVersion.IsSet()))
		    {
			    Run->Test.TestEqual(TEXT("Newest live: live version"), Info->LiveVersion.GetValue(), FString(TEXT("2.0.0")));
		    }
	    }
	);

	Run->Call(
	    TEXT("Item with nothing live"),
	    [Run]()
	    {
		    Run->Service->FetchItemInfo(TEXT("nolive"), Run->OnItemInfo());
	    },
	    Run->ItemInfo,
	    [Run]()
	    {
		    if (const FArtifactItemInfo* Info = ExpectValue(*Run, Run->ItemInfo, TEXT("Nothing live")))
		    {
			    Run->Test.TestFalse(TEXT("Nothing live: no live version"), Info->LiveVersion.IsSet());
			    Run->Test.TestEqual(TEXT("Nothing live: files still listed"), Info->Files.Num(), 2);
			    Run->Test.TestEqual(TEXT("Nothing live: no agreements"), Info->Agreements.Num(), 0);
		    }
	    }
	);

	Run->Call(
	    TEXT("Item id typo"),
	    [Run]()
	    {
		    Run->Service->FetchItemInfo(TEXT("missing"), Run->OnItemInfo());
	    },
	    Run->ItemInfo,
	    [Run]()
	    {
		    CheckError(Run->Test, TEXT("Item id typo"), Run->ItemInfo.Error, EArtifactOutcome::NotFound, 404);
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactServiceTokenAccessTest, "ArtifactDownloadManager.Service.TokenAccess", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceTokenAccessTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::ServiceTestPrivate;

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this);
	const FString Config = Json(TEXT("{'agreements':{'eula':{'version':2,'body':'x'}},'items':{'mh':{'files':[{'version':'1.0.0','size':1}]}},")
	                                TEXT("'faults':[{'call':'item','id':'mh','status':401,'detail':'Invalid access token.'}]}"));
	if (!Run->StartMock(Config, FixedToken(FString())))
	{
		return false;
	}

	Run->Then(
	    TEXT("Empty getter"),
	    [Run]()
	    {
		    Run->Test.TestFalse(TEXT("Empty getter: HasToken"), Run->Service->HasToken());
		    Run->Mock.ClearRequests();
	    }
	);

	// Signed in only: no call goes out without a token.
	Run->Call(
	    TEXT("Item info without a token"),
	    [Run]()
	    {
		    Run->Service->FetchItemInfo(TEXT("mh"), Run->OnItemInfo());
	    },
	    Run->ItemInfo,
	    [Run]()
	    {
		    CheckSignedOut(*Run, TEXT("Item info without a token"), Run->ItemInfo);
	    }
	);

	Run->Call(
	    TEXT("Download info without a token"),
	    [Run]()
	    {
		    Run->GetLink(TEXT("mh"));
	    },
	    Run->Link,
	    [Run]()
	    {
		    CheckSignedOut(*Run, TEXT("Download info without a token"), Run->Link);
	    }
	);

	Run->Call(
	    TEXT("Agreement without a token"),
	    [Run]()
	    {
		    Run->Service->FetchAgreement(TEXT("eula"), Run->OnAgreement());
	    },
	    Run->Agreement,
	    [Run]()
	    {
		    CheckSignedOut(*Run, TEXT("Agreement without a token"), Run->Agreement);
	    }
	);

	Run->Call(
	    TEXT("Check without a token"),
	    [Run]()
	    {
		    Run->Service->CheckAgreement(TEXT("eula"), Run->OnCheck());
	    },
	    Run->Check,
	    [Run]()
	    {
		    CheckSignedOut(*Run, TEXT("Check without a token"), Run->Check);
	    }
	);

	Run->Call(
	    TEXT("Accept without a token"),
	    [Run]()
	    {
		    Run->Service->AcceptAgreement(TEXT("eula"), 2, Run->OnAccept());
	    },
	    Run->Accept,
	    [Run]()
	    {
		    CheckSignedOut(*Run, TEXT("Accept without a token"), Run->Accept);
		    const TArray<FArtifactMockRequest> Requests = Run->Requests();
		    Run->Test.TestEqual(*FString::Printf(TEXT("No token: the mock saw nothing, saw %s"), *DescribeRequests(Requests)), Requests.Num(), 0);
	    }
	);

	// The service refuses the token.
	Run->Call(
	    TEXT("Item info with an invalid token"),
	    [Run]()
	    {
		    Run->NewService(FixedToken(SecretToken));
		    Run->Service->FetchItemInfo(TEXT("mh"), Run->OnItemInfo());
	    },
	    Run->ItemInfo,
	    [Run]()
	    {
		    if (CheckError(Run->Test, TEXT("Invalid token"), Run->ItemInfo.Error, EArtifactOutcome::NotSignedIn, 401))
		    {
			    Run->Test.TestEqual(TEXT("Invalid token: Detail"), Run->ItemInfo.Error->Detail, FString(TEXT("HTTP 401: Invalid access token.")));
		    }
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactServiceAgreementsTest, "ArtifactDownloadManager.Service.Agreements", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceAgreementsTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::ServiceTestPrivate;

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this);
	const FString Config = Json(TEXT("{'agreements':{'eula':{'version':2,'body':'Text of eula'}},'accepted':{'eula':1}}"));
	if (!Run->StartMock(Config, FixedToken(SecretToken)))
	{
		return false;
	}

	Run->Call(
	    TEXT("Fetch agreement"),
	    [Run]()
	    {
		    Run->Service->FetchAgreement(TEXT("eula"), Run->OnAgreement());
	    },
	    Run->Agreement,
	    [Run]()
	    {
		    if (const FArtifactAgreement* AgreementValue = ExpectValue(*Run, Run->Agreement, TEXT("Fetch agreement")))
		    {
			    Run->Test.TestEqual(TEXT("Fetch agreement: id"), AgreementValue->Id, FString(TEXT("eula")));
			    Run->Test.TestEqual(TEXT("Fetch agreement: version"), AgreementValue->Version, 2);
			    Run->Test.TestEqual(TEXT("Fetch agreement: text from body"), AgreementValue->Text, FString(TEXT("Text of eula")));
		    }
	    }
	);

	Run->Call(
	    TEXT("Check with an older version accepted"),
	    [Run]()
	    {
		    Run->Service->CheckAgreement(TEXT("eula"), Run->OnCheck());
	    },
	    Run->Check,
	    [Run]()
	    {
		    if (const FArtifactAgreementCheck* CheckValue = ExpectValue(*Run, Run->Check, TEXT("Check before accept")))
		    {
			    Run->Test.TestEqual(TEXT("Check before accept: current version"), CheckValue->Version, 2);
			    Run->Test.TestFalse(TEXT("Check before accept: version 1 does not count"), CheckValue->bAccepted);
		    }
	    }
	);

	Run->Call(
	    TEXT("Accept"),
	    [Run]()
	    {
		    Run->Mock.ClearRequests();
		    Run->Service->AcceptAgreement(TEXT("eula"), 2, Run->OnAccept());
	    },
	    Run->Accept,
	    [Run]()
	    {
		    FAutomationTestBase& Test = Run->Test;
		    CheckError(Test, TEXT("Accept"), Run->Accept.Error, EArtifactOutcome::Ok);
		    const TArray<FArtifactMockRequest> Requests = Run->Requests(TEXT("agreement-accept"));
		    if (Test.TestEqual(*FString::Printf(TEXT("Accept: one request, saw %s"), *DescribeRequests(Requests)), Requests.Num(), 1))
		    {
			    Test.TestEqual(TEXT("Accept: agreement id"), Requests[0].Id, FString(TEXT("eula")));
			    Test.TestEqual(TEXT("Accept: 204"), Requests[0].Status, 204);
		    }
	    }
	);

	Run->Call(
	    TEXT("Check after accept"),
	    [Run]()
	    {
		    Run->Service->CheckAgreement(TEXT("eula"), Run->OnCheck());
	    },
	    Run->Check,
	    [Run]()
	    {
		    if (const FArtifactAgreementCheck* CheckValue = ExpectValue(*Run, Run->Check, TEXT("Check after accept")))
		    {
			    Run->Test.TestEqual(TEXT("Check after accept: current version"), CheckValue->Version, 2);
			    Run->Test.TestTrue(TEXT("Check after accept: accepted"), CheckValue->bAccepted);
		    }
	    }
	);

	Run->Call(
	    TEXT("Fetch an unknown agreement"),
	    [Run]()
	    {
		    Run->Service->FetchAgreement(TEXT("nope"), Run->OnAgreement());
	    },
	    Run->Agreement,
	    [Run]()
	    {
		    CheckError(Run->Test, TEXT("Unknown agreement"), Run->Agreement.Error, EArtifactOutcome::NotFound, 404);
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactServiceDestroyInFlightTest, "ArtifactDownloadManager.Service.DestroyInFlight", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceDestroyInFlightTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::ServiceTestPrivate;

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this);
	const FString Config =
	    Json(TEXT("{'items':{'slow':{'files':[{'version':'1.0.0','size':8}]}},") TEXT("'faults':[{'call':'item','id':'slow','delay':2}]}"));
	if (!Run->StartMock(Config, FixedToken(SecretToken)))
	{
		return false;
	}

	Run->Then(
	    TEXT("Call that the mock answers after 2 s"),
	    [Run]()
	    {
		    Run->Service->FetchItemInfo(TEXT("slow"), Run->OnItemInfo());
	    }
	);

	// The request has reached the mock, the reply is still 1.7 s away.
	Run->Pause(
	    0.3,
	    [Run]()
	    {
		    const TArray<FArtifactMockRequest> Requests = Run->Requests(TEXT("item"));
		    Run->Test.TestEqual(*FString::Printf(TEXT("The request is in flight, saw %s"), *DescribeRequests(Requests)), Requests.Num(), 1);
		    Run->Test.TestEqual(TEXT("No callback before the service is destroyed"), Run->ItemInfo.Fired, 0);
		    Run->Service.Reset();
	    }
	);

	Run->Pause(
	    3.0,
	    [Run]()
	    {
		    Run->Test.TestEqual(TEXT("No callback after the service is destroyed"), Run->ItemInfo.Fired, 0);
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactServiceTokenGoneAtRetryTest,
    "ArtifactDownloadManager.Service.TokenGoneAtRetry",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceTokenGoneAtRetryTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::ServiceTestPrivate;

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this, WithRetries(3));

	// Every first attempt gets a 503 with a short Retry-After.
	const FString Config = Json(TEXT("{'items':{'mh':{'files':[{'version':'1.0.0','size':8}]}},") TEXT("'agreements':{'eula':{'version':2,'body':'x'}},")
	                                TEXT("'faults':[{'call':'item','id':'mh','status':503,'retryAfter':1,'times':1},")
	                                    TEXT("{'call':'agreement-accept','id':'eula','status':503,'retryAfter':1,'times':1}]}"));
	if (!Run->StartMock(Config, FixedToken(FString())))
	{
		return false;
	}

	// The token is gone by the time the retry hook runs.
	Run->Call(
	    TEXT("Item info, signed out at the retry"),
	    [Run]()
	    {
		    Run->Mock.ClearRequests();
		    Run->NewService(TokenUntilFirstRequest(Run, SecretToken));
		    Run->Service->FetchItemInfo(TEXT("mh"), Run->OnItemInfo());
	    },
	    Run->ItemInfo,
	    [Run]()
	    {
		    CheckSignedOut(*Run, TEXT("Item info signed out"), Run->ItemInfo);
	    }
	);

	// Past the Retry-After: no second request may have arrived.
	Run->Pause(
	    1.5,
	    [Run]()
	    {
		    const TArray<FArtifactMockRequest> Requests = Run->Requests(TEXT("item"));
		    if (Run->Test.TestEqual(
		            *FString::Printf(TEXT("Item info signed out: one request only, saw %s"), *DescribeRequests(Requests)), Requests.Num(), 1
		        ))
		    {
			    Run->Test.TestEqual(TEXT("Item info signed out: first attempt got 503"), Requests[0].Status, 503);
		    }
		    Run->Test.TestEqual(TEXT("Item info signed out: still one callback"), Run->ItemInfo.Fired, 1);
	    }
	);

	Run->Call(
	    TEXT("Accept, signed out at the retry"),
	    [Run]()
	    {
		    Run->Mock.ClearRequests();
		    Run->NewService(TokenUntilFirstRequest(Run, SecretToken));
		    Run->Service->AcceptAgreement(TEXT("eula"), 2, Run->OnAccept());
	    },
	    Run->Accept,
	    [Run]()
	    {
		    CheckSignedOut(*Run, TEXT("Accept signed out"), Run->Accept);
	    }
	);

	Run->Pause(
	    1.5,
	    [Run]()
	    {
		    const TArray<FArtifactMockRequest> Requests = Run->Requests(TEXT("agreement-accept"));
		    if (Run->Test.TestEqual(*FString::Printf(TEXT("Accept signed out: one POST only, saw %s"), *DescribeRequests(Requests)), Requests.Num(), 1))
		    {
			    Run->Test.TestEqual(TEXT("Accept signed out: the POST got 503"), Requests[0].Status, 503);
		    }
		    Run->Test.TestEqual(TEXT("Accept signed out: still one callback"), Run->Accept.Fired, 1);
	    }
	);

	Run->Call(
	    TEXT("Check that nothing was accepted"),
	    [Run]()
	    {
		    Run->NewService(FixedToken(SecretToken));
		    Run->Service->CheckAgreement(TEXT("eula"), Run->OnCheck());
	    },
	    Run->Check,
	    [Run]()
	    {
		    if (const FArtifactAgreementCheck* CheckValue = ExpectValue(*Run, Run->Check, TEXT("Check after the failed accept")))
		    {
			    Run->Test.TestFalse(TEXT("Check after the failed accept: not accepted"), CheckValue->bAccepted);
		    }
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactServiceSignOutDuringWaitTest,
    "ArtifactDownloadManager.Service.SignOutDuringWait",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceSignOutDuringWaitTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::ServiceTestPrivate;

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this, WithRetries(1));

	// A 503 with a 2 s Retry-After. Only the sign-out can stop the retry.
	const FString Config = Json(TEXT("{'agreements':{'eula':{'version':2,'body':'x'}},")
	                                TEXT("'faults':[{'call':'agreement-accept','id':'eula','status':503,'retryAfter':2,'times':1}]}"));
	if (!Run->StartMock(Config, FixedToken(SecretToken)))
	{
		return false;
	}

	Run->Then(
	    TEXT("Accept that the mock answers 503"),
	    [Run]()
	    {
		    Run->Service->AcceptAgreement(TEXT("eula"), 2, Run->OnAccept());
	    }
	);

	// Halfway through the wait.
	Run->Pause(
	    1.0,
	    [Run]()
	    {
		    const TArray<FArtifactMockRequest> Requests = Run->Requests(TEXT("agreement-accept"));
		    if (Run->Test.TestEqual(*FString::Printf(TEXT("One POST before the sign-out, saw %s"), *DescribeRequests(Requests)), Requests.Num(), 1))
		    {
			    Run->Test.TestEqual(TEXT("The POST got 503"), Requests[0].Status, 503);
		    }
		    Run->Test.TestEqual(TEXT("No callback during the wait"), Run->Accept.Fired, 0);
		    Run->Service->HandleSignOut();
	    }
	);

	Run->Pause(
	    0.5,
	    [Run]()
	    {
		    CheckSignedOut(*Run, TEXT("Signed out during the wait"), Run->Accept);
	    }
	);

	// Past the Retry-After: the retry was never sent.
	Run->Pause(
	    2.5,
	    [Run]()
	    {
		    const TArray<FArtifactMockRequest> Requests = Run->Requests(TEXT("agreement-accept"));
		    Run->Test.TestEqual(*FString::Printf(TEXT("Still one POST, saw %s"), *DescribeRequests(Requests)), Requests.Num(), 1);
		    Run->Test.TestEqual(TEXT("Still one callback"), Run->Accept.Fired, 1);
	    }
	);

	Run->Call(
	    TEXT("Check that nothing was accepted"),
	    [Run]()
	    {
		    Run->Service->CheckAgreement(TEXT("eula"), Run->OnCheck());
	    },
	    Run->Check,
	    [Run]()
	    {
		    if (const FArtifactAgreementCheck* CheckValue = ExpectValue(*Run, Run->Check, TEXT("Check after the sign-out")))
		    {
			    Run->Test.TestFalse(TEXT("Check after the sign-out: not accepted"), CheckValue->bAccepted);
		    }
	    }
	);
	Run->Finish();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
