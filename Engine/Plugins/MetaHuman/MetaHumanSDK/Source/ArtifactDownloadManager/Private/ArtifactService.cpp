// Copyright Epic Games, Inc. All Rights Reserved.

#include "ArtifactService.h"

#include "CoreGlobals.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "HttpRetrySystem.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Interfaces/OnlineIdentityInterface.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#include "ArtifactDownloadManagerLimits.h"
#include "ArtifactDownloadManagerLog.h"

namespace UE::ArtifactDownloadManager::ServicePrivate
{
// Requests: paths, names for the log, and what a finished request hands back.

const TCHAR* const ContentPath = TEXT("/api/ue/content/");
const TCHAR* const CorrelationIdHeader = TEXT("x-epic-correlation-id");

/** Control characters become spaces. */
FString CleanServiceText(const FStringView Text)
{
	FString Clean(Text);
	for (TCHAR& Char : Clean)
	{
		if (FChar::IsControl(Char))
		{
			Char = TEXT(' ');
		}
	}
	return Clean;
}

FString ItemPath(const FString& ItemId)
{
	return FString(ContentPath) + TEXT("items/") + FGenericPlatformHttp::UrlEncode(ItemId);
}

FString AgreementPath(const FString& AgreementId)
{
	return FString(ContentPath) + TEXT("agreements/") + FGenericPlatformHttp::UrlEncode(AgreementId);
}

/** For the log. The id is the caller's, cleaned. */
FString Describe(const TCHAR* What, const FString& Id)
{
	return FString::Printf(TEXT("%s '%s'"), What, *CleanServiceText(Id));
}

/** A 2xx reply. */
struct FServiceBody
{
	/** Null when the call needs no body. */
	TSharedPtr<FJsonObject> Body;

	int32 HttpStatus = 0;

