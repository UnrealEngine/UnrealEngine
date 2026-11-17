// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IHttpBase.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Optional.h"
#include "Misc/ScopeLock.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

#include "ArtifactDownloadManagerLimits.h"
#include "ArtifactDownloadManagerLimitsTestAccess.h"
#include "ArtifactDownloadManagerLog.h"
#include "ArtifactDownloadManagerTypes.h"
#include "ArtifactMockServer.h"
#include "ArtifactRequestChecks.h"
#include "ArtifactService.h"

// Service client tests against the Python mock, as timed latent steps.

namespace UE::ArtifactDownloadManager::ServiceTestPrivate
{
/** Longest wait for one reply when a step names no other limit. */
constexpr double StepTimeoutSeconds = 10.0;

/** Call timeout of the trickle test. The lowest allowed value keeps the run short. */
constexpr float TrickleTimeoutSeconds = 60.f;

/** Bearer token of most runs. Must never reach the log or an error. */
const TCHAR* const SecretToken = TEXT("adm-secret-token");

/** Configs in this file use single quotes. */
FString Json(const FString& SingleQuoted)
{
	return SingleQuoted.Replace(TEXT("'"), TEXT("\""));
}

FArtifactTokenGetter NoToken()
{
	return []()
	{
		return FString();
	};
}

FArtifactTokenGetter FixedToken(const FString& Token)
{
	return [Token]()
	{
		return Token;
	};
}

FString OutcomeName(const EArtifactOutcome Outcome)
{
	return UEnum::GetValueAsString(Outcome);
}

FString DescribeError(const FArtifactServiceError& Error)
{
	return FString::Printf(
	    TEXT("HTTP %d, reason %s, unreadable %d, code '%s', detail '%s', message '%s', retry after %d s, %d agreements, request id '%s'"),
	    Error.HttpStatus,
	    LexToString(Error.Reason),
	    Error.bUnreadable ? 1 : 0,
	    *Error.Code,
	    *Error.Detail,
	    *Error.ServiceMessage,
	    Error.RetryAfterSeconds,
	    Error.Agreements.Num(),
	    *Error.ServiceRequestId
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
		Text += FString::Printf(TEXT("[%s %s -> %d] "), *Request.Method, *Request.Path, Request.Status);
	}
	return Text;
}

/** True when the text holds a token, a bearer header or a signed link query. */
bool HasSecret(const FString& Text)
{
	return Text.Contains(SecretToken) || Text.Contains(TEXT("Bearer ")) || Text.Contains(TEXT("cf_token"));
}

bool CheckOutcome(FAutomationTestBase& Test, const FString& What, const EArtifactOutcome Actual, const EArtifactOutcome Expected)
{
	if (Actual == Expected)
	{
		return true;
	}
	Test.AddError(FString::Printf(TEXT("%s: outcome is %s, expected %s."), *What, *OutcomeName(Actual), *OutcomeName(Expected)));
	return false;
}

bool CheckSha256(FAutomationTestBase& Test, const FString& What, const FString& Sha256)
{
	bool bHex = Sha256.Len() == 64;
	for (const TCHAR Char : Sha256)
	{
		bHex = bHex && FChar::IsHexDigit(Char) && !FChar::IsUpper(Char);
	}
	return Test.TestTrue(*FString::Printf(TEXT("%s: sha256 is 64 lowercase hex digits, got '%s'"), *What, *Sha256), bHex);
}

/** Puts the limits back when the run ends, pass or fail. */
class FLimitsGuard
{
	using FLimitsAccess = FArtifactDownloadManagerLimitsTestAccess;

public:
	FLimitsGuard()
	{
		UArtifactDownloadManagerLimits* Limits = GetMutableDefault<UArtifactDownloadManagerLimits>();
		SavedRetries = FLimitsAccess::ServiceCallRetries(*Limits);
		SavedTimeoutSeconds = FLimitsAccess::ServiceCallTimeoutSeconds(*Limits);
	}

	~FLimitsGuard()
	{
		UArtifactDownloadManagerLimits* Limits = GetMutableDefault<UArtifactDownloadManagerLimits>();
		FLimitsAccess::ServiceCallRetries(*Limits) = SavedRetries;
		FLimitsAccess::ServiceCallTimeoutSeconds(*Limits) = SavedTimeoutSeconds;
	}

	FLimitsGuard(const FLimitsGuard&) = delete;
	FLimitsGuard& operator=(const FLimitsGuard&) = delete;

	void SetRetries(const int32 Retries) const
	{
		FLimitsAccess::ServiceCallRetries(*GetMutableDefault<UArtifactDownloadManagerLimits>()) = Retries;
	}

	void SetTimeoutSeconds(const float Seconds) const
	{
		FLimitsAccess::ServiceCallTimeoutSeconds(*GetMutableDefault<UArtifactDownloadManagerLimits>()) = Seconds;
	}

private:
	int32 SavedRetries = 0;
	float SavedTimeoutSeconds = 0.f;
};

/** Keeps the module's log lines while a run lives. */
class FServiceLogCapture : public FOutputDevice
{
public:
	FServiceLogCapture()
	{
		GLog->AddOutputDevice(this);
	}

	virtual ~FServiceLogCapture() override
	{
		GLog->RemoveOutputDevice(this);
	}

	FServiceLogCapture(const FServiceLogCapture&) = delete;
	FServiceLogCapture& operator=(const FServiceLogCapture&) = delete;

	virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		if (Category == LogArtifactDownloadManager.GetCategoryName())
		{
			FScopeLock Lock(&LinesLock);
			Lines.Emplace(Text);
		}
	}

	virtual bool CanBeUsedOnAnyThread() const override
	{
		return true;
	}

	TArray<FString> GetLines() const
	{
		FScopeLock Lock(&LinesLock);
		return Lines;
	}

private:
	mutable FCriticalSection LinesLock;
	TArray<FString> Lines;
};

/** What came back from one call. */
struct FReplyBase
{
	TOptional<FArtifactServiceError> Error;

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

	void Set(const TValueOrError<TValue, FArtifactServiceError>& Result)
	{
		if (const TValue* ResultValue = Result.TryGetValue())
		{
			Value.Emplace(*ResultValue);
		}
		if (const FArtifactServiceError* ResultError = Result.TryGetError())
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
		if (const FArtifactServiceError* ResultError = Result.TryGetError())
		{
			Error.Emplace(*ResultError);
		}
		MarkFired();
	}
};

/** What one test shares between its steps. Its destructor stops the mock, restores the limits. */
class FServiceTestRun : public TSharedFromThis<FServiceTestRun>
{
public:
	explicit FServiceTestRun(FAutomationTestBase& InTest)
	    : Test(InTest)
	{
	}

	~FServiceTestRun()
	{
		// Stop the service before the mock.
		Service.Reset();
		Mock.Stop();
	}

	FServiceTestRun(const FServiceTestRun&) = delete;
	FServiceTestRun& operator=(const FServiceTestRun&) = delete;

	/** Starts the mock with the config and builds the service. False with a test error on failure. */
	bool Start(const FString& ConfigJson, FArtifactTokenGetter TokenGetter)
	{
		if (!Mock.Start())
		{
			Fail(TEXT("The mock server did not start. LogArtifactDownloadManager says why."));
			return false;
		}
		if (!Mock.SetConfigJson(ConfigJson))
		{
			Fail(TEXT("The mock server refused the config. LogArtifactDownloadManager says why."));
			return false;
		}
		NewService(MoveTemp(TokenGetter));
		return true;
	}

	/** Replaces the service. The client adds /api/ue/content/ to the mock's root. */
	void NewService(FArtifactTokenGetter TokenGetter)
	{
		Service = MakeUnique<FArtifactService>(Mock.GetBaseUrl(), MoveTemp(TokenGetter));
	}

	/** Records the error and skips the steps still queued. */
	void Fail(const FString& Message)
	{
		Test.AddError(Message);
		bAborted = true;
	}

	/** Requests of one call since the last ClearRequests. Fails the run on a read error. */
	TArray<FArtifactMockRequest> Requests(const FStringView CallName)
	{
		TArray<FArtifactMockRequest> Found;
		if (!Mock.GetRequests(CallName, Found))
		{
			Fail(TEXT("Could not read the mock server's request log."));
		}
		return Found;
	}

	/** Every request since the last ClearRequests. */
	TArray<FArtifactMockRequest> AllRequests()
	{
		TArray<FArtifactMockRequest> Found;
		if (!Mock.GetRequests(Found))
		{
			Fail(TEXT("Could not read the mock server's request log."));
		}
		return Found;
	}

	/** Queues a step: Start once, poll IsDone each tick until true or the limit, then OnDone. */
	void Step(const FString& Name, TFunction<void()> Start, TFunction<bool()> IsDone, TFunction<void()> OnDone, const double TimeoutSeconds);

