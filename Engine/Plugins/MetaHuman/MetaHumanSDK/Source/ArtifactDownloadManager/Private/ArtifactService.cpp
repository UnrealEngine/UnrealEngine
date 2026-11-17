// Copyright Epic Games, Inc. All Rights Reserved.

#include "ArtifactService.h"

#include <atomic>

#include "Algo/AllOf.h"
#include "Algo/StableSort.h"
#include "CoreGlobals.h"
#include "Containers/Set.h"
#include "Containers/StringConv.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "HAL/CriticalSection.h"
#include "HttpRetrySystem.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Interfaces/OnlineIdentityInterface.h"
#include "Misc/ScopeLock.h"
#include "Modules/ModuleManager.h"
#include "OnlineSubsystem.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#include "ArtifactDownloadManagerLimits.h"
#include "ArtifactDownloadManagerLog.h"
#include "ArtifactRequestChecks.h"
#include "ArtifactSemver.h"

namespace UE::ArtifactDownloadManager
{
FString CleanServiceText(const FStringView Text)
{
	FString Clean;
	Clean.Reserve(FMath::Min(Text.Len(), MaxServiceTextLength));
	for (const TCHAR Char : Text)
	{
		if (Clean.Len() >= MaxServiceTextLength)
		{
			break;
		}
		const bool bBreaksLine = Char == TCHAR(0x85) || Char == TCHAR(0x2028) || Char == TCHAR(0x2029);
		Clean.AppendChar((FChar::IsControl(Char) || bBreaksLine) ? TEXT(' ') : Char);
	}

	// Do not end on half a surrogate pair.
	if (!Clean.IsEmpty() && StringConv::IsHighSurrogate(Clean[Clean.Len() - 1]))
	{
		Clean.LeftChopInline(1);
	}
	return Clean;
}

bool IsUsableLink(const FStringView Url)
{
	if (Url.IsEmpty() || Url.Len() > MaxLinkLength)
	{
		return false;
	}

	const FString DomainAndPort = FGenericPlatformHttp::GetUrlDomainAndPort(Url);
	if (DomainAndPort.IsEmpty() || DomainAndPort.Contains(TEXT("@")) || FGenericPlatformHttp::GetUrlDomain(Url).IsEmpty())
	{
		return false;
	}

	const TOptional<bool> bSecure = FGenericPlatformHttp::IsSecureProtocol(Url);
	if (bSecure.IsSet() && bSecure.GetValue())
	{
		return Url.StartsWith(TEXT("https://"), ESearchCase::IgnoreCase);
	}

#if !UE_BUILD_SHIPPING
	// The mock server in tests.
	if (Url.StartsWith(TEXT("http://"), ESearchCase::IgnoreCase))
	{
		const FString Domain = FGenericPlatformHttp::GetUrlDomain(Url);
		return Domain == TEXT("127.0.0.1") || Domain.Equals(TEXT("localhost"), ESearchCase::IgnoreCase);
	}
#endif

	return false;
}
} // namespace UE::ArtifactDownloadManager

namespace UE::ArtifactDownloadManager::ServicePrivate
{
const TCHAR* const ContentPath = TEXT("/api/ue/content/");
const TCHAR* const CorrelationIdHeader = TEXT("x-epic-correlation-id");

/** Statuses the retry manager tries again. */
FHttpRetrySystem::FRetryResponseCodes GetRetryStatusCodes(const bool bRetryNotFound)
{
	FHttpRetrySystem::FRetryResponseCodes Codes{ 429, 500, 502, 503, 504 };
	if (bRetryNotFound)
	{
		Codes.Add(404);
	}
	return Codes;
}

/** Accept is a POST: a retried accept is harmless. */
const FHttpRetrySystem::FRetryVerbs& GetRetryVerbs()
{
	static const FHttpRetrySystem::FRetryVerbs Verbs{ FName(TEXT("GET")), FName(TEXT("POST")) };
	return Verbs;
}

/** Error codes the service is known to send. Any other is unknown. */
const TSet<FString>& GetKnownCodes()
{
	static const TSet<FString> Codes{
		TEXT("agreement_required"), TEXT("auth_required"),      TEXT("token_invalid"), TEXT("country_restricted"), TEXT("age_restricted"),
		TEXT("forbidden"),          TEXT("plugin_not_allowed"), TEXT("disabled"),      TEXT("item_not_found"),     TEXT("version_not_found"),
		TEXT("withdrawn"),          TEXT("unknown_plugin"),     TEXT("bad_request"),   TEXT("rate_limited"),       TEXT("service_unavailable"),
	};
	return Codes;
}

/** A finished call. Body is set on a 2xx with a JSON object, Error when bOk is false. */
struct FServiceReply
{
	int32 HttpStatus = 0;
	bool bOk = false;
	TSharedPtr<FJsonObject> Body;
	FArtifactServiceError Error;

	/** Cleaned x-epic-correlation-id, for a bad-reply error. */
	FString ServiceRequestId;
};

using FOnServiceReply = TFunction<void(FServiceReply&&)>;

/** Null when the online subsystem is not loaded. */
IOnlineIdentityPtr GetOnlineIdentity()
{
	if (!FModuleManager::Get().IsModuleLoaded(TEXT("OnlineSubsystem")))
	{
		return nullptr;
	}

	const IOnlineSubsystem* OnlineSubsystem = IOnlineSubsystem::Get();
	return OnlineSubsystem ? OnlineSubsystem->GetIdentityInterface() : nullptr;
}

FString TokenFromOnlineSubsystem()
{
	const IOnlineIdentityPtr Identity = GetOnlineIdentity();
	return Identity.IsValid() ? Identity->GetAuthToken(0) : FString();
}

TSharedPtr<FJsonObject> ParseJsonObject(const FString& Text)
{
	TSharedPtr<FJsonObject> Object;
	const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Object))
	{
		Object.Reset();
	}
	return Object;
}