	/** Cleaned x-epic-correlation-id, for the log. */
	FString CorrelationId;
};

using FServiceReply = TValueOrError<FServiceBody, FArtifactError>;
using FOnServiceReply = TFunction<void(FServiceReply&&)>;

// Errors: a failed reply becomes an FArtifactError and one log line.

/** A known service error code and the outcome it means. */
struct FCodeOutcome
{
	const TCHAR* Code;
	EArtifactOutcome Outcome;
};

/** Error codes the service is known to send. Any other is unknown. */
const FCodeOutcome CodeOutcomes[] = {
	{ TEXT("agreement_not_accepted"), EArtifactOutcome::LicenseRequired },
	{ TEXT("auth_required"),          EArtifactOutcome::NotSignedIn     },
	{ TEXT("token_invalid"),          EArtifactOutcome::NotSignedIn     },
	{ TEXT("country_restricted"),     EArtifactOutcome::Refused         },
	{ TEXT("age_restricted"),         EArtifactOutcome::Refused         },
	{ TEXT("forbidden"),              EArtifactOutcome::Refused         },
	{ TEXT("plugin_not_allowed"),     EArtifactOutcome::Refused         },
	{ TEXT("disabled"),               EArtifactOutcome::NotFound        },
	{ TEXT("item_not_found"),         EArtifactOutcome::NotFound        },
	{ TEXT("version_not_found"),      EArtifactOutcome::NotFound        },
	{ TEXT("withdrawn"),              EArtifactOutcome::NotFound        },
	{ TEXT("unknown_plugin"),         EArtifactOutcome::InternalError   },
	{ TEXT("bad_request"),            EArtifactOutcome::InternalError   },
	{ TEXT("rate_limited"),           EArtifactOutcome::ServiceError    },
	{ TEXT("service_unavailable"),    EArtifactOutcome::ServiceError    },
};

/** Unset for an unknown code. */
TOptional<EArtifactOutcome> OutcomeFromCode(const FString& Code)
{
	for (const FCodeOutcome& Entry : CodeOutcomes)
	{
		if (Code == Entry.Code)
		{
			return Entry.Outcome;
		}
	}
	return TOptional<EArtifactOutcome>();
}

/** Used when the reply has no known code. */
EArtifactOutcome OutcomeFromStatus(const int32 HttpStatus)
{
	switch (HttpStatus)
	{
	case 400:
		return EArtifactOutcome::InternalError;
	case 401:
		return EArtifactOutcome::NotSignedIn;
	case 403:
	case 451:
		return EArtifactOutcome::Refused;
	case 404:
	case 410:
		return EArtifactOutcome::NotFound;
	default:
		// 429 and 5xx past the retries, and any other status.
		return EArtifactOutcome::ServiceError;
	}
}

FString ToCompactJson(const TSharedPtr<FJsonValue>& Value)
{
	FString Text;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
	    TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
	FJsonSerializer::Serialize(Value, FString(), Writer);
	return Text;
}

[[nodiscard]] FArtifactError MakeNotSignedInError()
{
	return MakeArtifactError(EArtifactOutcome::NotSignedIn, TEXT("Not signed in"));
}

/** Set-up bugs are errors, a missing token is expected, the rest are warnings. */
void LogError(const FString& What, const FArtifactError& Error, const FString& Notes = FString(), const bool bSetUpBug = false)
{
	if (bSetUpBug || Error.Code == EArtifactOutcome::InternalError)
	{
		UE_LOGF(LogArtifactDownloadManager, Error, "%ls failed: %ls%ls.", *What, *Error.Detail, *Notes);
	}
	else if (Error.Code == EArtifactOutcome::NotSignedIn && Error.HttpStatus == 0)
	{
		UE_LOGF(LogArtifactDownloadManager, Log, "%ls failed: %ls%ls.", *What, *Error.Detail, *Notes);
	}
	else
	{
		UE_LOGF(LogArtifactDownloadManager, Warning, "%ls failed: %ls%ls.", *What, *Error.Detail, *Notes);
	}
}

/** The error in a reply that is not 2xx. A known code picks the outcome, else the status. */
FArtifactError ReadError(const FString& What, const int32 HttpStatus, const IHttpResponse& Response, const FString& CorrelationId)
{
	FArtifactError Error;
	Error.HttpStatus = HttpStatus;
	Error.Code = OutcomeFromStatus(HttpStatus);

	FString Code;
	FString DetailText;
	const TSharedPtr<FJsonObject> Body = ParseJsonObject(Response.GetContentAsString());
	if (Body.IsValid())
	{
		Body->TryGetStringField(TEXT("code"), Code);
		Code = CleanServiceText(Code);

		// On a 400 detail is an object, one entry per bad parameter.
		const TSharedPtr<FJsonValue> DetailValue = Body->TryGetField(TEXT("detail"));
		if (DetailValue.IsValid() && DetailValue->Type == EJson::String)
		{
			Error.ServiceMessage = CleanServiceText(DetailValue->AsString());
			DetailText = Error.ServiceMessage;
		}
		else if (DetailValue.IsValid() && !DetailValue->IsNull())
		{
			DetailText = CleanServiceText(ToCompactJson(DetailValue));
		}
	}

	FString Notes;
	const TOptional<EArtifactOutcome> CodeOutcome = OutcomeFromCode(Code);
	Error.Detail = FString::Printf(TEXT("HTTP %d"), HttpStatus);
	if (CodeOutcome.IsSet())
	{
		Error.Code = CodeOutcome.GetValue();
		Error.Detail += TEXT(", ") + Code;
	}
	else if (!Code.IsEmpty())
	{
		Notes += FString::Printf(TEXT(", unknown code '%s'"), *Code);
	}
	if (!DetailText.IsEmpty())
	{
		Error.Detail += TEXT(": ") + DetailText;
	}

	const TArray<TSharedPtr<FJsonValue>>* Agreements = nullptr;
	if (Error.Code == EArtifactOutcome::LicenseRequired && Body.IsValid() && Body->TryGetArrayField(TEXT("agreements"), Agreements))
	{
		for (const TSharedPtr<FJsonValue>& AgreementValue : *Agreements)
		{
			const TSharedPtr<FJsonObject>* AgreementObject = nullptr;
			if (AgreementValue->TryGetObject(AgreementObject))
			{
				FArtifactAgreement& Agreement = Error.Agreements.AddDefaulted_GetRef();
				(*AgreementObject)->TryGetStringField(TEXT("id"), Agreement.Id);
				(*AgreementObject)->TryGetNumberField(TEXT("version"), Agreement.Version);
			}
		}
	}

	// FHttpRetrySystem does the wait. This is for the log.
	const int32 RetryAfterSeconds = FCString::Atoi(*Response.GetHeader(TEXT("Retry-After")).TrimStartAndEnd());
	if (RetryAfterSeconds > 0)
	{
		Notes += FString::Printf(TEXT(", Retry-After %d s"), RetryAfterSeconds);
	}
	Notes += FString::Printf(TEXT(", correlation id '%s'"), *CorrelationId);

	LogError(What, Error, Notes, Code == TEXT("plugin_not_allowed"));
	return Error;
}

/** Turns a finished request into a reply, and logs it. */
[[nodiscard]] FServiceReply MakeReply(
    const FString& What, const bool bSignedOut, const bool bConnected, const FHttpRequestPtr& Request, const FHttpResponsePtr& Response, const bool bNeedsBody
)
{
	const int32 HttpStatus = (bConnected && Response.IsValid()) ? Response->GetResponseCode() : 0;
	const FString CorrelationId = Response.IsValid() ? CleanServiceText(Response->GetHeader(CorrelationIdHeader)) : FString();

	if (bSignedOut)
	{
		const FArtifactError Error = MakeNotSignedInError();
		LogError(What, Error);
		return MakeError(Error);
	}

	if (HttpStatus <= 0)
	{
		const EHttpFailureReason Reason = Request.IsValid() ? Request->GetFailureReason() : EHttpFailureReason::Other;
		const FArtifactError Error = MakeArtifactError(EArtifactOutcome::Offline, FString::Printf(TEXT("No reply (%s)"), LexToString(Reason)));
		LogError(What, Error);
		return MakeError(Error);
	}

	if (!EHttpResponseCodes::IsOk(HttpStatus))
	{
		return MakeError(ReadError(What, HttpStatus, *Response, CorrelationId));
	}

	FServiceBody Reply;
	Reply.HttpStatus = HttpStatus;
	Reply.CorrelationId = CorrelationId;
	if (bNeedsBody)
	{
		Reply.Body = ParseJsonObject(Response->GetContentAsString());
		if (!Reply.Body.IsValid())
		{
			const FArtifactError Error =
			    MakeArtifactError(EArtifactOutcome::ServiceError, FString::Printf(TEXT("HTTP %d, not a JSON object"), HttpStatus), HttpStatus);
			LogError(What, Error, FString::Printf(TEXT(", correlation id '%s'"), *CorrelationId));
			return MakeError(Error);
		}
	}

	UE_LOGF(LogArtifactDownloadManager, Verbose, "%ls: HTTP %d, correlation id '%ls'.", *What, HttpStatus, *CorrelationId);
	return MakeValue(MoveTemp(Reply));
}

/** Hands an error on as it is, or the reply through Parse. */
template<typename ResultType, typename DelegateType, typename ParseType>
[[nodiscard]] FOnServiceReply MakeReplyHandler(DelegateType OnDone, ParseType Parse)
{
	return [OnDone = MoveTemp(OnDone), Parse = MoveTemp(Parse)](FServiceReply&& Reply)
	{
		if (Reply.HasError())
		{
			OnDone.ExecuteIfBound(ResultType(MakeError(Reply.StealError())));
			return;
		}
		OnDone.ExecuteIfBound(Parse(Reply.GetValue()));
	};
}

// Parsing: the fields each call reads from a 2xx reply. No shape checks.

/** A string field for the log, cleaned. Empty when missing. */
FString ReadLogField(const FJsonObject& Body, const TCHAR* Field)
{
	FString Value;
	Body.TryGetStringField(Field, Value);
	return CleanServiceText(Value);
}

/** https. Outside Shipping, http to 127.0.0.1 or localhost too, for the test mock. */
bool IsUsableLink(const FString& Url)
{
	if (IsHttpsUrl(Url))
	{
		return true;
	}

#if !UE_BUILD_SHIPPING
	if (Url.StartsWith(TEXT("http://"), ESearchCase::IgnoreCase))
	{
		const FString Domain = FGenericPlatformHttp::GetUrlDomain(Url);
		return Domain == TEXT("127.0.0.1") || Domain.Equals(TEXT("localhost"), ESearchCase::IgnoreCase);
	}
#endif

	return false;
}

FArtifactItemInfo ParseItemInfo(const FJsonObject& Body, const FString& ItemId)
{
	FArtifactItemInfo Info;
	Info.Id = ItemId;

	const TArray<TSharedPtr<FJsonValue>>* AgreementIds = nullptr;
	if (Body.TryGetArrayField(TEXT("agreements"), AgreementIds))
	{
		for (const TSharedPtr<FJsonValue>& IdValue : *AgreementIds)
		{
			FString Id;
			if (IdValue->TryGetString(Id))
			{
				Info.Agreements.AddDefaulted_GetRef().Id = Id;
			}
		}
	}

	const TArray<TSharedPtr<FJsonValue>>* Files = nullptr;
	if (Body.TryGetArrayField(TEXT("files"), Files))
	{
		for (const TSharedPtr<FJsonValue>& FileValue : *Files)
		{
			const TSharedPtr<FJsonObject>* FileObject = nullptr;
			if (FileValue->TryGetObject(FileObject))
			{
				FArtifactFileInfo& File = Info.Files.AddDefaulted_GetRef();
				(*FileObject)->TryGetStringField(TEXT("version"), File.Version);
				(*FileObject)->TryGetNumberField(TEXT("size"), File.Size);
				(*FileObject)->TryGetStringField(TEXT("sha256"), File.Sha256);

				// The first file labelled LIVE is the live version.
				const TArray<TSharedPtr<FJsonValue>>* Labels = nullptr;
				if (!Info.LiveVersion.IsSet() && (*FileObject)->TryGetArrayField(TEXT("labels"), Labels))
				{
					for (const TSharedPtr<FJsonValue>& LabelValue : *Labels)
					{
						FString Label;
						if (LabelValue->TryGetString(Label) && Label.Equals(TEXT("LIVE"), ESearchCase::CaseSensitive))
						{
							Info.LiveVersion = File.Version;
							break;
						}
					}
				}
			}
		}
	}

	return Info;
}

/** The only link check: the url must be https. */
FArtifactLinkResult ParseLink(const FServiceBody& Reply)
{
	FArtifactLink Link;
	Reply.Body->TryGetStringField(TEXT("version"), Link.Version);
	Reply.Body->TryGetNumberField(TEXT("size"), Link.Size);
	Reply.Body->TryGetStringField(TEXT("sha256"), Link.Sha256);
	Reply.Body->TryGetStringField(TEXT("url"), Link.Url);

	if (!IsUsableLink(Link.Url))
	{
		// Origin only.
		const FString Origin = CleanServiceText(GetUrlOriginForLog(Link.Url));
		return MakeError(MakeArtifactError(
		    EArtifactOutcome::ServiceError, FString::Printf(TEXT("HTTP %d, link is not https: %s"), Reply.HttpStatus, *Origin), Reply.HttpStatus
		));
	}
	return MakeValue(MoveTemp(Link));
}

FArtifactAgreement ParseAgreement(const FJsonObject& Body, const FString& AgreementId)
{
	FArtifactAgreement Agreement;
	Agreement.Id = AgreementId;
	Body.TryGetNumberField(TEXT("version"), Agreement.Version);
	Body.TryGetStringField(TEXT("body"), Agreement.Text);
	return Agreement;
}

FArtifactAgreementCheck ParseAgreementCheck(const FJsonObject& Body)
{
	FArtifactAgreementCheck Check;
	Body.TryGetNumberField(TEXT("version"), Check.Version);
	Body.TryGetBoolField(TEXT("accepted"), Check.bAccepted);
	return Check;
}
} // namespace UE::ArtifactDownloadManager::ServicePrivate