	/** A step with no wait. */
	void Then(const FString& Name, TFunction<void()> Start)
	{
		Step(Name, MoveTemp(Start), nullptr, nullptr, 0.0);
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

	/** Waits for a time, then runs OnDone. */
	void Pause(const double Seconds, TFunction<void()> OnDone)
	{
		const TSharedRef<double> Until = MakeShared<double>(0.0);
		Step(
		    FString::Printf(TEXT("Pause %.1f s"), Seconds),
		    [Until, Seconds]()
		    {
			    *Until = FPlatformTime::Seconds() + Seconds;
		    },
		    [Until]()
		    {
			    return FPlatformTime::Seconds() >= *Until;
		    },
		    MoveTemp(OnDone),
		    Seconds + StepTimeoutSeconds
		);
	}

	/** Last step of every test: no token, bearer header or signed link in the module's log. */
	void Finish()
	{
		Then(
		    TEXT("No secrets in the log"),
		    [this]()
		    {
			    const TArray<FString> Lines = LogCapture.GetLines();
			    for (int32 Index = 0; Index < Lines.Num(); ++Index)
			    {
				    const FString& Line = Lines[Index];
				    bool bHasLink = false;
				    for (const FString& Url : SeenLinks)
				    {
					    bHasLink = bHasLink || Line.Contains(Url);
				    }
				    if (HasSecret(Line) || bHasLink)
				    {
					    // Not the line itself: an expected-error pattern could match it and hide the failure.
					    Test.AddError(FString::Printf(TEXT("A secret reached module log line %d of %d."), Index + 1, Lines.Num()));
				    }
			    }
			    Test.AddInfo(FString::Printf(TEXT("Searched %d log lines for secrets."), Lines.Num()));
		    }
		);
	}

	// Delegates for the service calls. Each resets its reply, holds the run weakly.

	FOnArtifactItemInfo OnItemInfo()
	{
		ItemInfo.Reset();
		TWeakPtr<FServiceTestRun> WeakRun = AsWeak();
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
		TWeakPtr<FServiceTestRun> WeakRun = AsWeak();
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
		TWeakPtr<FServiceTestRun> WeakRun = AsWeak();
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
		TWeakPtr<FServiceTestRun> WeakRun = AsWeak();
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
		TWeakPtr<FServiceTestRun> WeakRun = AsWeak();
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

	FAutomationTestBase& Test;
	FServiceLogCapture LogCapture;
	FArtifactMockServer Mock;
	TUniquePtr<FArtifactService> Service;
	FLimitsGuard Limits;
	bool bAborted = false;

	/** Signed links handed out, searched for in the log. */
	TArray<FString> SeenLinks;

	TReply<FArtifactItemInfo> ItemInfo;
	TReply<FArtifactLink> Link;
	TReply<FArtifactAgreement> Agreement;
	TReply<FArtifactAgreementCheck> Check;
	FAcceptReply Accept;
};

/** One queued step of a run. Skips itself once the run failed. */
class FServiceStepCommand : public IAutomationLatentCommand
{
public:
	FServiceStepCommand(
	    const TSharedRef<FServiceTestRun>& InRun,
	    const FString& InName,
	    TFunction<void()>&& InStart,
	    TFunction<bool()>&& InIsDone,
	    TFunction<void()>&& InOnDone,
	    const double InTimeoutSeconds
	)
	    : Run(InRun)
	    , Name(InName)
	    , Start(MoveTemp(InStart))
	    , IsDone(MoveTemp(InIsDone))
	    , OnDone(MoveTemp(InOnDone))
	    , TimeoutSeconds(InTimeoutSeconds)
	{
	}

	virtual bool Update() override
	{
		if (Run->bAborted)
		{
			return true;
		}
		if (!bStarted)
		{
			bStarted = true;
			Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
			if (Start)
			{
				Start();
			}
			if (Run->bAborted)
			{
				return true;
			}
		}
		if (IsDone && !IsDone())
		{
			if (FPlatformTime::Seconds() < Deadline)
			{
				return false;
			}
			Run->Fail(FString::Printf(TEXT("%s: no reply after %.1f s."), *Name, TimeoutSeconds));
			return true;
		}
		if (OnDone)
		{
			OnDone();
		}
		return true;
	}

private:
	TSharedRef<FServiceTestRun> Run;
	FString Name;
	TFunction<void()> Start;
	TFunction<bool()> IsDone;
	TFunction<void()> OnDone;
	double TimeoutSeconds = 0.0;
	bool bStarted = false;
	double Deadline = 0.0;
};

void FServiceTestRun::Step(const FString& Name, TFunction<void()> Start, TFunction<bool()> IsDone, TFunction<void()> OnDone, const double TimeoutSeconds)
{
	ADD_LATENT_AUTOMATION_COMMAND(FServiceStepCommand(AsShared(), Name, MoveTemp(Start), MoveTemp(IsDone), MoveTemp(OnDone), TimeoutSeconds));
}

/** The error of the last reply, or null with a test error when the call succeeded. */
const FArtifactServiceError* ExpectError(FServiceTestRun& Run, const FReplyBase& Reply, const FString& What)
{
	if (!Reply.Error.IsSet())
	{
		Run.Test.AddError(FString::Printf(TEXT("%s: the call succeeded, an error was expected."), *What));
		return nullptr;
	}
	const FArtifactServiceError& Error = Reply.Error.GetValue();
	Run.Test.TestFalse(*(What + TEXT(": no secret in Detail or ServiceMessage")), HasSecret(Error.Detail) || HasSecret(Error.ServiceMessage));
	return &Error;
}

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

/** Status, code and outcome of an error. */
void CheckError(
    FServiceTestRun& Run, const FString& What, const FArtifactServiceError& Error, const int32 HttpStatus, const TCHAR* Code, const EArtifactOutcome Outcome
)
{
	const FString Seen = FString::Printf(TEXT("%s (%s)"), *What, *DescribeError(Error));
	Run.Test.TestEqual(*(Seen + TEXT(": HttpStatus")), Error.HttpStatus, HttpStatus);
	Run.Test.TestEqual(*(Seen + TEXT(": Code")), Error.Code, FString(Code));
	CheckOutcome(Run.Test, Seen, ArtifactOutcomeFromServiceError(Error), Outcome);
}

/** A call the client refused to send: bad_request, InternalError, nothing in the mock's log. */
void CheckNotSent(FServiceTestRun& Run, const FString& What, const FReplyBase& Reply, const TCHAR* Code, const EArtifactOutcome Outcome)
{
	if (const FArtifactServiceError* Error = ExpectError(Run, Reply, What))
	{
		CheckError(Run, What, *Error, 0, Code, Outcome);
		Run.Test.TestTrue(*(What + TEXT(": Reason is None")), Error->Reason == EHttpFailureReason::None);
	}
	const TArray<FArtifactMockRequest> Requests = Run.AllRequests();
	Run.Test.TestEqual(*FString::Printf(TEXT("%s: nothing sent, saw %s"), *What, *DescribeRequests(Requests)), Requests.Num(), 0);
	Run.Test.TestEqual(*(What + TEXT(": one callback")), Reply.Fired, 1);
}

/** Query of the one download-info request in the log. */
void CheckDownloadInfoQuery(FServiceTestRun& Run, const FString& What, const FString& ExpectedVersion)
{
	FAutomationTestBase& Test = Run.Test;
	const TArray<FArtifactMockRequest> Requests = Run.Requests(TEXT("download-info"));
	if (!Test.TestEqual(*FString::Printf(TEXT("%s: one download-info request, saw %s"), *What, *DescribeRequests(Requests)), Requests.Num(), 1))
	{
		return;
	}
	const FArtifactMockRequest& Request = Requests[0];
	Test.TestEqual(*(What + TEXT(": plugin")), Request.GetQueryValue(TEXT("plugin")), FString(TEXT("MetaHumanSDK")));
	Test.TestEqual(*(What + TEXT(": version goes out trimmed")), Request.GetQueryValue(TEXT("version")), ExpectedVersion);
	Test.TestEqual(*(What + TEXT(": mode")), Request.GetQueryValue(TEXT("mode")), FString(TEXT("direct")));
	Test.TestFalse(*(What + TEXT(": acceptEulas is never sent")), Request.HasQuery(TEXT("acceptEulas")));
	Test.TestEqual(*(What + TEXT(": three query parameters")), Request.Query.Num(), 3);
	Test.TestEqual(*(What + TEXT(": Authorization")), Request.Authorization, FString(TEXT("Bearer ")) + SecretToken);
}

// ---------------------------------------------------------------- error table

/** One expected service error, on download-info. Name is the item id of its fault rule. */
struct FErrorRow
{
	const TCHAR* Name;

	/** The fault rule's effect keys, single-quoted JSON without braces. */
	const TCHAR* Fault;

	int32 HttpStatus;
	const TCHAR* Code;
	EArtifactOutcome Outcome;
	const TCHAR* Detail;
	const TCHAR* Message;
	int32 RetryAfterSeconds;
	int32 AgreementCount;
	bool bUnreadable;
};

// clang-format off
const FErrorRow ErrorRows[] = {
	// With a code. The mock runs with codes on.
	{ TEXT("agreement-required"), TEXT("'status':403,'code':'agreement_required','detail':'Accept the licence.','agreements':[{'id':'mh-models-eula','version':2}]"),
	  403, TEXT("agreement_required"), EArtifactOutcome::LicenseRequired, TEXT("agreement_required: Accept the licence."), TEXT("Accept the licence."), 0, 1, false },
	{ TEXT("auth-required"), TEXT("'status':401,'code':'auth_required','detail':'Authentication credentials were not provided.'"),
	  401, TEXT("auth_required"), EArtifactOutcome::NotSignedIn, TEXT("auth_required: Authentication credentials were not provided."), TEXT("Authentication credentials were not provided."), 0, 0, false },
	{ TEXT("token-invalid"), TEXT("'status':401,'code':'token_invalid','detail':'Invalid access token.'"),
	  401, TEXT("token_invalid"), EArtifactOutcome::NotSignedIn, TEXT("token_invalid: Invalid access token."), TEXT("Invalid access token."), 0, 0, false },
	{ TEXT("country-restricted-403"), TEXT("'status':403,'code':'country_restricted','detail':'Not in your country.'"),
	  403, TEXT("country_restricted"), EArtifactOutcome::Refused, TEXT("country_restricted: Not in your country."), TEXT("Not in your country."), 0, 0, false },
	{ TEXT("country-restricted-451"), TEXT("'status':451,'code':'country_restricted','detail':'Not in your country.'"),
	  451, TEXT("country_restricted"), EArtifactOutcome::Refused, TEXT("country_restricted: Not in your country."), TEXT("Not in your country."), 0, 0, false },
	{ TEXT("age-restricted"), TEXT("'status':403,'code':'age_restricted'"),
	  403, TEXT("age_restricted"), EArtifactOutcome::Refused, TEXT("age_restricted: Injected error."), TEXT("Injected error."), 0, 0, false },
	{ TEXT("forbidden"), TEXT("'status':403,'code':'forbidden'"),
	  403, TEXT("forbidden"), EArtifactOutcome::Refused, TEXT("forbidden: Injected error."), TEXT("Injected error."), 0, 0, false },
	{ TEXT("plugin-not-allowed"), TEXT("'status':403,'code':'plugin_not_allowed'"),
	  403, TEXT("plugin_not_allowed"), EArtifactOutcome::Refused, TEXT("plugin_not_allowed: Injected error."), TEXT("Injected error."), 0, 0, false },
	{ TEXT("disabled"), TEXT("'status':403,'code':'disabled'"),
	  403, TEXT("disabled"), EArtifactOutcome::NotFound, TEXT("disabled: Injected error."), TEXT("Injected error."), 0, 0, false },
	{ TEXT("item-not-found"), TEXT("'status':404,'code':'item_not_found','detail':'Not found.'"),
	  404, TEXT("item_not_found"), EArtifactOutcome::NotFound, TEXT("item_not_found: Not found."), TEXT("Not found."), 0, 0, false },
	{ TEXT("version-not-found"), TEXT("'status':404,'code':'version_not_found','detail':'Not found.'"),
	  404, TEXT("version_not_found"), EArtifactOutcome::NotFound, TEXT("version_not_found: Not found."), TEXT("Not found."), 0, 0, false },
	{ TEXT("withdrawn"), TEXT("'status':410,'code':'withdrawn'"),
	  410, TEXT("withdrawn"), EArtifactOutcome::NotFound, TEXT("withdrawn: Injected error."), TEXT("Injected error."), 0, 0, false },
	{ TEXT("unknown-plugin"), TEXT("'status':400,'code':'unknown_plugin','detail':{'plugin':['Unknown plugin.']}"),
	  400, TEXT("unknown_plugin"), EArtifactOutcome::InternalError, TEXT("unknown_plugin: HTTP 400"), TEXT(""), 0, 0, false },
	{ TEXT("bad-request"), TEXT("'status':400,'code':'bad_request','detail':{'version':['Not a valid version or range.']}"),
	  400, TEXT("bad_request"), EArtifactOutcome::InternalError, TEXT("bad_request: HTTP 400"), TEXT(""), 0, 0, false },

	// A code this client does not know: by status, and not in Detail.
	{ TEXT("new-code-403"), TEXT("'status':403,'code':'brand_new','detail':'No.'"),
	  403, TEXT(""), EArtifactOutcome::Refused, TEXT("No."), TEXT("No."), 0, 0, false },
	{ TEXT("new-code-404"), TEXT("'status':404,'code':'brand_new'"),
	  404, TEXT(""), EArtifactOutcome::NotFound, TEXT("Injected error."), TEXT("Injected error."), 0, 0, false },
	{ TEXT("new-code-418"), TEXT("'status':418,'code':'brand_new'"),
	  418, TEXT(""), EArtifactOutcome::ServiceError, TEXT("Injected error."), TEXT("Injected error."), 0, 0, false },

	// Without a code, as gamedev today.
	{ TEXT("nocode-401"), TEXT("'status':401,'code':null,'detail':'Invalid access token.'"),
	  401, TEXT(""), EArtifactOutcome::NotSignedIn, TEXT("Invalid access token."), TEXT("Invalid access token."), 0, 0, false },
	{ TEXT("nocode-403"), TEXT("'status':403,'code':null,'detail':'This file is not available in your region.'"),
	  403, TEXT(""), EArtifactOutcome::Refused, TEXT("This file is not available in your region."), TEXT("This file is not available in your region."), 0, 0, false },
	{ TEXT("nocode-404"), TEXT("'status':404,'code':null,'detail':'Not found.'"),
	  404, TEXT(""), EArtifactOutcome::NotFound, TEXT("Not found."), TEXT("Not found."), 0, 0, false },
	{ TEXT("nocode-410"), TEXT("'status':410,'code':null,'detail':'Gone.'"),
	  410, TEXT(""), EArtifactOutcome::NotFound, TEXT("Gone."), TEXT("Gone."), 0, 0, false },
	{ TEXT("nocode-451"), TEXT("'status':451,'code':null,'detail':'Not here.'"),
	  451, TEXT(""), EArtifactOutcome::Refused, TEXT("Not here."), TEXT("Not here."), 0, 0, false },
	{ TEXT("nocode-400"), TEXT("'status':400,'code':null,'detail':{'plugin':['This field is required.']}"),
	  400, TEXT(""), EArtifactOutcome::InternalError, TEXT("HTTP 400"), TEXT(""), 0, 0, false },
	{ TEXT("nocode-429"), TEXT("'status':429,'retryAfter':5"),
	  429, TEXT(""), EArtifactOutcome::ServiceError, TEXT("HTTP 429"), TEXT(""), 5, 0, false },
	{ TEXT("nocode-503"), TEXT("'status':503,'retryAfter':20"),
	  503, TEXT(""), EArtifactOutcome::ServiceError, TEXT("HTTP 503"), TEXT(""), 20, 0, false },
	{ TEXT("nocode-502"), TEXT("'status':502,'code':null,'detail':'Bad gateway.'"),
	  502, TEXT(""), EArtifactOutcome::ServiceError, TEXT("Bad gateway."), TEXT("Bad gateway."), 0, 0, false },

	// Not JSON: a Wi-Fi login page.
	{ TEXT("html-403"), TEXT("'html':true,'status':403"),
	  403, TEXT(""), EArtifactOutcome::Refused, TEXT("HTTP 403"), TEXT(""), 0, 0, false },
	{ TEXT("html-200"), TEXT("'html':true"),
	  200, TEXT(""), EArtifactOutcome::ServiceError, TEXT("Reply could not be read: not a JSON object"), TEXT(""), 0, 0, true },

	// Service text is cleaned.
	{ TEXT("detail-control"), TEXT("'status':403,'code':null,'detail':'Line one.\\nLine two.\\u0007'"),
	  403, TEXT(""), EArtifactOutcome::Refused, TEXT("Line one. Line two. "), TEXT("Line one. Line two. "), 0, 0, false },

	// A bad agreement list is not trusted.
	{ TEXT("agreements-bad-id"), TEXT("'status':403,'code':'agreement_required','agreements':[{'id':'a:b','version':2}]"),
	  403, TEXT(""), EArtifactOutcome::ServiceError, TEXT("Reply could not be read: 'agreements' has an entry of a bad shape"), TEXT(""), 0, 0, true },
	{ TEXT("agreements-empty-id"), TEXT("'status':403,'code':'agreement_required','agreements':[{'id':'','version':2}]"),
	  403, TEXT(""), EArtifactOutcome::ServiceError, TEXT("Reply could not be read: 'agreements' has an entry of a bad shape"), TEXT(""), 0, 0, true },
	{ TEXT("agreements-version-0"), TEXT("'status':403,'code':'agreement_required','agreements':[{'id':'eula','version':0}]"),
	  403, TEXT(""), EArtifactOutcome::ServiceError, TEXT("Reply could not be read: 'agreements' has an entry of a bad shape"), TEXT(""), 0, 0, true },
	{ TEXT("agreements-empty"), TEXT("'status':403,'code':'agreement_required','agreements':[]"),
	  403, TEXT(""), EArtifactOutcome::ServiceError, TEXT("Reply could not be read: agreement_required with an empty agreements list"), TEXT(""), 0, 0, true },
	{ TEXT("agreements-dots"), TEXT("'status':403,'code':'agreement_required','agreements':[{'id':'..','version':2}]"),
	  403, TEXT(""), EArtifactOutcome::ServiceError, TEXT("Reply could not be read: 'agreements' has an entry of a bad shape"), TEXT(""), 0, 0, true },
	{ TEXT("agreements-missing"), TEXT("'status':403,'code':'agreement_required'"),
	  403, TEXT(""), EArtifactOutcome::ServiceError, TEXT("Reply could not be read: agreement_required without an agreements list"), TEXT(""), 0, 0, true },

	// Retry-After is whole seconds or nothing.
	{ TEXT("retry-after-text"), TEXT("'status':503,'retryAfter':'soon'"),
	  503, TEXT(""), EArtifactOutcome::ServiceError, TEXT("HTTP 503"), TEXT(""), 0, 0, false },
	{ TEXT("retry-after-huge"), TEXT("'status':503,'retryAfter':'1000000000000'"),
	  503, TEXT(""), EArtifactOutcome::ServiceError, TEXT("HTTP 503"), TEXT(""), 0, 0, false },
	{ TEXT("retry-after-negative"), TEXT("'status':503,'retryAfter':'-5'"),
	  503, TEXT(""), EArtifactOutcome::ServiceError, TEXT("HTTP 503"), TEXT(""), 0, 0, false },
	{ TEXT("retry-after-fraction"), TEXT("'status':503,'retryAfter':'2.5'"),
	  503, TEXT(""), EArtifactOutcome::ServiceError, TEXT("HTTP 503"), TEXT(""), 0, 0, false },
	{ TEXT("retry-after-date"), TEXT("'status':503,'retryAfter':'Wed, 21 Oct 2026 07:28:00 GMT'"),
	  503, TEXT(""), EArtifactOutcome::ServiceError, TEXT("HTTP 503"), TEXT(""), 0, 0, false },
};
// clang-format on

void CheckErrorRow(FServiceTestRun& Run, const FErrorRow& Row)
{
	FAutomationTestBase& Test = Run.Test;
	const FString Prefix = FString::Printf(TEXT("Row '%s'"), Row.Name);
	const FArtifactServiceError* Error = ExpectError(Run, Run.Link, Prefix);
	if (!Error)
	{
		return;
	}
	const FString Seen = FString::Printf(TEXT("%s (%s)"), *Prefix, *DescribeError(*Error));

	CheckError(Run, Prefix, *Error, Row.HttpStatus, Row.Code, Row.Outcome);
	Test.TestTrue(*(Seen + TEXT(": a reply came back, so Reason is None")), Error->Reason == EHttpFailureReason::None);
	Test.TestEqual(*(Seen + TEXT(": Detail")), Error->Detail, FString(Row.Detail));
	Test.TestEqual(*(Seen + TEXT(": ServiceMessage")), Error->ServiceMessage, FString(Row.Message));
	Test.TestTrue(*(Seen + TEXT(": bUnreadable")), Error->bUnreadable == Row.bUnreadable);
	Test.TestFalse(*(Seen + TEXT(": an unknown code is not in Detail")), Error->Detail.Contains(TEXT("brand_new")));
	Test.TestEqual(*(Seen + TEXT(": RetryAfterSeconds")), Error->RetryAfterSeconds, Row.RetryAfterSeconds);
	if (Test.TestEqual(*(Seen + TEXT(": Agreements")), Error->Agreements.Num(), Row.AgreementCount) && Row.AgreementCount > 0)
	{
		Test.TestEqual(*(Seen + TEXT(": agreement id")), Error->Agreements[0].Id, FString(TEXT("mh-models-eula")));
		Test.TestEqual(*(Seen + TEXT(": agreement version")), Error->Agreements[0].Version, 2);
	}

	// One request, no retry, and the error names the mock's correlation id.
	const TArray<FArtifactMockRequest> Requests = Run.Requests(TEXT("download-info"));
	if (Test.TestEqual(*FString::Printf(TEXT("%s: one request, saw %s"), *Prefix, *DescribeRequests(Requests)), Requests.Num(), 1))
	{
		Test.TestEqual(*(Prefix + TEXT(": item id in the request")), Requests[0].Id, FString(Row.Name));
		Test.TestEqual(*(Prefix + TEXT(": mock status")), Requests[0].Status, Row.HttpStatus);
		Test.TestEqual(*(Seen + TEXT(": ServiceRequestId from x-epic-correlation-id")), Error->ServiceRequestId, Requests[0].RequestId);
	}
}

// ---------------------------------------------------------------- reply fields

enum class EJsonCall : uint8
{
	ItemInfo,
	DownloadInfo,
	Agreement,
	Check
};

/** One reply field the client must refuse. Name is the bearer token of its fault rule. */
struct FJsonRow
{
	const TCHAR* Name;
	EJsonCall Call;

	/** Keys merged into the 200 reply, single-quoted JSON without braces. */
	const TCHAR* Patch;

	/** Detail must contain this. */
	const TCHAR* Problem;
};

// clang-format off
const FJsonRow JsonRows[] = {
	{ TEXT("agreement-version-fraction"), EJsonCall::Agreement, TEXT("'version':1.6"), TEXT("'version'") },
	{ TEXT("agreement-version-bool"), EJsonCall::Agreement, TEXT("'version':true"), TEXT("'version'") },
	{ TEXT("agreement-version-string"), EJsonCall::Agreement, TEXT("'version':'2'"), TEXT("'version'") },
	{ TEXT("agreement-version-zero"), EJsonCall::Agreement, TEXT("'version':0"), TEXT("'version'") },
	{ TEXT("agreement-body-missing"), EJsonCall::Agreement, TEXT("'body':null"), TEXT("'body'") },
	{ TEXT("check-version-fraction"), EJsonCall::Check, TEXT("'version':1.6"), TEXT("'version'") },
	{ TEXT("check-accepted-string"), EJsonCall::Check, TEXT("'accepted':'yes'"), TEXT("'accepted'") },
	{ TEXT("check-accepted-number"), EJsonCall::Check, TEXT("'accepted':1"), TEXT("'accepted'") },
	{ TEXT("item-size-negative"), EJsonCall::ItemInfo, TEXT("'files':[{'version':'1.0.0','size':-1,'sha256':'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa'}]"), TEXT("'size'") },
	{ TEXT("item-size-zero"), EJsonCall::ItemInfo, TEXT("'files':[{'version':'1.0.0','size':0,'sha256':'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa'}]"), TEXT("'size'") },
	{ TEXT("item-size-over-64gib"), EJsonCall::ItemInfo, TEXT("'files':[{'version':'1.0.0','size':68719476737,'sha256':'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa'}]"), TEXT("'size'") },
	{ TEXT("item-size-string"), EJsonCall::ItemInfo, TEXT("'files':[{'version':'1.0.0','size':'8','sha256':'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa'}]"), TEXT("'size'") },
	{ TEXT("item-sha-short"), EJsonCall::ItemInfo, TEXT("'files':[{'version':'1.0.0','size':8,'sha256':'ab'}]"), TEXT("'sha256'") },
	{ TEXT("item-sha-not-hex"), EJsonCall::ItemInfo, TEXT("'files':[{'version':'1.0.0','size':8,'sha256':'gggggggggggggggggggggggggggggggggggggggggggggggggggggggggggggggg'}]"), TEXT("'sha256'") },
	{ TEXT("item-version-partial"), EJsonCall::ItemInfo, TEXT("'files':[{'version':'1.2','size':8,'sha256':'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa'}]"), TEXT("'version'") },
	{ TEXT("item-files-missing"), EJsonCall::ItemInfo, TEXT("'files':null"), TEXT("'files'") },
	{ TEXT("item-latest-number"), EJsonCall::ItemInfo, TEXT("'latestVersion':2"), TEXT("'latestVersion'") },
	{ TEXT("item-latest-whole"), EJsonCall::ItemInfo, TEXT("'latestVersion':'1'"), TEXT("'latestVersion'") },
	{ TEXT("item-agreements-bad-entry"), EJsonCall::ItemInfo, TEXT("'agreements':['a',5]"), TEXT("'agreements'") },
	{ TEXT("item-agreements-colon"), EJsonCall::ItemInfo, TEXT("'agreements':['a:b']"), TEXT("'agreements'") },
	{ TEXT("item-agreements-empty-id"), EJsonCall::ItemInfo, TEXT("'agreements':['']"), TEXT("'agreements'") },
	{ TEXT("link-size-fraction"), EJsonCall::DownloadInfo, TEXT("'size':1.5"), TEXT("'size'") },
	{ TEXT("link-size-zero"), EJsonCall::DownloadInfo, TEXT("'size':0"), TEXT("'size'") },
	{ TEXT("link-version-number"), EJsonCall::DownloadInfo, TEXT("'version':2"), TEXT("'version'") },
	{ TEXT("link-version-not-asked"), EJsonCall::DownloadInfo, TEXT("'version':'1.2.1'"), TEXT("not the one asked for") },
	{ TEXT("link-sha-missing"), EJsonCall::DownloadInfo, TEXT("'sha256':null"), TEXT("'sha256'") },
	{ TEXT("link-url-missing"), EJsonCall::DownloadInfo, TEXT("'url':null"), TEXT("'url'") },
	{ TEXT("link-url-empty"), EJsonCall::DownloadInfo, TEXT("'url':''"), TEXT("link not usable") },
	{ TEXT("link-url-http-other-host"), EJsonCall::DownloadInfo, TEXT("'url':'http://cdn.example.com/f?cf_token=x'"), TEXT("link not usable, host 'cdn.example.com'") },
	{ TEXT("link-url-user-info"), EJsonCall::DownloadInfo, TEXT("'url':'https://secret@cdn.example.com/f?cf_token=x'"), TEXT("link not usable, host 'cdn.example.com'") },
	{ TEXT("link-url-user-password"), EJsonCall::DownloadInfo, TEXT("'url':'https://secret:password@cdn.example.com:8443/f'"), TEXT("link not usable, host 'cdn.example.com:8443'") },
	{ TEXT("link-url-port-only"), EJsonCall::DownloadInfo, TEXT("'url':'https://:443/f'"), TEXT("link not usable") },
	{ TEXT("link-url-ftp"), EJsonCall::DownloadInfo, TEXT("'url':'ftp://cdn.example.com/f'"), TEXT("link not usable") },
};
// clang-format on

/** The mock's name for the call. */
const TCHAR* JsonCallName(const EJsonCall Call)
{
	switch (Call)
	{
	case EJsonCall::ItemInfo:
		return TEXT("item");
	case EJsonCall::DownloadInfo:
		return TEXT("download-info");
	case EJsonCall::Agreement:
		return TEXT("agreement");
	default:
		return TEXT("agreement-check");
	}
}

FReplyBase& JsonReply(FServiceTestRun& Run, const EJsonCall Call)
{
	switch (Call)
	{
	case EJsonCall::ItemInfo:
		return Run.ItemInfo;
	case EJsonCall::DownloadInfo:
		return Run.Link;
	case EJsonCall::Agreement:
		return Run.Agreement;
	default:
		return Run.Check;
	}
}

/** Makes the call on item mh, version 1.0.0, or agreement eula. */
void StartJsonCall(FServiceTestRun& Run, const EJsonCall Call)
{
	switch (Call)
	{
	case EJsonCall::ItemInfo:
		Run.Service->FetchItemInfo(TEXT("mh"), Run.OnItemInfo());
		break;
	case EJsonCall::DownloadInfo:
		Run.Service->GetDownloadInfo(TEXT("mh"), TEXT("1.0.0"), TEXT("MetaHumanSDK"), TArray<FArtifactAgreement>(), false, Run.OnLink());
		break;
	case EJsonCall::Agreement:
		Run.Service->FetchAgreement(TEXT("eula"), Run.OnAgreement());
		break;
	default:
		Run.Service->CheckAgreement(TEXT("eula"), Run.OnCheck());
		break;
	}
}

/** Mock config with item mh at 1.0.0 and agreement eula. */
FString JsonCallConfig(const FString& Faults)
{
	return Json(
	    FString::Printf(TEXT("{'items':{'mh':{'files':[{'version':'1.0.0','size':8}]}},'agreements':{'eula':{'version':2,'body':'x'}},'faults':[%s]}"), *Faults)
	);
}

void CheckJsonRow(FServiceTestRun& Run, const FJsonRow& Row)
{
	const FString Prefix = FString::Printf(TEXT("Row '%s'"), Row.Name);
	const FArtifactServiceError* Error = ExpectError(Run, JsonReply(Run, Row.Call), Prefix);
	if (!Error)
	{
		return;
	}
	CheckError(Run, Prefix, *Error, 200, TEXT(""), EArtifactOutcome::ServiceError);
	const FString Seen = FString::Printf(TEXT("%s (%s)"), *Prefix, *DescribeError(*Error));
	Run.Test.TestTrue(*(Seen + TEXT(": bUnreadable")), Error->bUnreadable);
	Run.Test.TestTrue(*(Seen + TEXT(": Detail says the reply could not be read")), Error->Detail.StartsWith(TEXT("Reply could not be read: ")));
	Run.Test.TestTrue(*FString::Printf(TEXT("%s: Detail names %s"), *Seen, Row.Problem), Error->Detail.Contains(Row.Problem));
}

/** Returns the token until the mock logs a request, then empty. */
FArtifactTokenGetter TokenUntilFirstRequest(const TSharedRef<FServiceTestRun>& Run, const FString& Token)
{
	TWeakPtr<FServiceTestRun> WeakRun = Run->AsWeak();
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

/** The signed-out error the client makes when there is no token. */
void CheckSignedOut(FServiceTestRun& Run, const FString& What, const FReplyBase& Reply)
{
	if (const FArtifactServiceError* Error = ExpectError(Run, Reply, What))
	{
		CheckError(Run, What, *Error, 0, TEXT("auth_required"), EArtifactOutcome::NotSignedIn);
		Run.Test.TestEqual(*(What + TEXT(": Detail")), Error->Detail, FString(TEXT("Not signed in")));
		Run.Test.TestTrue(*(What + TEXT(": Reason is None")), Error->Reason == EHttpFailureReason::None);
	}
	Run.Test.TestEqual(*(What + TEXT(": one callback")), Reply.Fired, 1);
}
} // namespace UE::ArtifactDownloadManager::ServiceTestPrivate

// ---------------------------------------------------------------- tests without the mock

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactServiceCleanTextTest, "ArtifactDownloadManager.Service.CleanText", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceCleanTextTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager;

	TestEqual(TEXT("Plain text is kept"), CleanServiceText(TEXT("Not found.")), FString(TEXT("Not found.")));
	TestEqual(TEXT("Control characters become spaces"), CleanServiceText(TEXT("a\nb\rc\td\x1b")), FString(TEXT("a b c d ")));
	TestEqual(TEXT("Unicode line breaks become spaces"), CleanServiceText(TEXT("a\u2028b\u2029c\u0085d")), FString(TEXT("a b c d")));
	TestEqual(TEXT("Cut at the limit"), CleanServiceText(FString::ChrN(MaxServiceTextLength + 50, TEXT('a'))).Len(), MaxServiceTextLength);

	// An emoji is two UTF-16 units. Its first half would land on the last place.
	const FString Emoji = FString::ChrN(MaxServiceTextLength - 1, TEXT('a')) + TEXT("\U0001F600");
	TestEqual(TEXT("No half surrogate pair at the end"), CleanServiceText(Emoji), FString::ChrN(MaxServiceTextLength - 1, TEXT('a')));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactServiceUsableLinkTest, "ArtifactDownloadManager.Service.UsableLink", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceUsableLinkTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager;

	TestTrue(TEXT("https with a host"), IsUsableLink(TEXT("https://cdn.example.com/f.bin?cf_token=abc")));
	TestTrue(TEXT("https with a port"), IsUsableLink(TEXT("https://cdn.example.com:8443/f.bin")));
	TestFalse(TEXT("http to another host"), IsUsableLink(TEXT("http://cdn.example.com/f.bin")));
	TestFalse(TEXT("http to a host that starts like 127.0.0.1"), IsUsableLink(TEXT("http://127.0.0.1.example.com/f.bin")));
	TestFalse(TEXT("http to a host that starts like localhost"), IsUsableLink(TEXT("http://localhost.example.com/f.bin")));
	TestFalse(TEXT("User info"), IsUsableLink(TEXT("https://user@cdn.example.com/f.bin")));
	TestFalse(TEXT("User info and password"), IsUsableLink(TEXT("https://user:pass@cdn.example.com/f.bin")));
	TestFalse(TEXT("No host"), IsUsableLink(TEXT("https:///f.bin")));
	TestFalse(TEXT("A port and no host"), IsUsableLink(TEXT("https://:443/f.bin")));
	TestFalse(TEXT("Empty"), IsUsableLink(TEXT("")));
	TestFalse(TEXT("Another scheme"), IsUsableLink(TEXT("ftp://cdn.example.com/f.bin")));
	TestFalse(TEXT("No scheme"), IsUsableLink(TEXT("cdn.example.com/f.bin")));

	const FString Start = TEXT("https://cdn.example.com/");
	TestTrue(TEXT("At the length limit"), IsUsableLink(Start + FString::ChrN(MaxLinkLength - Start.Len(), TEXT('a'))));
	TestFalse(TEXT("Over the length limit"), IsUsableLink(Start + FString::ChrN(MaxLinkLength - Start.Len() + 1, TEXT('a'))));

#if UE_BUILD_SHIPPING
	TestFalse(TEXT("Shipping: http to 127.0.0.1"), IsUsableLink(TEXT("http://127.0.0.1:5000/f.bin")));
	TestFalse(TEXT("Shipping: http to localhost"), IsUsableLink(TEXT("http://localhost/f.bin")));
#else
	TestTrue(TEXT("Not Shipping: http to 127.0.0.1"), IsUsableLink(TEXT("http://127.0.0.1:5000/f.bin")));
	TestTrue(TEXT("Not Shipping: http to localhost"), IsUsableLink(TEXT("http://localhost/f.bin")));
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactServiceAgreementIdsTest, "ArtifactDownloadManager.Service.AgreementIds", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceAgreementIdsTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager;

	TestTrue(TEXT("A plain id"), IsValidAgreementId(TEXT("mh-models-eula")));
	TestTrue(TEXT("Dots and underscores"), IsValidAgreementId(TEXT("eula_v2.en")));
	TestTrue(TEXT("At the length limit"), IsValidAgreementId(FString::ChrN(MaxAgreementIdLength, TEXT('a'))));
	TestFalse(TEXT("Over the length limit"), IsValidAgreementId(FString::ChrN(MaxAgreementIdLength + 1, TEXT('a'))));
	TestFalse(TEXT("Empty"), IsValidAgreementId(TEXT("")));
	TestFalse(TEXT("A dot"), IsValidAgreementId(TEXT(".")));
	TestFalse(TEXT("Two dots"), IsValidAgreementId(TEXT("..")));
	TestTrue(TEXT("Three dots is a plain name"), IsValidAgreementId(TEXT("...")));
	TestTrue(TEXT("Every allowed kind"), IsValidAgreementId(TEXT("Aa0-_.~")));

	const TCHAR* const Refused[] = {
		TEXT("a b"), TEXT("a/b"), TEXT("a?b"), TEXT("a#b"), TEXT("a:b"), TEXT("a,b"), TEXT("a\tb"), TEXT("a\u007fb"), TEXT("caf\u00e9"),
		TEXT("a+b"), TEXT("a@b"), TEXT("a!b"), TEXT("a%b"), TEXT("a=b"), TEXT("a;b"), TEXT("a(b"),
	};
	for (const TCHAR* Id : Refused)
	{
		TestFalse(*FString::Printf(TEXT("Refused: '%s'"), Id), IsValidAgreementId(Id));
	}

	FArtifactAgreement Agreement;
	Agreement.Id = TEXT("eula");
	Agreement.Version = 1;
	TestTrue(TEXT("Version 1"), IsValidAgreement(Agreement));
	Agreement.Version = 0;
	TestFalse(TEXT("Version 0"), IsValidAgreement(Agreement));
	Agreement.Version = -3;
	TestFalse(TEXT("A negative version"), IsValidAgreement(Agreement));
	Agreement.Id = TEXT("a:b");
	Agreement.Version = 2;
	TestFalse(TEXT("A good version with a bad id"), IsValidAgreement(Agreement));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactSettingsClampsTest, "ArtifactDownloadManager.Settings.Clamps", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactSettingsClampsTest::RunTest(const FString& Parameters)
{
	using FLimits = UArtifactDownloadManagerLimits;
	using FLimitsAccess = FArtifactDownloadManagerLimitsTestAccess;

	FLimits* Limits = GetMutableDefault<FLimits>();
	if (!TestNotNull(TEXT("Limits"), Limits))
	{
		return false;
	}

	const float SavedActivityTimeoutSeconds = FLimitsAccess::ActivityTimeoutSeconds(*Limits);
	const float SavedServiceCallTimeoutSeconds = FLimitsAccess::ServiceCallTimeoutSeconds(*Limits);
	const int32 SavedServiceCallRetries = FLimitsAccess::ServiceCallRetries(*Limits);
	const int32 SavedAttemptsWithoutProgress = FLimitsAccess::AttemptsWithoutProgress(*Limits);
	const float SavedSecondsWithoutProgress = FLimitsAccess::SecondsWithoutProgress(*Limits);
	const float SavedBackoffFirstSeconds = FLimitsAccess::BackoffFirstSeconds(*Limits);
	const float SavedBackoffMaxSeconds = FLimitsAccess::BackoffMaxSeconds(*Limits);

	// The ini values are in range, so they come back as they are.
	TestEqual(TEXT("Ini ActivityTimeoutSeconds is kept"), Limits->GetActivityTimeoutSeconds(), SavedActivityTimeoutSeconds);
	TestEqual(TEXT("Ini ServiceCallTimeoutSeconds is kept"), Limits->GetServiceCallTimeoutSeconds(), SavedServiceCallTimeoutSeconds);
	TestEqual(TEXT("Ini ServiceCallRetries is kept"), Limits->GetServiceCallRetries(), SavedServiceCallRetries);

	const float NaN = FMath::Sqrt(-1.f);

	FLimitsAccess::ActivityTimeoutSeconds(*Limits) = 0.f;
	TestEqual(TEXT("ActivityTimeoutSeconds low"), Limits->GetActivityTimeoutSeconds(), FLimits::MinActivityTimeoutSeconds);
	FLimitsAccess::ActivityTimeoutSeconds(*Limits) = 1e9f;
	TestEqual(TEXT("ActivityTimeoutSeconds high"), Limits->GetActivityTimeoutSeconds(), FLimits::MaxActivityTimeoutSeconds);
	FLimitsAccess::ActivityTimeoutSeconds(*Limits) = NaN;
	TestEqual(TEXT("ActivityTimeoutSeconds NaN"), Limits->GetActivityTimeoutSeconds(), FLimits::MinActivityTimeoutSeconds);

	FLimitsAccess::ServiceCallTimeoutSeconds(*Limits) = -5.f;
	TestEqual(TEXT("ServiceCallTimeoutSeconds low"), Limits->GetServiceCallTimeoutSeconds(), FLimits::MinServiceCallTimeoutSeconds);
	FLimitsAccess::ServiceCallTimeoutSeconds(*Limits) = 1e9f;
	TestEqual(TEXT("ServiceCallTimeoutSeconds high"), Limits->GetServiceCallTimeoutSeconds(), FLimits::MaxServiceCallTimeoutSeconds);
	FLimitsAccess::ServiceCallTimeoutSeconds(*Limits) = NaN;
	TestEqual(TEXT("ServiceCallTimeoutSeconds NaN"), Limits->GetServiceCallTimeoutSeconds(), FLimits::MinServiceCallTimeoutSeconds);

	FLimitsAccess::ServiceCallRetries(*Limits) = -1;
	TestEqual(TEXT("ServiceCallRetries low"), Limits->GetServiceCallRetries(), FLimits::MinServiceCallRetries);
	FLimitsAccess::ServiceCallRetries(*Limits) = 1000;
	TestEqual(TEXT("ServiceCallRetries high"), Limits->GetServiceCallRetries(), FLimits::MaxServiceCallRetries);

	FLimitsAccess::AttemptsWithoutProgress(*Limits) = 0;
	TestEqual(TEXT("AttemptsWithoutProgress low"), Limits->GetAttemptsWithoutProgress(), FLimits::MinAttemptsWithoutProgress);
	FLimitsAccess::AttemptsWithoutProgress(*Limits) = 1000;
	TestEqual(TEXT("AttemptsWithoutProgress high"), Limits->GetAttemptsWithoutProgress(), FLimits::MaxAttemptsWithoutProgress);

	FLimitsAccess::SecondsWithoutProgress(*Limits) = 1.f;
	TestEqual(TEXT("SecondsWithoutProgress low"), Limits->GetSecondsWithoutProgress(), FLimits::MinSecondsWithoutProgress);
	FLimitsAccess::SecondsWithoutProgress(*Limits) = 1e9f;
	TestEqual(TEXT("SecondsWithoutProgress high"), Limits->GetSecondsWithoutProgress(), FLimits::MaxSecondsWithoutProgress);
	FLimitsAccess::SecondsWithoutProgress(*Limits) = NaN;
	TestEqual(TEXT("SecondsWithoutProgress NaN"), Limits->GetSecondsWithoutProgress(), FLimits::MinSecondsWithoutProgress);

	FLimitsAccess::BackoffFirstSeconds(*Limits) = 0.f;
	TestEqual(TEXT("BackoffFirstSeconds low"), Limits->GetBackoffFirstSeconds(), FLimits::MinBackoffFirstSeconds);
	FLimitsAccess::BackoffFirstSeconds(*Limits) = 1e9f;
	TestEqual(TEXT("BackoffFirstSeconds high"), Limits->GetBackoffFirstSeconds(), FLimits::MaxBackoffFirstSeconds);
	FLimitsAccess::BackoffFirstSeconds(*Limits) = NaN;
	TestEqual(TEXT("BackoffFirstSeconds NaN"), Limits->GetBackoffFirstSeconds(), FLimits::MinBackoffFirstSeconds);

	FLimitsAccess::BackoffMaxSeconds(*Limits) = 0.f;
	TestEqual(TEXT("BackoffMaxSeconds low"), Limits->GetBackoffMaxSeconds(), FLimits::MinBackoffMaxSeconds);
	FLimitsAccess::BackoffMaxSeconds(*Limits) = 1e9f;
	TestEqual(TEXT("BackoffMaxSeconds high"), Limits->GetBackoffMaxSeconds(), FLimits::MaxBackoffMaxSeconds);
	FLimitsAccess::BackoffMaxSeconds(*Limits) = NaN;
	TestEqual(TEXT("BackoffMaxSeconds NaN"), Limits->GetBackoffMaxSeconds(), FLimits::MinBackoffMaxSeconds);

	FLimitsAccess::ServiceCallRetries(*Limits) = 5;
	TestEqual(TEXT("A value in range is kept"), Limits->GetServiceCallRetries(), 5);

	// Put the ini values back.
	FLimitsAccess::ActivityTimeoutSeconds(*Limits) = SavedActivityTimeoutSeconds;
	FLimitsAccess::ServiceCallTimeoutSeconds(*Limits) = SavedServiceCallTimeoutSeconds;
	FLimitsAccess::ServiceCallRetries(*Limits) = SavedServiceCallRetries;
	FLimitsAccess::AttemptsWithoutProgress(*Limits) = SavedAttemptsWithoutProgress;
	FLimitsAccess::SecondsWithoutProgress(*Limits) = SavedSecondsWithoutProgress;
	FLimitsAccess::BackoffFirstSeconds(*Limits) = SavedBackoffFirstSeconds;
	FLimitsAccess::BackoffMaxSeconds(*Limits) = SavedBackoffMaxSeconds;
	return true;
}

// ---------------------------------------------------------------- tests with the mock

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactServiceErrorMappingTest, "ArtifactDownloadManager.Service.ErrorMapping", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceErrorMappingTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::ServiceTestPrivate;

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this);