FString ToCompactJson(const TSharedPtr<FJsonValue>& Value)
{
	FString Text;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
	    TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
	FJsonSerializer::Serialize(Value, FString(), Writer);
	return Text;
}

/** The field as a string, or empty when missing or not a string. */
FString ReadOptionalString(const FJsonObject& Object, const TCHAR* Field)
{
	const TSharedPtr<FJsonValue> Value = Object.TryGetField(Field);
	return (Value.IsValid() && Value->Type == EJson::String) ? Value->AsString() : FString();
}

/** False when the field is missing or not a JSON string. Numbers and booleans do not count. */
bool ReadString(const FJsonObject& Object, const TCHAR* Field, FString& OutValue, FString& OutProblem)
{
	const TSharedPtr<FJsonValue> Value = Object.TryGetField(Field);
	if (!Value.IsValid() || Value->Type != EJson::String)
	{
		OutProblem = FString::Printf(TEXT("'%s' is missing or not a string"), Field);
		return false;
	}
	OutValue = Value->AsString();
	return true;
}

/** False unless the field is a finite JSON number with no fraction, between Min and Max. */
bool ReadWholeNumber(const FJsonObject& Object, const TCHAR* Field, const double Min, const double Max, double& OutValue, FString& OutProblem)
{
	const TSharedPtr<FJsonValue> Value = Object.TryGetField(Field);
	if (!Value.IsValid() || Value->Type != EJson::Number)
	{
		OutProblem = FString::Printf(TEXT("'%s' is missing or not a number"), Field);
		return false;
	}

	const double Number = Value->AsNumber();
	if (!FMath::IsFinite(Number) || Number != FMath::FloorToDouble(Number))
	{
		OutProblem = FString::Printf(TEXT("'%s' is not a whole number"), Field);
		return false;
	}
	if (Number < Min || Number > Max)
	{
		OutProblem = FString::Printf(TEXT("'%s' is out of range"), Field);
		return false;
	}

	OutValue = Number;
	return true;
}

/** A file size: 1 byte to MaxArtifactSizeBytes. */
bool ReadSize(const FJsonObject& Object, const TCHAR* Field, int64& OutValue, FString& OutProblem)
{
	double Number = 0.0;
	if (!ReadWholeNumber(Object, Field, 1.0, static_cast<double>(MaxArtifactSizeBytes), Number, OutProblem))
	{
		return false;
	}
	OutValue = static_cast<int64>(Number);
	return true;
}

/** Agreement versions are whole numbers from 1. */
bool ReadAgreementVersion(const FJsonObject& Object, const TCHAR* Field, int32& OutValue, FString& OutProblem)
{
	double Number = 0.0;
	if (!ReadWholeNumber(Object, Field, 1.0, static_cast<double>(MAX_int32), Number, OutProblem))
	{
		return false;
	}
	OutValue = static_cast<int32>(Number);
	return true;
}

/** A full semver version. */
bool ReadVersion(const FJsonObject& Object, const TCHAR* Field, FString& OutValue, FString& OutProblem)
{
	FSemver Version;
	if (!ReadString(Object, Field, OutValue, OutProblem))
	{
		return false;
	}
	if (!FSemver::Parse(OutValue, Version))
	{
		OutProblem = FString::Printf(TEXT("'%s' is not a full semver version"), Field);
		return false;
	}
	return true;
}

/** 64 hex characters, kept lowercase. */
bool ReadSha256(const FJsonObject& Object, const TCHAR* Field, FString& OutValue, FString& OutProblem)
{
	if (!ReadString(Object, Field, OutValue, OutProblem))
	{
		return false;
	}
	if (OutValue.Len() != 64
	    || !Algo::AllOf(
	        OutValue,
	        [](const TCHAR Char)
	        {
		        return FChar::IsHexDigit(Char);
	        }
	    ))
	{
		OutProblem = FString::Printf(TEXT("'%s' is not 64 hex characters"), Field);
		return false;
	}
	OutValue.ToLowerInline();
	return true;
}