/** Shared with the in-flight callbacks, so a late reply finds out the service is gone. */
struct FArtifactService::FImpl : public TSharedFromThis<FArtifactService::FImpl, ESPMode::ThreadSafe>
{
	using FServiceReply = UE::ArtifactDownloadManager::ServicePrivate::FServiceReply;
	using FOnServiceReply = UE::ArtifactDownloadManager::ServicePrivate::FOnServiceReply;
	using FRetryRequestRef = TSharedRef<FHttpRetrySystem::FRequest, ESPMode::ThreadSafe>;

	// No manager defaults: each request sets its own limits.
	FImpl(const FString& InBaseUrl, FArtifactTokenGetter&& InTokenGetter)
	    : BaseUrl(InBaseUrl)
	    , TokenGetter(MoveTemp(InTokenGetter))
	    , RetryManager(
	          MakeShared<FHttpRetrySystem::FManager>(FHttpRetrySystem::FRetryLimitCountSetting(), FHttpRetrySystem::FRetryTimeoutRelativeSecondsSetting())
	      )
	{
		while (BaseUrl.EndsWith(TEXT("/")))
		{
			BaseUrl.LeftChopInline(1);
		}
	}

	FString GetToken() const
	{
		return TokenGetter ? TokenGetter() : UE::ArtifactDownloadManager::TokenFromOnlineSubsystem();
	}