	// No retries: 429 and 5xx rows map at once.
	Run->Limits.SetRetries(0);

	FString Faults;
	for (const FErrorRow& Row : ErrorRows)
	{
		Faults += FString::Printf(TEXT("%s{'call':'download-info','id':'%s',%s}"), Faults.IsEmpty() ? TEXT("") : TEXT(","), Row.Name, Row.Fault);
	}
	if (!Run->Start(Json(FString::Printf(TEXT("{'codes':true,'faults':[%s]}"), *Faults)), FixedToken(SecretToken)))
	{
		return false;
	}

	// Set-up bugs log at Error by design.
	AddExpectedErrorPlain(TEXT("code 'plugin_not_allowed'"));
	AddExpectedErrorPlain(TEXT("failed: HTTP 400"), EAutomationExpectedErrorFlags::Contains, 0);

	for (const FErrorRow& Row : ErrorRows)
	{
		const FErrorRow* RowPtr = &Row;
		Run->Call(
		    Row.Name,
		    [Run, RowPtr]()
		    {
			    Run->Mock.ClearRequests();
			    Run->Service->GetDownloadInfo(RowPtr->Name, TEXT("1.0.0"), TEXT("MetaHumanSDK"), TArray<FArtifactAgreement>(), false, Run->OnLink());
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

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this);
	Run->Limits.SetRetries(0);
	if (!Run->Start(TEXT("{}"), FixedToken(SecretToken)))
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
		    const FArtifactServiceError* Error = ExpectError(*Run, Run->ItemInfo, TEXT("Connection failure"));
		    if (!Error)
		    {
			    return;
		    }
		    CheckError(*Run, TEXT("Connection failure"), *Error, 0, TEXT(""), EArtifactOutcome::Offline);
		    Run->Test.TestTrue(
		        *FString::Printf(TEXT("Connection failure: Reason is set, saw %s"), LexToString(Error->Reason)), Error->Reason != EHttpFailureReason::None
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

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this);
	Run->Limits.SetRetries(3);
	const FString Config = Json(TEXT("{'items':{'flaky':{'files':[{'version':'1.0.0','size':8}]}},")
	                                TEXT("'faults':[{'call':'item','id':'flaky','status':500,'times':2}]}"));
	if (!Run->Start(Config, FixedToken(SecretToken)))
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
		    const FArtifactItemInfo* Info = ExpectValue(*Run, Run->ItemInfo, TEXT("Third attempt"));
		    if (Info)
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
		    Test.AddInfo(FString::Printf(TEXT("Two retries with the default backoff took %.1f s."), Run->ItemInfo.ElapsedSeconds()));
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

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this);
	Run->Limits.SetRetries(3);

	// As the service: no body, the wait in the header only.
	const FString Config = Json(TEXT("{'items':{'busy':{'files':[{'version':'1.0.0','size':8}]},'limited':{'files':[{'version':'1.0.0','size':8}]}},")
	                                TEXT("'faults':[{'call':'download-info','id':'busy','status':503,'retryAfter':20,'times':1},")
	                                    TEXT("{'call':'download-info','id':'limited','status':429,'retryAfter':5,'times':1}]}"));
	if (!Run->Start(Config, FixedToken(SecretToken)))
	{
		return false;
	}

	struct FRetryAfterCase
	{
		const TCHAR* ItemId;
		int32 Status;
		double Seconds;
	};
	static const FRetryAfterCase Cases[] = {
		{ TEXT("busy"),    503, 20.0 },
		{ TEXT("limited"), 429, 5.0  },
	};

	for (const FRetryAfterCase& Case : Cases)
	{
		const FRetryAfterCase* CasePtr = &Case;
		const FString What = FString::Printf(TEXT("Download info after a %d with Retry-After %.0f"), Case.Status, Case.Seconds);
		Run->Call(
		    What,
		    [Run, CasePtr]()
		    {
			    Run->Mock.ClearRequests();
			    Run->Service->GetDownloadInfo(CasePtr->ItemId, TEXT("1.0.0"), TEXT("MetaHumanSDK"), TArray<FArtifactAgreement>(), false, Run->OnLink());
		    },
		    Run->Link,
		    [Run, CasePtr, What]()
		    {
			    FAutomationTestBase& Test = Run->Test;
			    ExpectValue(*Run, Run->Link, What);
			    const TArray<FArtifactMockRequest> Requests = Run->Requests(TEXT("download-info"));
			    if (Test.TestEqual(*FString::Printf(TEXT("%s: two requests, saw %s"), *What, *DescribeRequests(Requests)), Requests.Num(), 2))
			    {
				    Test.TestEqual(*(What + TEXT(": first reply")), Requests[0].Status, CasePtr->Status);
				    Test.TestEqual(*(What + TEXT(": second reply")), Requests[1].Status, 200);
			    }
			    // Backoff would be 2 to 4 s.
			    const double Elapsed = Run->Link.ElapsedSeconds();
			    Test.TestTrue(
			        *FString::Printf(TEXT("%s: waited for Retry-After, not the backoff: %.2f s"), *What, Elapsed),
			        Elapsed >= CasePtr->Seconds - 0.5 && Elapsed < CasePtr->Seconds + 3.0
			    );
		    },
		    Case.Seconds + 15.0
		);
	}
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

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this);
	Run->Limits.SetRetries(3);