bool ParseItemInfo(const FJsonObject& Body, const FString& ItemId, FArtifactItemInfo& OutInfo, FString& OutProblem)
{
	OutInfo.Id = ItemId;

	// Missing or null means nothing is labelled latest.
	const TSharedPtr<FJsonValue> LatestVersion = Body.TryGetField(TEXT("latestVersion"));
	if (LatestVersion.IsValid() && !LatestVersion->IsNull())
	{
		FSemver Latest;
		if (LatestVersion->Type != EJson::String || !FSemver::Parse(LatestVersion->AsString(), Latest))
		{
			OutProblem = TEXT("'latestVersion' is not a full semver version");
			return false;
		}
		OutInfo.LatestVersion = LatestVersion->AsString();
	}

	// Missing or null means no agreements.
	const TSharedPtr<FJsonValue> AgreementIds = Body.TryGetField(TEXT("agreements"));
	if (AgreementIds.IsValid() && !AgreementIds->IsNull())
	{
		if (AgreementIds->Type != EJson::Array)
		{
			OutProblem = TEXT("'agreements' is not an array");
			return false;
		}
		for (const TSharedPtr<FJsonValue>& IdValue : AgreementIds->AsArray())
		{
			if (!IdValue.IsValid() || IdValue->Type != EJson::String || !IsValidAgreementId(IdValue->AsString()))
			{
				OutProblem = TEXT("'agreements' has an id of a bad shape");
				return false;
			}
			FArtifactAgreement& Agreement = OutInfo.Agreements.AddDefaulted_GetRef();
			Agreement.Id = IdValue->AsString();
		}
	}

	const TArray<TSharedPtr<FJsonValue>>* Files = nullptr;
	if (!Body.TryGetArrayField(TEXT("files"), Files))
	{
		OutProblem = TEXT("'files' is missing or not an array");
		return false;
	}

	for (const TSharedPtr<FJsonValue>& FileValue : *Files)
	{
		const TSharedPtr<FJsonObject>* FileObject = nullptr;
		if (!FileValue.IsValid() || !FileValue->TryGetObject(FileObject) || !FileObject->IsValid())
		{
			OutProblem = TEXT("'files' has an entry that is not an object");
			return false;
		}

		FArtifactFileInfo File;
		if (!ReadVersion(**FileObject, TEXT("version"), File.Version, OutProblem) || !ReadSize(**FileObject, TEXT("size"), File.Size, OutProblem)
		    || !ReadSha256(**FileObject, TEXT("sha256"), File.Sha256, OutProblem))
		{
			OutProblem = TEXT("files: ") + OutProblem;
			return false;
		}
		OutInfo.Files.Add(MoveTemp(File));
	}

	// Newest first. Every version parsed above.
	Algo::StableSort(
	    OutInfo.Files,
	    [](const FArtifactFileInfo& Left, const FArtifactFileInfo& Right)
	    {
		    FSemver LeftVersion;
		    FSemver RightVersion;
		    FSemver::Parse(Left.Version, LeftVersion);
		    FSemver::Parse(Right.Version, RightVersion);
		    return RightVersion < LeftVersion;
	    }
	);

	return true;
}

/** True when the picked version is the one asked for, or inside the range asked for. */
bool IsVersionAskedFor(const FString& Asked, const FString& Picked)
{
	FSemver PickedVersion;
	if (!FSemver::Parse(Picked, PickedVersion))
	{
		return false;
	}

	FSemver AskedVersion;
	if (FSemver::Parse(Asked, AskedVersion))
	{
		return Asked == Picked;
	}

	FSemverRange AskedRange;
	return FSemverRange::Parse(Asked, AskedRange) && AskedRange.IsSatisfiedBy(PickedVersion);
}

bool ParseLink(const FJsonObject& Body, const FString& AskedVersion, FArtifactLink& OutLink, FString& OutProblem)
{
	if (!ReadVersion(Body, TEXT("version"), OutLink.Version, OutProblem) || !ReadSize(Body, TEXT("size"), OutLink.Size, OutProblem)
	    || !ReadSha256(Body, TEXT("sha256"), OutLink.Sha256, OutProblem) || !ReadString(Body, TEXT("url"), OutLink.Url, OutProblem))
	{
		return false;
	}

	if (!IsVersionAskedFor(AskedVersion, OutLink.Version))
	{
		OutProblem = TEXT("'version' is not the one asked for");
		return false;
	}

	if (!IsUsableLink(OutLink.Url))
	{
		// Host only, without any user info.
		FString Host = FGenericPlatformHttp::GetUrlDomainAndPort(OutLink.Url);
		int32 At = INDEX_NONE;
		if (Host.FindLastChar(TEXT('@'), At))
		{
			Host.RightChopInline(At + 1);
		}
		OutProblem = FString::Printf(TEXT("link not usable, host '%s'"), *CleanServiceText(Host));
		OutLink.Url.Reset();
		return false;
	}

	return true;
}

bool ParseAgreement(const FJsonObject& Body, const FString& AgreementId, FArtifactAgreement& OutAgreement, FString& OutProblem)
{
	OutAgreement.Id = AgreementId;
	return ReadAgreementVersion(Body, TEXT("version"), OutAgreement.Version, OutProblem)
	    && ReadString(Body, TEXT("body"), OutAgreement.Text, OutProblem);
}

bool ParseAgreementCheck(const FJsonObject& Body, FArtifactAgreementCheck& OutCheck, FString& OutProblem)
{
	if (!ReadAgreementVersion(Body, TEXT("version"), OutCheck.Version, OutProblem))
	{
		return false;
	}
	// TryGetBoolField also takes strings and numbers.
	const TSharedPtr<FJsonValue> Accepted = Body.TryGetField(TEXT("accepted"));
	if (!Accepted.IsValid() || Accepted->Type != EJson::Boolean)
	{
		OutProblem = TEXT("'accepted' is missing or not a boolean");
		return false;
	}
	OutCheck.bAccepted = Accepted->AsBool();
	return true;
}

/** A reply the client cannot use. Maps to ServiceError. */
[[nodiscard]] FArtifactServiceError MakeBadReplyError(const int32 HttpStatus, const FString& ServiceRequestId, const FString& Problem)
{
	FArtifactServiceError Error;
	Error.HttpStatus = HttpStatus;
	Error.bUnreadable = true;
	Error.ServiceRequestId = ServiceRequestId;
	Error.Detail = FString::Printf(TEXT("Reply could not be read: %s"), *Problem);
	return Error;
}

/** A call the client refused to send. Maps by the code. */
[[nodiscard]] FArtifactServiceError MakeNotSentError(const TCHAR* Code, const TCHAR* Detail)
{
	FArtifactServiceError Error;
	Error.Code = Code;
	Error.Detail = Detail;
	return Error;
}

/** Whole seconds, or 0. The service never sends a date. */
[[nodiscard]] int32 ReadRetryAfterSeconds(const IHttpResponse& Response)
{
	const FString Header = Response.GetHeader(TEXT("Retry-After")).TrimStartAndEnd();
	if (Header.IsEmpty() || Header.Len() > 9
	    || !Algo::AllOf(
	        Header,
	        [](const TCHAR Char)
	        {
		        return FChar::IsDigit(Char);
	        }
	    ))
	{
		return 0;
	}
	return FCString::Atoi(*Header);
}