	/** Sets the bearer header and returns true when a token is at hand. Else changes nothing. */
	bool SetAuthHeader(IHttpRequest& Request) const
	{
		const FString Token = GetToken();
		if (Token.IsEmpty())
		{
			return false;
		}
		Request.SetHeader(TEXT("Authorization"), TEXT("Bearer ") + Token);
		return true;
	}

	/** Statuses the retry manager tries again. */
	static FHttpRetrySystem::FRetryResponseCodes GetRetryStatusCodes(const bool bRetryNotFound)
	{
		FHttpRetrySystem::FRetryResponseCodes Codes{ 429, 500, 502, 503, 504 };
		if (bRetryNotFound)
		{
			Codes.Add(404);
		}
		return Codes;
	}

	/** Accept is a POST: a retried accept is harmless. */
	static const FHttpRetrySystem::FRetryVerbs& GetRetryVerbs()
	{
		static const FHttpRetrySystem::FRetryVerbs Verbs{ FName(TEXT("GET")), FName(TEXT("POST")) };
		return Verbs;
	}

	/** A retrying request with the limits, Accept and the JSON content. Callbacks on the game thread. */
	[[nodiscard]] FRetryRequestRef CreateRequest(const TCHAR* Verb, const FString& Path, const FString& Content, const bool bRetryNotFound) const
	{
		using namespace UE::ArtifactDownloadManager;
		using namespace UE::ArtifactDownloadManager::ServicePrivate;

		// Read at each call, a test may change them.
		const FArtifactLimits& Limits = GetLimits();
		const FRetryRequestRef Request = RetryManager->CreateRequest(
		    FHttpRetrySystem::FRetryLimitCountSetting(static_cast<uint32>(Limits.ServiceCallRetries)),
		    FHttpRetrySystem::FRetryTimeoutRelativeSecondsSetting(static_cast<double>(Limits.ServiceCallTimeoutSeconds)),
		    GetRetryStatusCodes(bRetryNotFound),
		    GetRetryVerbs()
		);

		Request->SetVerb(Verb);
		Request->SetURL(BaseUrl + Path);
		Request->SetHeader(TEXT("Accept"), TEXT("application/json"));
		if (!Content.IsEmpty())
		{
			Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
			Request->SetContentAsString(Content);
		}
		Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);
		return Request;
	}

	/** Sends one signed-in request. OnReply runs once on the game thread, not after destruction. */
	void Send(const TCHAR* Verb, const FString& Path, const FString& Content, const FString& What, const bool bNeedsBody, const bool bRetryNotFound, FOnServiceReply OnReply)
	{
		using namespace UE::ArtifactDownloadManager;
		using namespace UE::ArtifactDownloadManager::ServicePrivate;

		const FRetryRequestRef Request = CreateRequest(Verb, Path, Content, bRetryNotFound);
		if (!SetAuthHeader(*Request))
		{
			FailLater(What, MakeNotSignedInError(), MoveTemp(OnReply));
			return;
		}
		WatchSignOut();

		InFlight.Add({ Request, What });
		Request->OnRequestWillRetry().BindSP(this, &FImpl::OnWillRetry);

		// Copied, not moved: the start-failure path below still needs it.
		Request->OnProcessRequestComplete().BindSP(this, &FImpl::OnComplete, What, bNeedsBody, OnReply);
		UE_LOGF(LogArtifactDownloadManager, Verbose, "%ls: %ls sent.", *What, Verb);

		if (!Request->ProcessRequest())
		{
			// Only when the retry manager is gone. The HTTP module fires no completion then.
			RemoveInFlight(Request);
			Request->OnProcessRequestComplete().Unbind();
			Request->OnRequestWillRetry().Unbind();
			FailLater(What, MakeArtifactError(EArtifactOutcome::Offline, TEXT("Request could not start")), MoveTemp(OnReply));
		}
	}

	/** Fires before the wait. A sign-out during the wait is caught by HandleSignOut. */
	void OnWillRetry(FHttpRequestPtr Request, FHttpResponsePtr Response, const float SecondsToRetry)
	{
		using namespace UE::ArtifactDownloadManager::ServicePrivate;

		FInFlight* Call = FindInFlight(Request);
		if (bShutDown || Call == nullptr || !IsInGameThread())
		{
			return;
		}

		// The old token must not go out again. Cancelling here skips the retry.
		if (Call->bSignedOut || !SetAuthHeader(*Request))
		{
			Call->bSignedOut = true;
			UE_LOGF(LogArtifactDownloadManager, Log, "%ls: signed out, not retried.", *Call->What);
			Request->CancelRequest();
			return;
		}

		const int32 Status = Response.IsValid() ? Response->GetResponseCode() : 0;
		const FString CorrelationId = Response.IsValid() ? CleanServiceText(Response->GetHeader(CorrelationIdHeader)) : FString();
		UE_LOGF(
		    LogArtifactDownloadManager, Log, "%ls: HTTP %d, retrying in %.1f s, correlation id '%ls'.", *Call->What, Status, SecondsToRetry, *CorrelationId
		);
	}

	void OnComplete(FHttpRequestPtr Request, FHttpResponsePtr Response, const bool bConnected, const FString What, const bool bNeedsBody, const FOnServiceReply OnReply)
	{
		using namespace UE::ArtifactDownloadManager::ServicePrivate;

		if (bShutDown)
		{
			return;
		}

		const FInFlight* Call = FindInFlight(Request);
		const bool bSignedOut = Call != nullptr && Call->bSignedOut;
		RemoveInFlight(Request);

		OnReply(MakeReply(What, bSignedOut, bConnected, Request, Response, bNeedsBody));
	}

	/** Reports an error on the next tick. No request is sent. */
	void FailLater(const FString& What, FArtifactError&& Error, FOnServiceReply OnReply)
	{
		using namespace UE::ArtifactDownloadManager::ServicePrivate;

		LogError(What, Error);

		TWeakPtr<FImpl, ESPMode::ThreadSafe> WeakThis = AsShared();
		FTSTicker::GetCoreTicker().AddTicker(
		    TEXT("FArtifactService::FailLater"),
		    0.f,
		    [WeakThis, Error = MoveTemp(Error), OnReply = MoveTemp(OnReply)](float) mutable
		    {
			    const TSharedPtr<FImpl, ESPMode::ThreadSafe> This = WeakThis.Pin();
			    if (This.IsValid() && !This->bShutDown)
			    {
				    OnReply(FServiceReply(MakeError(MoveTemp(Error))));
			    }
			    return false;
		    }
		);
	}

	/** Subscribes once to the online subsystem's sign-out. Not with a token getter. */
	void WatchSignOut()
	{
		if (TokenGetter || LoginStatusHandle.IsValid())
		{
			return;
		}
		const IOnlineIdentityPtr Identity = UE::ArtifactDownloadManager::GetOnlineIdentity();
		if (!Identity.IsValid())
		{
			return;
		}
		WatchedIdentity = Identity;
		LoginStatusHandle =
		    Identity->AddOnLoginStatusChangedDelegate_Handle(0, FOnLoginStatusChangedDelegate::CreateSP(this, &FImpl::OnLoginStatusChanged));
	}

	void OnLoginStatusChanged(const int32 LocalUserNum, const ELoginStatus::Type OldStatus, const ELoginStatus::Type NewStatus, const FUniqueNetId& NewId)
	{
		// A failed refresh reports NotLoggedIn to NotLoggedIn, so only the new status counts.
		if (NewStatus != ELoginStatus::LoggedIn)
		{
			HandleSignOut();
		}
	}

	/** Ends every call in flight as NotSignedIn, retries waiting to be sent too. */
	void HandleSignOut()
	{
		if (bShutDown)
		{
			return;
		}

		// Flag them all first: a cancel can finish a call and change the list.
		TArray<FHttpRequestPtr> Requests;
		for (FInFlight& Call : InFlight)
		{
			Call.bSignedOut = true;
			UE_LOGF(LogArtifactDownloadManager, Log, "%ls: signed out, cancelled.", *Call.What);
			Requests.Add(Call.Request);
		}
		for (const FHttpRequestPtr& Request : Requests)
		{
			Request->CancelRequest();
		}
	}

	/** A request still running. */
	struct FInFlight
	{
		FHttpRequestPtr Request;
		FString What;

		/** The user signed out. The call ends as NotSignedIn. */
		bool bSignedOut = false;
	};

	FInFlight* FindInFlight(const FHttpRequestPtr& Request)
	{
		return InFlight.FindByPredicate(
		    [&Request](const FInFlight& Call)
		    {
			    return Call.Request == Request;
		    }
		);
	}

	void RemoveInFlight(const FHttpRequestPtr& Request)
	{
		InFlight.RemoveAll(
		    [&Request](const FInFlight& Call)
		    {
			    return Call.Request == Request;
		    }
		);
	}

	void Shutdown()
	{
		bShutDown = true;
		if (const IOnlineIdentityPtr Identity = WatchedIdentity.Pin())
		{
			Identity->ClearOnLoginStatusChangedDelegate_Handle(0, LoginStatusHandle);
		}
		for (const FInFlight& Call : InFlight)
		{
			Call.Request->CancelRequest();
		}
		InFlight.Empty();
	}

	FString BaseUrl;
	FArtifactTokenGetter TokenGetter;
	TSharedPtr<FHttpRetrySystem::FManager> RetryManager;
	TArray<FInFlight> InFlight;
	TWeakPtr<IOnlineIdentity, ESPMode::ThreadSafe> WatchedIdentity;
	FDelegateHandle LoginStatusHandle;
	bool bShutDown = false;
};