	// No item 'gone': every call is a 404. Retry-After keeps the retries short.
	const FString Config = Json(TEXT("{'faults':[{'call':'download-info','id':'gone','status':404,'code':null,'detail':'Not found.','retryAfter':1}]}"));
	if (!Run->Start(Config, FixedToken(SecretToken)))
	{
		return false;
	}

	Run->Call(
	    TEXT("404 with a part on disk"),
	    [Run]()
	    {
		    Run->Mock.ClearRequests();
		    Run->Service->GetDownloadInfo(TEXT("gone"), TEXT("1.0.0"), TEXT("MetaHumanSDK"), TArray<FArtifactAgreement>(), true, Run->OnLink());
	    },
	    Run->Link,
	    [Run]()
	    {
		    if (const FArtifactServiceError* Error = ExpectError(*Run, Run->Link, TEXT("Part on disk")))
		    {
			    CheckError(*Run, TEXT("Part on disk"), *Error, 404, TEXT(""), EArtifactOutcome::NotFound);
		    }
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
		    Run->Service->GetDownloadInfo(TEXT("gone"), TEXT("1.0.0"), TEXT("MetaHumanSDK"), TArray<FArtifactAgreement>(), false, Run->OnLink());
	    },
	    Run->Link,
	    [Run]()
	    {
		    if (const FArtifactServiceError* Error = ExpectError(*Run, Run->Link, TEXT("No part")))
		    {
			    CheckError(*Run, TEXT("No part"), *Error, 404, TEXT(""), EArtifactOutcome::NotFound);
		    }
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
    FArtifactServiceTimeoutTest, "ArtifactDownloadManager.Service.Timeout", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceTimeoutTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::ServiceTestPrivate;

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this);
	Run->Limits.SetTimeoutSeconds(TrickleTimeoutSeconds);
	Run->Limits.SetRetries(0);

	// One byte every 20 s: only the call timeout can end it.
	const FString Config =
	    Json(TEXT("{'items':{'slow':{'files':[{'version':'1.0.0','size':8}]}},") TEXT("'faults':[{'call':'item','id':'slow','trickle':20}]}"));
	if (!Run->Start(Config, FixedToken(SecretToken)))
	{
		return false;
	}

	Run->Call(
	    TEXT("Item info that trickles in"),
	    [Run]()
	    {
		    Run->Service->FetchItemInfo(TEXT("slow"), Run->OnItemInfo());
	    },
	    Run->ItemInfo,
	    [Run]()
	    {
		    FAutomationTestBase& Test = Run->Test;
		    const FArtifactServiceError* Error = ExpectError(*Run, Run->ItemInfo, TEXT("Trickle"));
		    if (!Error)
		    {
			    return;
		    }
		    const FString Seen = FString::Printf(TEXT("Trickle (%s)"), *DescribeError(*Error));
		    Test.TestEqual(*(Seen + TEXT(": HttpStatus")), Error->HttpStatus, 0);
		    Test.TestEqual(*(Seen + TEXT(": Code")), Error->Code, FString());
		    Test.TestTrue(*(Seen + TEXT(": Reason is TimedOut")), Error->Reason == EHttpFailureReason::TimedOut);
		    // No HTTP status at all: the mapping says Offline.
		    CheckOutcome(Test, Seen, ArtifactOutcomeFromServiceError(*Error), EArtifactOutcome::Offline);
		    const double Elapsed = Run->ItemInfo.ElapsedSeconds();
		    Test.TestTrue(
		        *FString::Printf(TEXT("Ended near the %.0f s limit: %.2f s"), TrickleTimeoutSeconds, Elapsed),
		        Elapsed >= TrickleTimeoutSeconds - 0.5 && Elapsed < TrickleTimeoutSeconds + 6.0
		    );
	    },
	    TrickleTimeoutSeconds + 30.0
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactServiceReplyTooLargeTest, "ArtifactDownloadManager.Service.ReplyTooLarge", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceReplyTooLargeTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager;
	using namespace UE::ArtifactDownloadManager::ServiceTestPrivate;

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this);
	Run->Limits.SetRetries(0);

	static const EJsonCall Calls[] = { EJsonCall::ItemInfo, EJsonCall::DownloadInfo, EJsonCall::Agreement, EJsonCall::Check };

	// Per call: token big-<call> gets 2 MiB, fits-<call> a little under 1 MiB.
	FString Faults;
	for (const EJsonCall Call : Calls)
	{
		Faults += FString::Printf(
		    TEXT("%s{'call':'%s','token':'big-%s','padTo':%lld},{'call':'%s','token':'fits-%s','padTo':%lld}"),
		    Faults.IsEmpty() ? TEXT("") : TEXT(","),
		    JsonCallName(Call),
		    JsonCallName(Call),
		    2 * MaxServiceReplyBytes,
		    JsonCallName(Call),
		    JsonCallName(Call),
		    MaxServiceReplyBytes - 4096
		);
	}
	if (!Run->Start(JsonCallConfig(Faults), NoToken()))
	{
		return false;
	}

	for (const EJsonCall Call : Calls)
	{
		const FString BigName = FString::Printf(TEXT("Over 1 MiB on %s"), JsonCallName(Call));
		Run->Call(
		    BigName,
		    [Run, Call]()
		    {
			    Run->NewService(FixedToken(FString::Printf(TEXT("big-%s"), JsonCallName(Call))));
			    StartJsonCall(*Run, Call);
		    },
		    JsonReply(*Run, Call),
		    [Run, Call, BigName]()
		    {
			    if (const FArtifactServiceError* Error = ExpectError(*Run, JsonReply(*Run, Call), BigName))
			    {
				    CheckOutcome(Run->Test, BigName, ArtifactOutcomeFromServiceError(*Error), EArtifactOutcome::ServiceError);
				    Run->Test.TestTrue(*(BigName + TEXT(": bUnreadable")), Error->bUnreadable);
				    Run->Test.TestTrue(
				        *FString::Printf(TEXT("%s: Detail says too large, saw '%s'"), *BigName, *Error->Detail),
				        Error->Detail.Contains(TEXT("over the size limit"))
				    );
			    }
		    }
		);

		const FString FitsName = FString::Printf(TEXT("Under 1 MiB on %s"), JsonCallName(Call));
		Run->Call(
		    FitsName,
		    [Run, Call]()
		    {
			    Run->NewService(FixedToken(FString::Printf(TEXT("fits-%s"), JsonCallName(Call))));
			    StartJsonCall(*Run, Call);
		    },
		    JsonReply(*Run, Call),
		    [Run, Call, FitsName]()
		    {
			    const FReplyBase& Reply = JsonReply(*Run, Call);
			    if (Reply.Error.IsSet())
			    {
				    Run->Test.AddError(FString::Printf(TEXT("%s: failed: %s."), *FitsName, *DescribeError(Reply.Error.GetValue())));
			    }
		    }
		);
	}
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

	// Codes on for the agreement_required row. The https link comes from a fault matched by its token.
	const FString Config = Json(
	    TEXT("{'codes':true,'plugins':['MetaHumanSDK'],'agreements':{'eula':{'version':2,'body':'Text of eula'}},'items':{")
	        TEXT("'mh':{'files':[{'version':'1.1.0','size':10},{'version':'1.2.0','size':20},{'version':'1.2.1','size':30},{'version':'2.0.0','size':40}]},")
	            TEXT("'mh-eula':{'agreements':['eula'],'files':[{'version':'1.0.0','size':5}]}},")
	                TEXT("'faults':[{'call':'download-info','token':'https-link','patch':{'url':'https://cdn.example.com/mh.bin?cf_token=abc'}}]}")
	);
	if (!Run->Start(Config, FixedToken(SecretToken)))
	{
		return false;
	}

	// Accepted agreements must not reach the wire in 44.10.
	TArray<FArtifactAgreement> Accepted;
	FArtifactAgreement& AcceptedEula = Accepted.AddDefaulted_GetRef();
	AcceptedEula.Id = TEXT("eula");
	AcceptedEula.Version = 2;

	Run->Call(
	    TEXT("Range ^1.0.0"),
	    [Run, Accepted]()
	    {
		    Run->Mock.ClearRequests();
		    Run->Service->GetDownloadInfo(TEXT("mh"), TEXT("^1.0.0"), TEXT("MetaHumanSDK"), Accepted, false, Run->OnLink());
	    },
	    Run->Link,
	    [Run]()
	    {
		    FAutomationTestBase& Test = Run->Test;
		    if (const FArtifactLink* LinkValue = ExpectValue(*Run, Run->Link, TEXT("Range ^1.0.0")))
		    {
			    Test.TestEqual(TEXT("Range ^1.0.0: the exact version picked"), LinkValue->Version, FString(TEXT("1.2.1")));
			    Test.TestEqual(TEXT("Range ^1.0.0: size of 1.2.1"), LinkValue->Size, static_cast<int64>(30));
			    CheckSha256(Test, TEXT("Range ^1.0.0"), LinkValue->Sha256);
			    Test.TestTrue(TEXT("Range ^1.0.0: the mock's http link to 127.0.0.1 is kept"), LinkValue->Url.StartsWith(TEXT("http://127.0.0.1:")));
		    }
		    CheckDownloadInfoQuery(*Run, TEXT("Range ^1.0.0"), TEXT("^1.0.0"));
	    }
	);

	Run->Call(
	    TEXT("Range with spaces and comparison signs"),
	    [Run]()
	    {
		    Run->Mock.ClearRequests();
		    Run->Service->GetDownloadInfo(TEXT("mh"), TEXT(">=1.0.0 <2.0.0"), TEXT("MetaHumanSDK"), TArray<FArtifactAgreement>(), false, Run->OnLink());
	    },
	    Run->Link,
	    [Run]()
	    {
		    if (const FArtifactLink* LinkValue = ExpectValue(*Run, Run->Link, TEXT("Range >=1.0.0 <2.0.0")))
		    {
			    Run->Test.TestEqual(TEXT("Range >=1.0.0 <2.0.0: the exact version picked"), LinkValue->Version, FString(TEXT("1.2.1")));
		    }
		    CheckDownloadInfoQuery(*Run, TEXT("Range >=1.0.0 <2.0.0"), TEXT(">=1.0.0 <2.0.0"));
	    }
	);

	Run->Call(
	    TEXT("Exact version with end spaces"),
	    [Run]()
	    {
		    Run->Mock.ClearRequests();
		    Run->Service->GetDownloadInfo(TEXT("mh"), TEXT("  1.2.0 "), TEXT("MetaHumanSDK"), TArray<FArtifactAgreement>(), false, Run->OnLink());
	    },
	    Run->Link,
	    [Run]()
	    {
		    if (const FArtifactLink* LinkValue = ExpectValue(*Run, Run->Link, TEXT("Exact 1.2.0")))
		    {
			    Run->Test.TestEqual(TEXT("Exact 1.2.0: version"), LinkValue->Version, FString(TEXT("1.2.0")));
			    Run->Test.TestEqual(TEXT("Exact 1.2.0: size"), LinkValue->Size, static_cast<int64>(20));
		    }
		    CheckDownloadInfoQuery(*Run, TEXT("Exact 1.2.0"), TEXT("1.2.0"));
	    }
	);

	Run->Call(
	    TEXT("An https link"),
	    [Run]()
	    {
		    Run->NewService(FixedToken(TEXT("https-link")));
		    Run->Service->GetDownloadInfo(TEXT("mh"), TEXT("1.2.0"), TEXT("MetaHumanSDK"), TArray<FArtifactAgreement>(), false, Run->OnLink());
	    },
	    Run->Link,
	    [Run]()
	    {
		    if (const FArtifactLink* LinkValue = ExpectValue(*Run, Run->Link, TEXT("https link")))
		    {
			    Run->Test.TestEqual(TEXT("https link: url"), LinkValue->Url, FString(TEXT("https://cdn.example.com/mh.bin?cf_token=abc")));
		    }
		    Run->NewService(FixedToken(SecretToken));
	    }
	);

	Run->Call(
	    TEXT("Version nobody has"),
	    [Run]()
	    {
		    Run->Service->GetDownloadInfo(TEXT("mh"), TEXT("3.0.0"), TEXT("MetaHumanSDK"), TArray<FArtifactAgreement>(), false, Run->OnLink());
	    },
	    Run->Link,
	    [Run]()
	    {
		    if (const FArtifactServiceError* Error = ExpectError(*Run, Run->Link, TEXT("Version 3.0.0")))
		    {
			    CheckError(*Run, TEXT("Version 3.0.0"), *Error, 404, TEXT("version_not_found"), EArtifactOutcome::NotFound);
		    }
	    }
	);

	Run->Call(
	    TEXT("Item with an agreement not accepted"),
	    [Run]()
	    {
		    Run->Service->GetDownloadInfo(TEXT("mh-eula"), TEXT("1.0.0"), TEXT("MetaHumanSDK"), TArray<FArtifactAgreement>(), false, Run->OnLink());
	    },
	    Run->Link,
	    [Run]()
	    {
		    FAutomationTestBase& Test = Run->Test;
		    if (const FArtifactServiceError* Error = ExpectError(*Run, Run->Link, TEXT("Agreement not accepted")))
		    {
			    CheckError(*Run, TEXT("Agreement not accepted"), *Error, 403, TEXT("agreement_required"), EArtifactOutcome::LicenseRequired);
			    if (Test.TestEqual(TEXT("Agreement not accepted: one agreement listed"), Error->Agreements.Num(), 1))
			    {
				    Test.TestEqual(TEXT("Agreement not accepted: id"), Error->Agreements[0].Id, FString(TEXT("eula")));
				    Test.TestEqual(TEXT("Agreement not accepted: version"), Error->Agreements[0].Version, 2);
			    }
		    }
	    }
	);

	// Bad input is refused before any request, at Error.
	AddExpectedErrorPlain(TEXT("not sent: Item id, plugin name or version is not valid"), EAutomationExpectedErrorFlags::Contains, 4);

	struct FBadInput
	{
		const TCHAR* Name;
		const TCHAR* ItemId;
		const TCHAR* Version;
		const TCHAR* PluginName;
	};
	static const FBadInput BadInputs[] = {
		{ TEXT("Partial version"),    TEXT("mh"), TEXT("1.2"),     TEXT("MetaHumanSDK") },
		{ TEXT("Tab in the version"), TEXT("mh"), TEXT("1.2.0\t"), TEXT("MetaHumanSDK") },
		{ TEXT("Empty item id"),      TEXT(""),   TEXT("1.2.0"),   TEXT("MetaHumanSDK") },
		{ TEXT("Empty plugin name"),  TEXT("mh"), TEXT("1.2.0"),   TEXT("")             },
	};
	for (const FBadInput& Input : BadInputs)
	{
		const FBadInput* InputPtr = &Input;
		Run->Call(
		    Input.Name,
		    [Run, InputPtr]()
		    {
			    Run->Mock.ClearRequests();
			    Run->Service->GetDownloadInfo(
			        InputPtr->ItemId, InputPtr->Version, InputPtr->PluginName, TArray<FArtifactAgreement>(), false, Run->OnLink()
			    );
		    },
		    Run->Link,
		    [Run, InputPtr]()
		    {
			    CheckNotSent(*Run, InputPtr->Name, Run->Link, TEXT("bad_request"), EArtifactOutcome::InternalError);
		    }
		);
	}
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

	// The fault hands the files out of order and with an uppercase sha256.
	const FString Config = Json(
	    TEXT("{'agreements':{'eula-a':{'version':1},'eula-b':{'version':3}},'items':{")
	        TEXT("'three':{'latestVersion':'1.2.1','agreements':['eula-a','eula-b'],'files':[{'version':'1.2.1','size':300}]},")
	            TEXT("'nolive':{'latestVersion':null,'files':[{'version':'1.0.0','size':1}]}},")
	                TEXT("'faults':[{'call':'item','id':'three','patch':{'files':[")
	                    TEXT("{'version':'1.9.0','size':10,'sha256':'AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA'},")
	                        TEXT("{'version':'1.2.1','size':300,'sha256':'bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb'},")
	                            TEXT("{'version':'1.10.0','size':20,'sha256':'cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc'}]}}]}")
	);
	if (!Run->Start(Config, FixedToken(SecretToken)))
	{
		return false;
	}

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
		    if (Test.TestTrue(TEXT("Three versions: latestVersion is set"), Info->LatestVersion.IsSet()))
		    {
			    Test.TestEqual(TEXT("Three versions: latestVersion"), Info->LatestVersion.GetValue(), FString(TEXT("1.2.1")));
		    }

		    struct FExpectedFile
		    {
			    const TCHAR* Version;
			    int64 Size;
		    };
		    // Newest first, 1.10.0 above 1.9.0.
		    const FExpectedFile ExpectedFiles[] = {
			    { TEXT("1.10.0"), 20  },
			    { TEXT("1.9.0"),  10  },
			    { TEXT("1.2.1"),  300 },
		    };
		    if (Test.TestEqual(TEXT("Three versions: file count"), Info->Files.Num(), 3))
		    {
			    for (int32 Index = 0; Index < 3; ++Index)
			    {
				    const FArtifactFileInfo& File = Info->Files[Index];
				    Test.TestEqual(*FString::Printf(TEXT("Three versions: file %d"), Index), File.Version, FString(ExpectedFiles[Index].Version));
				    Test.TestEqual(*FString::Printf(TEXT("Three versions: size of %s"), *File.Version), File.Size, ExpectedFiles[Index].Size);
				    CheckSha256(Test, FString::Printf(TEXT("Three versions: %s"), *File.Version), File.Sha256);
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
	    TEXT("Item with nothing labelled latest"),
	    [Run]()
	    {
		    Run->Service->FetchItemInfo(TEXT("nolive"), Run->OnItemInfo());
	    },
	    Run->ItemInfo,
	    [Run]()
	    {
		    if (const FArtifactItemInfo* Info = ExpectValue(*Run, Run->ItemInfo, TEXT("Nothing latest")))
		    {
			    Run->Test.TestFalse(TEXT("Nothing latest: latestVersion null is unset"), Info->LatestVersion.IsSet());
			    Run->Test.TestEqual(TEXT("Nothing latest: files still listed"), Info->Files.Num(), 1);
			    Run->Test.TestEqual(TEXT("Nothing latest: no agreements"), Info->Agreements.Num(), 0);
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
		    if (const FArtifactServiceError* Error = ExpectError(*Run, Run->ItemInfo, TEXT("Item id typo")))
		    {
			    // Gamedev's 404: no code, its own sentence.
			    CheckError(*Run, TEXT("Item id typo"), *Error, 404, TEXT(""), EArtifactOutcome::NotFound);
			    Run->Test.TestEqual(TEXT("Item id typo: Detail"), Error->Detail, FString(TEXT("Not found.")));
		    }
	    }
	);
	Run->Finish();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactServiceTokenFreshTest, "ArtifactDownloadManager.Service.TokenFresh", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceTokenFreshTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::ServiceTestPrivate;

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this);
	Run->Limits.SetRetries(3);

	// No token list: the mock takes any bearer token.
	const FString Config = Json(TEXT("{'items':{'mh':{'files':[{'version':'1.0.0','size':8}]},'retry':{'files':[{'version':'1.0.0','size':8}]}},")
	                                TEXT("'faults':[{'call':'item','id':'retry','status':503,'retryAfter':1,'times':1}]}"));

	// A new token on each read.
	const TSharedRef<int32> Counter = MakeShared<int32>(0);
	if (!Run->Start(
	        Config,
	        [Counter]()
	        {
		        return FString::Printf(TEXT("%s-%d"), SecretToken, ++(*Counter));
	        }
	    ))
	{
		return false;
	}

	const FString BearerStart = FString(TEXT("Bearer ")) + SecretToken + TEXT("-");
	const TSharedRef<FString> FirstAuthorization = MakeShared<FString>();

	Run->Call(
	    TEXT("First call"),
	    [Run]()
	    {
		    Run->Mock.ClearRequests();
		    Run->Service->FetchItemInfo(TEXT("mh"), Run->OnItemInfo());
	    },
	    Run->ItemInfo,
	    [Run, FirstAuthorization, BearerStart]()
	    {
		    ExpectValue(*Run, Run->ItemInfo, TEXT("First call"));
		    const TArray<FArtifactMockRequest> Requests = Run->Requests(TEXT("item"));
		    if (Run->Test.TestEqual(*FString::Printf(TEXT("First call: one request, saw %s"), *DescribeRequests(Requests)), Requests.Num(), 1))
		    {
			    *FirstAuthorization = Requests[0].Authorization;
			    Run->Test.TestTrue(TEXT("First call: bearer header from the getter"), FirstAuthorization->StartsWith(BearerStart));
		    }
	    }
	);

	Run->Call(
	    TEXT("Second call"),
	    [Run]()
	    {
		    Run->Mock.ClearRequests();
		    Run->Service->FetchItemInfo(TEXT("mh"), Run->OnItemInfo());
	    },
	    Run->ItemInfo,
	    [Run, FirstAuthorization, BearerStart]()
	    {
		    ExpectValue(*Run, Run->ItemInfo, TEXT("Second call"));
		    const TArray<FArtifactMockRequest> Requests = Run->Requests(TEXT("item"));
		    if (Run->Test.TestEqual(*FString::Printf(TEXT("Second call: one request, saw %s"), *DescribeRequests(Requests)), Requests.Num(), 1))
		    {
			    Run->Test.TestTrue(TEXT("Second call: bearer header"), Requests[0].Authorization.StartsWith(BearerStart));
			    Run->Test.TestTrue(TEXT("Second call: token read again, not cached"), Requests[0].Authorization != *FirstAuthorization);
		    }
	    }
	);

	Run->Call(
	    TEXT("Call with one retry"),
	    [Run]()
	    {
		    Run->Mock.ClearRequests();
		    Run->Service->FetchItemInfo(TEXT("retry"), Run->OnItemInfo());
	    },
	    Run->ItemInfo,
	    [Run, BearerStart]()
	    {
		    ExpectValue(*Run, Run->ItemInfo, TEXT("Retry"));
		    const TArray<FArtifactMockRequest> Requests = Run->Requests(TEXT("item"));
		    if (Run->Test.TestEqual(*FString::Printf(TEXT("Retry: two requests, saw %s"), *DescribeRequests(Requests)), Requests.Num(), 2))
		    {
			    Run->Test.TestEqual(TEXT("Retry: first reply"), Requests[0].Status, 503);
			    Run->Test.TestEqual(TEXT("Retry: second reply"), Requests[1].Status, 200);
			    Run->Test.TestTrue(TEXT("Retry: bearer header on the retry"), Requests[1].Authorization.StartsWith(BearerStart));
			    Run->Test.TestTrue(TEXT("Retry: token read again for the retry"), Requests[0].Authorization != Requests[1].Authorization);
		    }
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
	const FString Config = Json(TEXT("{'tokens':{'user':{},'insider':{'private':true},'stale':{'invalid':true}},")
	                                TEXT("'agreements':{'eula':{'version':2,'body':'x'}},")
	                                    TEXT("'items':{'priv':{'files':[{'version':'1.0.0','size':1},{'version':'1.1.0','size':2,'private':true}]}}}"));
	if (!Run->Start(Config, NoToken()))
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

	// 44.10 is signed in only: no call goes out without a token.
	Run->Call(
	    TEXT("Item info without a token"),
	    [Run]()
	    {
		    Run->Service->FetchItemInfo(TEXT("priv"), Run->OnItemInfo());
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
		    Run->Service->GetDownloadInfo(TEXT("priv"), TEXT("1.0.0"), TEXT("MetaHumanSDK"), TArray<FArtifactAgreement>(), false, Run->OnLink());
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
		    const TArray<FArtifactMockRequest> Requests = Run->AllRequests();
		    Run->Test.TestEqual(*FString::Printf(TEXT("No token: the mock saw nothing, saw %s"), *DescribeRequests(Requests)), Requests.Num(), 0);
	    }
	);

	Run->Call(
	    TEXT("Item info with an invalid token"),
	    [Run]()
	    {
		    Run->NewService(FixedToken(TEXT("stale")));
		    Run->Service->FetchItemInfo(TEXT("priv"), Run->OnItemInfo());
	    },
	    Run->ItemInfo,
	    [Run]()
	    {
		    if (const FArtifactServiceError* Error = ExpectError(*Run, Run->ItemInfo, TEXT("Invalid token")))
		    {
			    CheckError(*Run, TEXT("Invalid token"), *Error, 401, TEXT(""), EArtifactOutcome::NotSignedIn);
			    Run->Test.TestEqual(TEXT("Invalid token: Detail"), Error->Detail, FString(TEXT("Invalid access token.")));
		    }
	    }
	);

	Run->Call(
	    TEXT("Item info as a user outside the private group"),
	    [Run]()
	    {
		    Run->NewService(FixedToken(TEXT("user")));
		    Run->Test.TestTrue(TEXT("User: HasToken"), Run->Service->HasToken());
		    Run->Mock.ClearRequests();
		    Run->Service->FetchItemInfo(TEXT("priv"), Run->OnItemInfo());
	    },
	    Run->ItemInfo,
	    [Run]()
	    {
		    if (const FArtifactItemInfo* Info = ExpectValue(*Run, Run->ItemInfo, TEXT("User")))
		    {
			    Run->Test.TestEqual(TEXT("User: only the public version"), Info->Files.Num(), 1);
		    }
		    const TArray<FArtifactMockRequest> Requests = Run->Requests(TEXT("item"));
		    if (Run->Test.TestEqual(*FString::Printf(TEXT("User: one request, saw %s"), *DescribeRequests(Requests)), Requests.Num(), 1))
		    {
			    Run->Test.TestEqual(TEXT("User: bearer header"), Requests[0].Authorization, FString(TEXT("Bearer user")));
		    }
	    }
	);

	Run->Call(
	    TEXT("Item info as a user in the private group"),
	    [Run]()
	    {
		    Run->NewService(FixedToken(TEXT("insider")));
		    Run->Service->FetchItemInfo(TEXT("priv"), Run->OnItemInfo());
	    },
	    Run->ItemInfo,
	    [Run]()
	    {
		    if (const FArtifactItemInfo* Info = ExpectValue(*Run, Run->ItemInfo, TEXT("Insider")))
		    {
			    Run->Test.TestEqual(TEXT("Insider: both versions"), Info->Files.Num(), 2);
			    const bool bHasPrivate = Info->Files.ContainsByPredicate(
			        [](const FArtifactFileInfo& File)
			        {
				        return File.Version == TEXT("1.1.0");
			        }
			    );
			    Run->Test.TestTrue(TEXT("Insider: the private version is listed"), bHasPrivate);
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
	const FString Config =
	    Json(FString::Printf(TEXT("{'agreements':{'eula':{'version':2,'body':'Text of eula'}},'accepted':{'%s':{'eula':1}}}"), SecretToken));
	if (!Run->Start(Config, FixedToken(SecretToken)))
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
		    if (Run->Accept.Error.IsSet())
		    {
			    Test.AddError(FString::Printf(TEXT("Accept failed: %s."), *DescribeError(Run->Accept.Error.GetValue())));
		    }
		    const TArray<FArtifactMockRequest> Requests = Run->Requests(TEXT("agreement-accept"));
		    if (Test.TestEqual(*FString::Printf(TEXT("Accept: one request, saw %s"), *DescribeRequests(Requests)), Requests.Num(), 1))
		    {
			    Test.TestEqual(TEXT("Accept: method"), Requests[0].Method, FString(TEXT("POST")));
			    Test.TestEqual(TEXT("Accept: agreement id"), Requests[0].Id, FString(TEXT("eula")));
			    Test.TestEqual(TEXT("Accept: body"), Requests[0].Body, FString(TEXT("{\"version\":2}")));
			    Test.TestEqual(TEXT("Accept: bearer header"), Requests[0].Authorization, FString(TEXT("Bearer ")) + SecretToken);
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
		    if (const FArtifactServiceError* Error = ExpectError(*Run, Run->Agreement, TEXT("Unknown agreement")))
		    {
			    CheckError(*Run, TEXT("Unknown agreement"), *Error, 404, TEXT(""), EArtifactOutcome::NotFound);
		    }
	    }
	);

	// Bad ids and versions are refused before any request, at Error.
	AddExpectedErrorPlain(TEXT("not sent: Agreement id"), EAutomationExpectedErrorFlags::Contains, 0);

	struct FBadAgreement
	{
		const TCHAR* Name;
		const TCHAR* Id;
		int32 Version;
	};
	static const FBadAgreement BadAgreements[] = {
		{ TEXT("Empty id"),        TEXT(""),       2 },
		{ TEXT("Id with a colon"), TEXT("eula:2"), 2 },
		{ TEXT("Id with a comma"), TEXT("eula,b"), 2 },
		{ TEXT("Version 0"),       TEXT("eula"),   0 },
	};
	for (const FBadAgreement& Bad : BadAgreements)
	{
		const FBadAgreement* BadPtr = &Bad;
		Run->Call(
		    FString::Printf(TEXT("Accept: %s"), Bad.Name),
		    [Run, BadPtr]()
		    {
			    Run->Mock.ClearRequests();
			    Run->Service->AcceptAgreement(BadPtr->Id, BadPtr->Version, Run->OnAccept());
		    },
		    Run->Accept,
		    [Run, BadPtr]()
		    {
			    CheckNotSent(*Run, FString::Printf(TEXT("Accept: %s"), BadPtr->Name), Run->Accept, TEXT("bad_request"), EArtifactOutcome::InternalError);
		    }
		);
		if (Bad.Version < 1)
		{
			continue;
		}
		Run->Call(
		    FString::Printf(TEXT("Fetch: %s"), Bad.Name),
		    [Run, BadPtr]()
		    {
			    Run->Mock.ClearRequests();
			    Run->Service->FetchAgreement(BadPtr->Id, Run->OnAgreement());
		    },
		    Run->Agreement,
		    [Run, BadPtr]()
		    {
			    CheckNotSent(*Run, FString::Printf(TEXT("Fetch: %s"), BadPtr->Name), Run->Agreement, TEXT("bad_request"), EArtifactOutcome::InternalError);
		    }
		);
		Run->Call(
		    FString::Printf(TEXT("Check: %s"), Bad.Name),
		    [Run, BadPtr]()
		    {
			    Run->Mock.ClearRequests();
			    Run->Service->CheckAgreement(BadPtr->Id, Run->OnCheck());
		    },
		    Run->Check,
		    [Run, BadPtr]()
		    {
			    CheckNotSent(*Run, FString::Printf(TEXT("Check: %s"), BadPtr->Name), Run->Check, TEXT("bad_request"), EArtifactOutcome::InternalError);
		    }
		);
	}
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
	if (!Run->Start(Config, FixedToken(SecretToken)))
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
    FArtifactServiceStrictJsonTest, "ArtifactDownloadManager.Service.StrictJson", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactServiceStrictJsonTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::ServiceTestPrivate;

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this);
	Run->Limits.SetRetries(0);

	// One fault per row, matched by the bearer token.
	FString Faults;
	for (const FJsonRow& Row : JsonRows)
	{
		Faults += FString::Printf(
		    TEXT("%s{'call':'%s','token':'%s','patch':{%s}}"), Faults.IsEmpty() ? TEXT("") : TEXT(","), JsonCallName(Row.Call), Row.Name, Row.Patch
		);
	}
	if (!Run->Start(JsonCallConfig(Faults), NoToken()))
	{
		return false;
	}

	for (const FJsonRow& Row : JsonRows)
	{
		const FJsonRow* RowPtr = &Row;
		Run->Call(
		    Row.Name,
		    [Run, RowPtr]()
		    {
			    Run->NewService(FixedToken(RowPtr->Name));
			    StartJsonCall(*Run, RowPtr->Call);
		    },
		    JsonReply(*Run, Row.Call),
		    [Run, RowPtr]()
		    {
			    CheckJsonRow(*Run, *RowPtr);
		    }
		);
	}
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

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this);
	Run->Limits.SetRetries(3);

	// Every first attempt gets a 503 with a short Retry-After.
	const FString Config = Json(TEXT("{'items':{'mh':{'files':[{'version':'1.0.0','size':8}]}},") TEXT("'agreements':{'eula':{'version':2,'body':'x'}},")
	                                TEXT("'faults':[{'call':'item','id':'mh','status':503,'retryAfter':1,'times':1},")
	                                    TEXT("{'call':'agreement-accept','id':'eula','status':503,'retryAfter':1,'times':1}]}"));
	if (!Run->Start(Config, NoToken()))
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
			    Run->Test.TestEqual(
			        TEXT("Item info signed out: first attempt had the token"), Requests[0].Authorization, FString(TEXT("Bearer ")) + SecretToken
			    );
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

	const TSharedRef<FServiceTestRun> Run = MakeShared<FServiceTestRun>(*this);
	Run->Limits.SetRetries(1);

	// The first accept gets a 503 with a 2 s Retry-After. The token stays, so only the sign-out can stop the retry.
	const FString Config = Json(TEXT("{'agreements':{'eula':{'version':2,'body':'x'}},")
	                                TEXT("'faults':[{'call':'agreement-accept','id':'eula','status':503,'retryAfter':2,'times':1}]}"));
	if (!Run->Start(Config, FixedToken(SecretToken)))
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