/** What goes in the log for an error body, besides the Error itself. */
struct FErrorBodyNotes
{
	/** An unknown code, cleaned. Log only. */
	FString UnknownCode;

	/** A 400's detail object, cleaned. Log only. */
	FString DetailObject;
};

FArtifactServiceError ReadError(const int32 HttpStatus, const IHttpResponse& Response, const FString& BodyText, FErrorBodyNotes& OutNotes)
{
	FArtifactServiceError Error;
	Error.HttpStatus = HttpStatus;
	Error.ServiceRequestId = CleanServiceText(Response.GetHeader(CorrelationIdHeader));
	Error.RetryAfterSeconds = ReadRetryAfterSeconds(Response);

	const FString StatusText = FString::Printf(TEXT("HTTP %d"), HttpStatus);

	// Only an error status has a body we read.
	const TSharedPtr<FJsonObject> Body = HttpStatus >= 400 ? ParseJsonObject(BodyText) : nullptr;
	if (!Body.IsValid())
	{
		Error.Detail = StatusText;
		return Error;
	}

	// On a 400 detail is an object, one entry per bad parameter.
	const TSharedPtr<FJsonValue> DetailValue = Body->TryGetField(TEXT("detail"));
	if (DetailValue.IsValid() && DetailValue->Type == EJson::String)
	{
		Error.ServiceMessage = CleanServiceText(DetailValue->AsString());
	}
	else if (DetailValue.IsValid() && !DetailValue->IsNull())
	{
		OutNotes.DetailObject = CleanServiceText(ToCompactJson(DetailValue));
	}

	const FString Code = ReadOptionalString(*Body, TEXT("code"));
	if (GetKnownCodes().Contains(Code))
	{
		Error.Code = Code;
	}
	else if (!Code.IsEmpty())
	{
		OutNotes.UnknownCode = CleanServiceText(Code);
	}

	const FString& DetailText = Error.ServiceMessage.IsEmpty() ? StatusText : Error.ServiceMessage;
	Error.Detail = Error.Code.IsEmpty() ? DetailText : FString::Printf(TEXT("%s: %s"), *Error.Code, *DetailText);

	if (Error.Code != TEXT("agreement_required"))
	{
		return Error;
	}

	// Every entry must be a valid agreement, or the list cannot be trusted.
	const TArray<TSharedPtr<FJsonValue>>* Agreements = nullptr;
	if (!Body->TryGetArrayField(TEXT("agreements"), Agreements))
	{
		return MakeBadReplyError(HttpStatus, Error.ServiceRequestId, TEXT("agreement_required without an agreements list"));
	}
	for (const TSharedPtr<FJsonValue>& AgreementValue : *Agreements)
	{
		const TSharedPtr<FJsonObject>* AgreementObject = nullptr;
		FArtifactAgreement Agreement;
		FString Problem;
		if (!AgreementValue.IsValid() || !AgreementValue->TryGetObject(AgreementObject) || !AgreementObject->IsValid()
		    || !ReadString(**AgreementObject, TEXT("id"), Agreement.Id, Problem)
		    || !ReadAgreementVersion(**AgreementObject, TEXT("version"), Agreement.Version, Problem) || !IsValidAgreement(Agreement))
		{
			return MakeBadReplyError(HttpStatus, Error.ServiceRequestId, TEXT("'agreements' has an entry of a bad shape"));
		}
		Error.Agreements.Add(MoveTemp(Agreement));
	}
	if (Error.Agreements.IsEmpty())
	{
		return MakeBadReplyError(HttpStatus, Error.ServiceRequestId, TEXT("agreement_required with an empty agreements list"));
	}

	return Error;
}

/** Set-up bugs are errors, a missing token is expected, the rest are warnings. */
ELogVerbosity::Type LogLevelFor(const FArtifactServiceError& Error)
{
	if (Error.Code == TEXT("plugin_not_allowed") || Error.Code == TEXT("unknown_plugin") || Error.Code == TEXT("bad_request"))
	{
		return ELogVerbosity::Error;
	}
	if (Error.HttpStatus == 400)
	{
		return ELogVerbosity::Error;
	}
	if (Error.HttpStatus == 0 && Error.Code == TEXT("auth_required"))
	{
		return ELogVerbosity::Log;
	}
	return ELogVerbosity::Warning;
}

void LogError(const FString& What, const FArtifactServiceError& Error, const FErrorBodyNotes& Notes = FErrorBodyNotes())
{
	FString Line;
	if (Error.HttpStatus == 0 && Error.Code.IsEmpty() && !Error.bUnreadable)
	{
		Line = FString::Printf(TEXT("%s failed: no reply (%s)."), *What, LexToString(Error.Reason));
	}
	else if (Error.HttpStatus == 0 && !Error.bUnreadable)
	{
		Line = FString::Printf(TEXT("%s not sent: %s."), *What, *Error.Detail);
	}
	else
	{
		Line = FString::Printf(TEXT("%s failed: HTTP %d"), *What, Error.HttpStatus);
		if (!Error.Code.IsEmpty())
		{
			Line += FString::Printf(TEXT(", code '%s'"), *Error.Code);
		}
		if (!Notes.UnknownCode.IsEmpty())
		{
			Line += FString::Printf(TEXT(", unknown code '%s'"), *Notes.UnknownCode);
		}
		Line += FString::Printf(TEXT(", detail '%s'"), *Error.Detail);
		if (!Notes.DetailObject.IsEmpty())
		{
			Line += FString::Printf(TEXT(", parameters %s"), *Notes.DetailObject);
		}
		if (Error.RetryAfterSeconds > 0)
		{
			Line += FString::Printf(TEXT(", Retry-After %d s"), Error.RetryAfterSeconds);
		}
		Line += FString::Printf(TEXT(", correlation id '%s'."), *Error.ServiceRequestId);
	}

	switch (LogLevelFor(Error))
	{
	case ELogVerbosity::Error:
		UE_LOGF(LogArtifactDownloadManager, Error, "%ls", *Line);
		break;
	case ELogVerbosity::Log:
		UE_LOGF(LogArtifactDownloadManager, Log, "%ls", *Line);
		break;
	default:
		UE_LOGF(LogArtifactDownloadManager, Warning, "%ls", *Line);
		break;
	}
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
} // namespace UE::ArtifactDownloadManager::ServicePrivate