FArtifactService::FArtifactService(const FString& BaseUrl, FArtifactTokenGetter TokenGetter)
    : Impl(MakeShared<FImpl, ESPMode::ThreadSafe>(BaseUrl, MoveTemp(TokenGetter)))
{
}

FArtifactService::~FArtifactService()
{
	Impl->Shutdown();
}

void FArtifactService::HandleSignOut()
{
	Impl->HandleSignOut();
}

void FArtifactService::FetchItemInfo(const FString& ItemId, FOnArtifactItemInfo OnDone)
{
	using namespace UE::ArtifactDownloadManager::ServicePrivate;

	FOnServiceReply OnReply = MakeReplyHandler<FArtifactItemInfoResult>(
	    MoveTemp(OnDone),
	    [ItemId](const FServiceBody& Reply) -> FArtifactItemInfoResult
	    {
		    return MakeValue(ParseItemInfo(*Reply.Body, ItemId));
	    }
	);
	Impl->Send(TEXT("GET"), ItemPath(ItemId), FString(), Describe(TEXT("Item info"), ItemId), true, false, MoveTemp(OnReply));
}

void FArtifactService::GetDownloadInfo(const FString& ItemId, const FString& Version, const FString& PluginName, const bool bPartOnDisk, FOnArtifactLink OnDone)
{
	using namespace UE::ArtifactDownloadManager::ServicePrivate;

	const FString What = Describe(TEXT("Download info"), ItemId);
	FOnServiceReply OnReply = MakeReplyHandler<FArtifactLinkResult>(
	    MoveTemp(OnDone),
	    [What](const FServiceBody& Reply) -> FArtifactLinkResult
	    {
		    FArtifactLinkResult Link = ParseLink(Reply);
		    if (Link.HasError())
		    {
			    LogError(What, Link.GetError(), FString::Printf(TEXT(", correlation id '%s'"), *Reply.CorrelationId));
			    return Link;
		    }

		    // expiresAt is for the log only.
		    UE_LOGF(
		        LogArtifactDownloadManager,
		        Log,
		        "%ls: version '%ls', %lld bytes, link from '%ls', expires '%ls'.",
		        *What,
		        *Link.GetValue().Version,
		        Link.GetValue().Size,
		        *CleanServiceText(UE::ArtifactDownloadManager::GetUrlOriginForLog(Link.GetValue().Url)),
		        *ReadLogField(*Reply.Body, TEXT("expiresAt"))
		    );
		    return Link;
	    }
	);

	// acceptEulas is for anonymous callers, after 44.10.
	const FString Path = ItemPath(ItemId) + TEXT("/download-info?plugin=") + FGenericPlatformHttp::UrlEncode(PluginName) + TEXT("&version=")
	                   + FGenericPlatformHttp::UrlEncode(Version) + TEXT("&mode=direct");
	Impl->Send(TEXT("GET"), Path, FString(), What, true, bPartOnDisk, MoveTemp(OnReply));
}