EArtifactOutcome ArtifactOutcomeFromServiceError(const FArtifactServiceError& Error)
{
	if (Error.bUnreadable)
	{
		return EArtifactOutcome::ServiceError;
	}

	// A known code wins over the status. ReadError keeps no other.
	if (Error.Code == TEXT("agreement_required"))
	{
		return EArtifactOutcome::LicenseRequired;
	}
	if (Error.Code == TEXT("auth_required") || Error.Code == TEXT("token_invalid"))
	{
		return EArtifactOutcome::NotSignedIn;
	}
	if (Error.Code == TEXT("country_restricted") || Error.Code == TEXT("age_restricted") || Error.Code == TEXT("forbidden")
	    || Error.Code == TEXT("plugin_not_allowed"))
	{
		return EArtifactOutcome::Refused;
	}
	if (Error.Code == TEXT("disabled") || Error.Code == TEXT("item_not_found") || Error.Code == TEXT("version_not_found")
	    || Error.Code == TEXT("withdrawn"))
	{
		return EArtifactOutcome::NotFound;
	}
	if (Error.Code == TEXT("unknown_plugin") || Error.Code == TEXT("bad_request"))
	{
		return EArtifactOutcome::InternalError;
	}
	if (Error.Code == TEXT("rate_limited") || Error.Code == TEXT("service_unavailable"))
	{
		return EArtifactOutcome::ServiceError;
	}

	if (Error.HttpStatus <= 0)
	{
		return EArtifactOutcome::Offline;
	}

	switch (Error.HttpStatus)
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

/** Shared with the in-flight callbacks, so a late reply finds out the service is gone. */
struct FArtifactService::FImpl : public TSharedFromThis<FArtifactService::FImpl, ESPMode::ThreadSafe>
{
	using FServiceReply = UE::ArtifactDownloadManager::ServicePrivate::FServiceReply;
	using FOnServiceReply = UE::ArtifactDownloadManager::ServicePrivate::FOnServiceReply;

	FImpl(const FString& InBaseUrl, FArtifactTokenGetter&& InTokenGetter)
	    : BaseUrl(InBaseUrl)
	    , TokenGetter(MoveTemp(InTokenGetter))
	{
		while (BaseUrl.EndsWith(TEXT("/")))
		{
			BaseUrl.LeftChopInline(1);
		}

		// Each call sets its own limits. These only fill the manager's defaults.
		const UArtifactDownloadManagerLimits* Limits = GetDefault<UArtifactDownloadManagerLimits>();
		RetryManager = MakeShared<FHttpRetrySystem::FManager>(
		    FHttpRetrySystem::FRetryLimitCountSetting(static_cast<uint32>(Limits->GetServiceCallRetries())),
		    FHttpRetrySystem::FRetryTimeoutRelativeSecondsSetting(static_cast<double>(Limits->GetServiceCallTimeoutSeconds()))
		);
	}

	FString GetToken() const
	{
		using namespace UE::ArtifactDownloadManager::ServicePrivate;
		return TokenGetter ? TokenGetter() : TokenFromOnlineSubsystem();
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

	/** What one request found out. Shared by its hooks. */
	struct FRequestState
	{
		/** The user signed out. The call ends as NotSignedIn. */
		bool bSignedOut = false;

		/** The reply passed MaxServiceReplyBytes. Set on the HTTP thread. */
		std::atomic<bool> bTooLarge = false;

		/** Body of the current attempt. Filled on the HTTP thread. */
		FCriticalSection BodyLock;
		TArray<uint8> Body;

		FString TakeBodyText()
		{
			FScopeLock Lock(&BodyLock);
			const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Body.GetData()), Body.Num());
			FString Text = FString::ConstructFromPtrSize(Converted.Get(), Converted.Length());
			Body.Empty();
			return Text;
		}
	};

	/** Sends one signed-in request. OnReply runs once on the game thread, not after destruction. */
	void Send(const TCHAR* Verb, const FString& Path, const FString& Content, const FString& What, const bool bNeedsBody, const bool bRetryNotFound, FOnServiceReply OnReply)
	{
		using namespace UE::ArtifactDownloadManager;
		using namespace UE::ArtifactDownloadManager::ServicePrivate;

		// Read at each call, a test may change them.
		const UArtifactDownloadManagerLimits* Limits = GetDefault<UArtifactDownloadManagerLimits>();
		const uint32 Retries = static_cast<uint32>(Limits->GetServiceCallRetries());
		const double TimeoutSeconds = Limits->GetServiceCallTimeoutSeconds();

		const TSharedRef<FHttpRetrySystem::FRequest, ESPMode::ThreadSafe> Request = RetryManager->CreateRequest(
		    FHttpRetrySystem::FRetryLimitCountSetting(Retries),
		    FHttpRetrySystem::FRetryTimeoutRelativeSecondsSetting(TimeoutSeconds),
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

		if (!SetAuthHeader(*Request))
		{
			FailLater(What, MakeNotSentError(TEXT("auth_required"), TEXT("Not signed in")), MoveTemp(OnReply));
			return;
		}
		WatchSignOut();

		const TSharedRef<FRequestState, ESPMode::ThreadSafe> State = MakeShared<FRequestState, ESPMode::ThreadSafe>();
		TWeakPtr<FImpl, ESPMode::ThreadSafe> WeakThis = AsShared();

		// Our own buffer, so the HTTP layer never reserves what Content-Length claims.
		const bool bStreamSet = Request->SetResponseBodyReceiveStreamDelegateV2(
		    FHttpRequestStreamDelegateV2::CreateLambda(
		        [State](void* Data, int64& InOutLength)
		        {
			        FScopeLock Lock(&State->BodyLock);
			        if (InOutLength < 0 || State->Body.Num() + InOutLength > MaxServiceReplyBytes)
			        {
				        // A zero length fails the request.
				        State->bTooLarge = true;
				        InOutLength = 0;
				        return;
			        }
			        State->Body.Append(static_cast<const uint8*>(Data), static_cast<int32>(InOutLength));
		        }
		    )
		);
		if (!bStreamSet)
		{
			FArtifactServiceError Error;
			Error.Reason = EHttpFailureReason::Other;
			Error.Detail = TEXT("Request could not start");
			FailLater(What, MoveTemp(Error), MoveTemp(OnReply));
			return;
		}

		// Fires before the wait. A sign-out during the wait is caught by HandleSignOut.
		Request->OnRequestWillRetry().BindLambda(
		    [WeakThis, What, State](FHttpRequestPtr RetryingRequest, FHttpResponsePtr Response, float SecondsToRetry)
		    {
			    const TSharedPtr<FImpl, ESPMode::ThreadSafe> This = WeakThis.Pin();
			    if (!This.IsValid() || This->bShutDown || !RetryingRequest.IsValid() || !IsInGameThread())
			    {
				    return;
			    }

			    // Cancelling here skips the retry.
			    if (State->bTooLarge)
			    {
				    RetryingRequest->CancelRequest();
				    return;
			    }
			    if (!This->SetAuthHeader(*RetryingRequest))
			    {
				    // The old token must not go out again.
				    State->bSignedOut = true;
				    UE_LOGF(LogArtifactDownloadManager, Log, "%ls: signed out, not retried.", *What);
				    RetryingRequest->CancelRequest();
				    return;
			    }

			    // The next attempt starts with an empty body.
			    State->TakeBodyText();

			    const int32 Status = Response.IsValid() ? Response->GetResponseCode() : 0;
			    const FString CorrelationId = Response.IsValid() ? CleanServiceText(Response->GetHeader(CorrelationIdHeader)) : FString();
			    UE_LOGF(
			        LogArtifactDownloadManager, Log, "%ls: HTTP %d, retrying in %.1f s, correlation id '%ls'.", *What, Status, SecondsToRetry, *CorrelationId
			    );
		    }
		);

		// Copied, not moved: the start-failure path below still needs it.
		Request->OnProcessRequestComplete().BindLambda(
		    [WeakThis, What, bNeedsBody, State, OnReply](FHttpRequestPtr DoneRequest, FHttpResponsePtr Response, bool bConnected)
		    {
			    const TSharedPtr<FImpl, ESPMode::ThreadSafe> This = WeakThis.Pin();
			    if (!This.IsValid() || This->bShutDown)
			    {
				    return;
			    }

			    This->RemoveInFlight(DoneRequest);

			    FServiceReply Reply;
			    Reply.HttpStatus = (bConnected && Response.IsValid()) ? Response->GetResponseCode() : 0;
			    Reply.ServiceRequestId = Response.IsValid() ? CleanServiceText(Response->GetHeader(CorrelationIdHeader)) : FString();
			    const bool bTooLarge = State->bTooLarge;
			    const FString BodyText = State->TakeBodyText();

			    if (State->bSignedOut)
			    {
				    Reply.HttpStatus = 0;
				    Reply.Error = MakeNotSentError(TEXT("auth_required"), TEXT("Not signed in"));
				    LogError(What, Reply.Error);
			    }
			    else if (bTooLarge)
			    {
				    Reply.Error = MakeBadReplyError(Reply.HttpStatus, Reply.ServiceRequestId, TEXT("over the size limit"));
				    LogError(What, Reply.Error);
			    }
			    else if (Reply.HttpStatus <= 0)
			    {
				    Reply.HttpStatus = 0;
				    Reply.Error.Reason = DoneRequest.IsValid() ? DoneRequest->GetFailureReason() : EHttpFailureReason::Other;
				    LogError(What, Reply.Error);
			    }
			    else if (EHttpResponseCodes::IsOk(Reply.HttpStatus))
			    {
				    Reply.Body = bNeedsBody ? ParseJsonObject(BodyText) : nullptr;
				    Reply.bOk = !bNeedsBody || Reply.Body.IsValid();
				    if (!Reply.bOk)
				    {
					    Reply.Error = MakeBadReplyError(Reply.HttpStatus, Reply.ServiceRequestId, TEXT("not a JSON object"));
					    LogError(What, Reply.Error);
				    }
				    else
				    {
					    UE_LOGF(LogArtifactDownloadManager, Verbose, "%ls: HTTP %d, correlation id '%ls'.", *What, Reply.HttpStatus, *Reply.ServiceRequestId);
				    }
			    }
			    else
			    {
				    FErrorBodyNotes Notes;
				    Reply.Error = ReadError(Reply.HttpStatus, *Response, BodyText, Notes);
				    LogError(What, Reply.Error, Notes);
			    }

			    OnReply(MoveTemp(Reply));
		    }
		);

		InFlight.Add({ Request, State, What });
		UE_LOGF(LogArtifactDownloadManager, Verbose, "%ls: %ls sent.", *What, Verb);

		if (!Request->ProcessRequest())
		{
			// Only when the retry manager is gone. The HTTP module fires no completion then.
			RemoveInFlight(Request);
			Request->OnProcessRequestComplete().Unbind();
			Request->OnRequestWillRetry().Unbind();

			FServiceReply Reply;
			Reply.Error.Reason = EHttpFailureReason::Other;
			Reply.Error.Detail = TEXT("Request could not start");
			LogError(What, Reply.Error);
			OnReply(MoveTemp(Reply));
		}
	}

	/** Reports an error on the next tick. No request is sent. */
	void FailLater(const FString& What, FArtifactServiceError&& Error, FOnServiceReply OnReply)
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
				    FServiceReply Reply;
				    Reply.Error = MoveTemp(Error);
				    OnReply(MoveTemp(Reply));
			    }
			    return false;
		    }
		);
	}

	/** Subscribes once to the online subsystem's sign-out. Not with a token getter. */
	void WatchSignOut()
	{
		using namespace UE::ArtifactDownloadManager::ServicePrivate;

		if (TokenGetter || LoginStatusHandle.IsValid())
		{
			return;
		}
		const IOnlineIdentityPtr Identity = GetOnlineIdentity();
		if (!Identity.IsValid())
		{
			return;
		}
		WatchedIdentity = Identity;
		LoginStatusHandle = Identity->AddOnLoginStatusChangedDelegate_Handle(0, FOnLoginStatusChangedDelegate::CreateSP(this, &FImpl::OnLoginStatusChanged));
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

		// A copy: a cancel can finish a call and change the list.
		const TArray<FInFlight> Calls = InFlight;
		for (const FInFlight& Call : Calls)
		{
			Call.State->bSignedOut = true;
			UE_LOGF(LogArtifactDownloadManager, Log, "%ls: signed out, cancelled.", *Call.What);
			Call.Request->CancelRequest();
		}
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

	/** A request still running, with what it found out. */
	struct FInFlight
	{
		FHttpRequestPtr Request;
		TSharedRef<FRequestState, ESPMode::ThreadSafe> State;
		FString What;
	};

	FString BaseUrl;
	FArtifactTokenGetter TokenGetter;
	TSharedPtr<FHttpRetrySystem::FManager> RetryManager;
	TArray<FInFlight> InFlight;
	TWeakPtr<IOnlineIdentity, ESPMode::ThreadSafe> WatchedIdentity;
	FDelegateHandle LoginStatusHandle;
	bool bShutDown = false;
};

namespace UE::ArtifactDownloadManager::ServicePrivate
{
/** Turns a reply into a result: the error as it is, or the body through Parse. */
template<typename ResultType, typename DelegateType, typename ParseType>
[[nodiscard]] FOnServiceReply MakeReplyHandler(const FString& What, DelegateType OnDone, ParseType Parse)
{
	return [What, OnDone = MoveTemp(OnDone), Parse = MoveTemp(Parse)](FServiceReply&& Reply)
	{
		if (!Reply.bOk)
		{
			const ResultType Result = MakeError(MoveTemp(Reply.Error));
			OnDone.ExecuteIfBound(Result);
			return;
		}

		FString Problem;
		ResultType Result = Parse(Reply, Problem);
		if (!Problem.IsEmpty())
		{
			FArtifactServiceError Error = MakeBadReplyError(Reply.HttpStatus, Reply.ServiceRequestId, Problem);
			LogError(What, Error);
			Result = MakeError(MoveTemp(Error));
		}
		OnDone.ExecuteIfBound(Result);
	};
}
} // namespace UE::ArtifactDownloadManager::ServicePrivate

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

	const FString What = Describe(TEXT("Item info"), ItemId);
	FOnServiceReply OnReply = MakeReplyHandler<FArtifactItemInfoResult>(
	    What,
	    MoveTemp(OnDone),
	    [ItemId](const FServiceReply& Reply, FString& OutProblem) -> FArtifactItemInfoResult
	    {
		    FArtifactItemInfo Info;
		    if (!ParseItemInfo(*Reply.Body, ItemId, Info, OutProblem))
		    {
			    return MakeError(FArtifactServiceError());
		    }
		    return MakeValue(MoveTemp(Info));
	    }
	);

	if (ItemId.IsEmpty())
	{
		Impl->FailLater(What, MakeNotSentError(TEXT("bad_request"), TEXT("Item id is empty")), MoveTemp(OnReply));
		return;
	}

	Impl->Send(TEXT("GET"), ItemPath(ItemId), FString(), What, true, false, MoveTemp(OnReply));
}