void FArtifactService::FetchAgreement(const FString& AgreementId, FOnArtifactAgreement OnDone)
{
	using namespace UE::ArtifactDownloadManager::ServicePrivate;

	const FString What = Describe(TEXT("Agreement"), AgreementId);
	FOnServiceReply OnReply = MakeReplyHandler<FArtifactAgreementResult>(
	    MoveTemp(OnDone),
	    [AgreementId, What](const FServiceBody& Reply) -> FArtifactAgreementResult
	    {
		    FArtifactAgreement Agreement = ParseAgreement(*Reply.Body, AgreementId);
		    UE_LOGF(
		        LogArtifactDownloadManager,
		        Log,
		        "%ls: version %d, locale '%ls', country '%ls'.",
		        *What,
		        Agreement.Version,
		        *ReadLogField(*Reply.Body, TEXT("locale")),
		        *ReadLogField(*Reply.Body, TEXT("country"))
		    );
		    return MakeValue(MoveTemp(Agreement));
	    }
	);
	Impl->Send(TEXT("GET"), AgreementPath(AgreementId), FString(), What, true, false, MoveTemp(OnReply));
}

void FArtifactService::CheckAgreement(const FString& AgreementId, FOnArtifactAgreementCheck OnDone)
{
	using namespace UE::ArtifactDownloadManager::ServicePrivate;

	FOnServiceReply OnReply = MakeReplyHandler<FArtifactAgreementCheckResult>(
	    MoveTemp(OnDone),
	    [](const FServiceBody& Reply) -> FArtifactAgreementCheckResult
	    {
		    return MakeValue(ParseAgreementCheck(*Reply.Body));
	    }
	);
	Impl->Send(
	    TEXT("GET"), AgreementPath(AgreementId) + TEXT("/check"), FString(), Describe(TEXT("Agreement check"), AgreementId), true, false, MoveTemp(OnReply)
	);
}

void FArtifactService::AcceptAgreement(const FString& AgreementId, const int32 Version, FOnArtifactAgreementAccept OnDone)
{
	using namespace UE::ArtifactDownloadManager::ServicePrivate;

	FOnServiceReply OnReply = MakeReplyHandler<FArtifactAgreementAcceptResult>(
	    MoveTemp(OnDone),
	    [](const FServiceBody&) -> FArtifactAgreementAcceptResult
	    {
		    return MakeValue();
	    }
	);
	const FString Content = FString::Printf(TEXT("{\"version\":%d}"), Version);
	Impl->Send(
	    TEXT("POST"), AgreementPath(AgreementId) + TEXT("/accept"), Content, Describe(TEXT("Agreement accept"), AgreementId), false, false, MoveTemp(OnReply)
	);
}

bool FArtifactService::HasToken() const
{
	return !Impl->GetToken().IsEmpty();
}