void FArtifactService::GetDownloadInfo(
    const FString& ItemId,
    const FString& Version,
    const FString& PluginName,
    const TArray<FArtifactAgreement>& AcceptedAgreements,
    const bool bPartOnDisk,
    FOnArtifactLink OnDone
)
{
	using namespace UE::ArtifactDownloadManager;
	using namespace UE::ArtifactDownloadManager::ServicePrivate;

	// The trimmed text is what goes to the service.
	const FString AskedVersion(TrimVersionSpaces(Version));
	const FString What = Describe(TEXT("Download info"), ItemId);

	FOnServiceReply OnReply = MakeReplyHandler<FArtifactLinkResult>(
	    What,
	    MoveTemp(OnDone),
	    [AskedVersion, What](const FServiceReply& Reply, FString& OutProblem) -> FArtifactLinkResult
	    {
		    FArtifactLink Link;
		    if (!ParseLink(*Reply.Body, AskedVersion, Link, OutProblem))
		    {
			    return MakeError(FArtifactServiceError());
		    }

		    // expiresAt is for the log only.
		    UE_LOGF(
		        LogArtifactDownloadManager,
		        Log,
		        "%ls: version '%ls', %lld bytes, link host '%ls', expires '%ls'.",
		        *What,
		        *Link.Version,
		        Link.Size,
		        *CleanServiceText(FGenericPlatformHttp::GetUrlDomain(Link.Url)),
		        *CleanServiceText(ReadOptionalString(*Reply.Body, TEXT("expiresAt")))
		    );
		    return MakeValue(MoveTemp(Link));
	    }
	);

	if (ItemId.IsEmpty() || PluginName.IsEmpty() || !IsValidVersionOrRange(Version))
	{
		Impl->FailLater(What, MakeNotSentError(TEXT("bad_request"), TEXT("Item id, plugin name or version is not valid")), MoveTemp(OnReply));
		return;
	}

	// acceptEulas is for anonymous callers, after 44.10. AcceptedAgreements is not sent.
	const FString Path = ItemPath(ItemId) + TEXT("/download-info?plugin=") + FGenericPlatformHttp::UrlEncode(PluginName) + TEXT("&version=")
	                   + FGenericPlatformHttp::UrlEncode(AskedVersion) + TEXT("&mode=direct");

	Impl->Send(TEXT("GET"), Path, FString(), What, true, bPartOnDisk, MoveTemp(OnReply));
}

void FArtifactService::FetchAgreement(const FString& AgreementId, FOnArtifactAgreement OnDone)
{
	using namespace UE::ArtifactDownloadManager;
	using namespace UE::ArtifactDownloadManager::ServicePrivate;

	const FString What = Describe(TEXT("Agreement"), AgreementId);
	FOnServiceReply OnReply = MakeReplyHandler<FArtifactAgreementResult>(
	    What,
	    MoveTemp(OnDone),
	    [AgreementId, What](const FServiceReply& Reply, FString& OutProblem) -> FArtifactAgreementResult
	    {
		    FArtifactAgreement Agreement;
		    if (!ParseAgreement(*Reply.Body, AgreementId, Agreement, OutProblem))
		    {
			    return MakeError(FArtifactServiceError());
		    }

		    UE_LOGF(
		        LogArtifactDownloadManager,
		        Log,
		        "%ls: version %d, locale '%ls', country '%ls'.",
		        *What,
		        Agreement.Version,
		        *CleanServiceText(ReadOptionalString(*Reply.Body, TEXT("locale"))),
		        *CleanServiceText(ReadOptionalString(*Reply.Body, TEXT("country")))
		    );
		    return MakeValue(MoveTemp(Agreement));
	    }
	);

	if (!IsValidAgreementId(AgreementId))
	{
		Impl->FailLater(What, MakeNotSentError(TEXT("bad_request"), TEXT("Agreement id is not valid")), MoveTemp(OnReply));
		return;
	}

	Impl->Send(TEXT("GET"), AgreementPath(AgreementId), FString(), What, true, false, MoveTemp(OnReply));
}

void FArtifactService::CheckAgreement(const FString& AgreementId, FOnArtifactAgreementCheck OnDone)
{
	using namespace UE::ArtifactDownloadManager;
	using namespace UE::ArtifactDownloadManager::ServicePrivate;

	const FString What = Describe(TEXT("Agreement check"), AgreementId);
	FOnServiceReply OnReply = MakeReplyHandler<FArtifactAgreementCheckResult>(
	    What,
	    MoveTemp(OnDone),
	    [](const FServiceReply& Reply, FString& OutProblem) -> FArtifactAgreementCheckResult
	    {
		    FArtifactAgreementCheck Check;
		    if (!ParseAgreementCheck(*Reply.Body, Check, OutProblem))
		    {
			    return MakeError(FArtifactServiceError());
		    }
		    return MakeValue(Check);
	    }
	);

	if (!IsValidAgreementId(AgreementId))
	{
		Impl->FailLater(What, MakeNotSentError(TEXT("bad_request"), TEXT("Agreement id is not valid")), MoveTemp(OnReply));
		return;
	}

	Impl->Send(TEXT("GET"), AgreementPath(AgreementId) + TEXT("/check"), FString(), What, true, false, MoveTemp(OnReply));
}

void FArtifactService::AcceptAgreement(const FString& AgreementId, const int32 Version, FOnArtifactAgreementAccept OnDone)
{
	using namespace UE::ArtifactDownloadManager;
	using namespace UE::ArtifactDownloadManager::ServicePrivate;

	const FString What = Describe(TEXT("Agreement accept"), AgreementId);
	FOnServiceReply OnReply = MakeReplyHandler<FArtifactAgreementAcceptResult>(
	    What,
	    MoveTemp(OnDone),
	    [](const FServiceReply&, FString&) -> FArtifactAgreementAcceptResult
	    {
		    return MakeValue();
	    }
	);

	FArtifactAgreement Agreement;
	Agreement.Id = AgreementId;
	Agreement.Version = Version;
	if (!IsValidAgreement(Agreement))
	{
		Impl->FailLater(What, MakeNotSentError(TEXT("bad_request"), TEXT("Agreement id or version is not valid")), MoveTemp(OnReply));
		return;
	}

	const FString Content = FString::Printf(TEXT("{\"version\":%d}"), Version);
	Impl->Send(TEXT("POST"), AgreementPath(AgreementId) + TEXT("/accept"), Content, What, false, false, MoveTemp(OnReply));
}

bool FArtifactService::HasToken() const
{
	return !Impl->GetToken().IsEmpty();
}
