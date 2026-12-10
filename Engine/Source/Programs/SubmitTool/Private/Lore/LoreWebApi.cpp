// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Lore/LoreWebApi.h"

#include "LoreCoreAPI.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Logging/SubmitToolLog.h"
#include "Lore/LoreRuntime.h"
#include "Lore/SubmitToolLore.h"
#include "Misc/DateTime.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Tasks/Task.h"

struct FLoreWebApiHttpTransport::FInFlight
{
	FHttpRequestPtr Request;
	FOnLoreWebApiResponse OnComplete;
};

FLoreWebApiHttpTransport::~FLoreWebApiHttpTransport()
{
	CancelAll();
}

void FLoreWebApiHttpTransport::Post(const FString& InUrl, const FString& InBody, const FString& InToken, float InTimeoutSeconds, FOnLoreWebApiResponse InOnComplete)
{
	const FHttpRequestRef Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(InUrl);
	Request->SetVerb(TEXT("POST"));
	Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Request->SetHeader(TEXT("Accept"), TEXT("application/json"));
	Request->SetHeader(TEXT("User-Agent"), TEXT("SubmitTool"));
	Request->SetHeader(TEXT("Authorization"), TEXT("Bearer ") + InToken);
	Request->SetContentAsString(InBody);
	if (InTimeoutSeconds > 0.f)
	{
		Request->SetTimeout(InTimeoutSeconds);
	}

	TSharedRef<FInFlight> Entry = MakeShared<FInFlight>();
	Entry->Request = Request;
	Entry->OnComplete = MoveTemp(InOnComplete);
	InFlight.Add(Entry);

	Request->OnProcessRequestComplete().BindLambda([this, Alive = TWeakPtr<bool>(AliveToken), WeakEntry = TWeakPtr<FInFlight>(Entry)](FHttpRequestPtr, FHttpResponsePtr InResponse, bool bInConnected)
	{
		const TSharedPtr<FInFlight> PinnedEntry = WeakEntry.Pin();
		if (!Alive.IsValid() || !PinnedEntry.IsValid())
		{
			return;
		}
		InFlight.Remove(PinnedEntry.ToSharedRef());

		FLoreWebApiResponse Response;
		Response.bConnected = bInConnected && InResponse.IsValid();
		if (InResponse.IsValid())
		{
			Response.Status = InResponse->GetResponseCode();
			Response.Body = InResponse->GetContentAsString();
		}
		PinnedEntry->OnComplete(Response);
	});

	if (!Request->ProcessRequest())
	{
		Request->OnProcessRequestComplete().Unbind();
		// A request refused before it starts can already have run the delegate above.
		if (InFlight.Remove(Entry) > 0)
		{
			Entry->OnComplete(FLoreWebApiResponse());
		}
	}
}

void FLoreWebApiHttpTransport::CancelAll()
{
	TArray<TSharedRef<FInFlight>> Cancelled = MoveTemp(InFlight);
	InFlight.Reset();
	for (const TSharedRef<FInFlight>& Entry : Cancelled)
	{
		Entry->Request->OnProcessRequestComplete().Unbind();
		Entry->Request->CancelRequest();
	}
}

FLoreWebApiClient::FLoreWebApiClient(TSharedRef<ILoreWebApiTransport> InTransport, const FString& InBaseUrl, float InTimeoutSeconds)
	: Transport(InTransport)
	, BaseUrl(InBaseUrl.TrimStartAndEnd())
	, TimeoutSeconds(InTimeoutSeconds)
{
	if (!BaseUrl.IsEmpty() && !BaseUrl.EndsWith(TEXT("/")))
	{
		BaseUrl += TEXT("/");
	}
}

FLoreWebApiClient::~FLoreWebApiClient()
{
	Transport->CancelAll();
}

FString FLoreWebApiClient::MakeUrl(const TCHAR* InMethod) const
{
	return BaseUrl + InMethod;
}

void FLoreWebApiClient::Call(const TCHAR* InMethod, const TSharedRef<FJsonObject>& InBody, FOnLoreWebApiResult InOnComplete)
{
	UE_LOGF(LogSubmitToolDebug, Log, "Lore: web API %ls", InMethod);
	Transport->Post(MakeUrl(InMethod), ToJson(InBody), Token, TimeoutSeconds, [Alive = TWeakPtr<bool>(AliveToken), OnComplete = MoveTemp(InOnComplete)](const FLoreWebApiResponse& InResponse)
	{
		if (Alive.IsValid())
		{
			OnComplete(ParseResponse(InResponse));
		}
	});
}

void FLoreWebApiClient::CancelAll()
{
	Transport->CancelAll();
}

FLoreWebApiResult FLoreWebApiClient::ParseResponse(const FLoreWebApiResponse& InResponse)
{
	FLoreWebApiResult Result;
	Result.bConnected = InResponse.bConnected;
	Result.Status = InResponse.Status;
	Result.RawBody = InResponse.Body;

	TSharedPtr<FJsonObject> Json;
	if (!InResponse.Body.IsEmpty() && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(InResponse.Body), Json) && Json.IsValid())
	{
		Result.Json = Json;
		if (Result.Status != 200)
		{
			ParseError(Json, Result.Error);
		}
	}
	return Result;
}

bool FLoreWebApiClient::ParseError(const TSharedPtr<FJsonObject>& InJson, FLoreWebApiError& OutError)
{
	OutError = FLoreWebApiError();
	if (!InJson.IsValid() || !InJson->TryGetStringField(TEXT("code"), OutError.Code))
	{
		return false;
	}
	InJson->TryGetStringField(TEXT("message"), OutError.Message);

	const TArray<TSharedPtr<FJsonValue>>* Details = nullptr;
	if (InJson->TryGetArrayField(TEXT("details"), Details))
	{
		bool bErrorInfoRead = false;
		for (const TSharedPtr<FJsonValue>& Detail : *Details)
		{
			const TSharedPtr<FJsonObject>* DetailObject = nullptr;
			const TSharedPtr<FJsonObject>* Debug = nullptr;
			if (!Detail.IsValid() || !Detail->TryGetObject(DetailObject) || !(*DetailObject)->TryGetObjectField(TEXT("debug"), Debug))
			{
				continue;
			}
			FString RetryDelay;
			if ((*Debug)->TryGetStringField(TEXT("retryDelay"), RetryDelay))
			{
				OutError.RetryDelaySeconds = ParseDurationSeconds(RetryDelay);
				continue;
			}
			if (bErrorInfoRead)
			{
				continue;
			}
			bErrorInfoRead = true;
			(*Debug)->TryGetStringField(TEXT("reason"), OutError.Reason);
			const TSharedPtr<FJsonObject>* Metadata = nullptr;
			if ((*Debug)->TryGetObjectField(TEXT("metadata"), Metadata))
			{
				for (const auto& Pair : (*Metadata)->Values)
				{
					FString Value;
					if (Pair.Value.IsValid() && Pair.Value->TryGetString(Value))
					{
						OutError.Metadata.Add(FString(*Pair.Key), Value);
					}
				}
			}
		}
	}
	return true;
}

float FLoreWebApiClient::ParseDurationSeconds(const FString& InDuration)
{
	const FString Trimmed = InDuration.TrimStartAndEnd();
	if (!Trimmed.EndsWith(TEXT("s"), ESearchCase::CaseSensitive))
	{
		return 0.f;
	}
	const FString Number = Trimmed.LeftChop(1);
	if (Number.IsEmpty() || !Number.IsNumeric())
	{
		return 0.f;
	}
	return FMath::Max(0.f, FCString::Atof(*Number));
}

FString FLoreWebApiClient::DescribeFailure(const TCHAR* InMethod, const FLoreWebApiResult& InResult) const
{
	if (!InResult.bConnected)
	{
		return FString::Printf(TEXT("%s: no answer from %s (offline, timed out after %.0f s, or cancelled)."), InMethod, *BaseUrl, TimeoutSeconds);
	}
	if (!InResult.Error.Code.IsEmpty())
	{
		FString Hint;
		if (InResult.HasCode(TEXT("unauthenticated")))
		{
			Hint = TEXT(" Run 'lore auth login' and try again.");
		}
		return FString::Printf(TEXT("%s: HTTP %d %s: %s%s"), InMethod, InResult.Status, *InResult.Error.Code, *InResult.Error.Message, *Hint);
	}
	constexpr int32 MaxBody = 500;
	const FString Body = InResult.RawBody.TrimStartAndEnd();
	return FString::Printf(TEXT("%s: HTTP %d, unexpected answer: %s"), InMethod, InResult.Status, *(Body.Len() > MaxBody ? Body.Left(MaxBody) + TEXT("...") : Body));
}

FString FLoreWebApiClient::ToJson(const TSharedRef<FJsonObject>& InBody)
{
	FString Text;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
	FJsonSerializer::Serialize(InBody, Writer);
	return Text;
}

namespace LoreWebApiPrivate
{
	struct FCachedToken
	{
		FString Token;
		FString UserId;
		FString Login;
		FDateTime ExpiresUtc;
	};

	FCriticalSection CacheMutex;
	TMap<FString, FCachedToken> TokenByRoot;
	TMap<FString, FString> BranchIdByName;

	// Refetched this long before expiry, so a request does not leave with a token about to lapse.
	const FTimespan TokenMargin = FTimespan::FromMinutes(5.0);
}

FLoreWebApiAccess FLoreWebApiAccessQuery::Query(const FString& InRootDir, const TArray<FString>& InBranchNames)
{
	using namespace LoreWebApiPrivate;
	FLoreWebApiAccess Access;
	if (!FLoreRuntime::TryBeginOperation())
	{
		Access.Error = TEXT("the Lore SDK is not initialised");
		return Access;
	}
	ON_SCOPE_EXIT { FLoreRuntime::EndOperation(); };

	const FLoreGlobalArgs Globals = FSubmitToolLore::MakeGlobalArgs(InRootDir);
	{
		FScopeLock Lock(&CacheMutex);
		if (const FCachedToken* Cached = TokenByRoot.Find(InRootDir); Cached != nullptr && Cached->ExpiresUtc - TokenMargin > FDateTime::UtcNow())
		{
			Access.Token = Cached->Token;
			Access.UserId = Cached->UserId;
			Access.Login = Cached->Login;
		}
	}

	if (!Access.IsValid())
	{
		uint64 ExpiresMs = 0;
		const auto Handler = [&Access, &ExpiresMs](FLoreEventView Event, uint64)
		{
			if (FLoreAuthIdentityEventDataView Identity = Event.AsAuthIdentity())
			{
				Access.Token = Identity.GetToken().ToString();
				Access.UserId = Identity.GetUserId().ToString();
				ExpiresMs = Identity.GetExpires();
			}
			else if (FLoreAuthUserTokenEventDataView User = Event.AsAuthUserToken())
			{
				Access.Login = User.GetPreferredUsername().ToString();
			}
		};
		FLoreAuthLocalUserInfoArgs Args;
		Args.SetWithAccessToken(true);
		FLoreEventCallbackConfig Callback(Handler, 0, ELoreFoldChannels::Errors | ELoreFoldChannels::Warnings);
		// Reuses the cached access token, or exchanges the login for a new one (network).
		const FLoreResult Result = LoreCore::LoreAuthLocalUserInfo(Globals, Args, Callback);
		if (!Access.IsValid())
		{
			const FString Errors = Result.Errors.IsEmpty() ? FString::Printf(TEXT("status %d"), Result.StatusCode) : FString::Join(Result.Errors, TEXT(" | "));
			Access.Error = FString::Printf(TEXT("no Lore access token for this repository (%s); run 'lore auth login' and try again"), *Errors);
			return Access;
		}

		FScopeLock Lock(&CacheMutex);
		FCachedToken& Cached = TokenByRoot.FindOrAdd(InRootDir);
		Cached.Token = Access.Token;
		Cached.UserId = Access.UserId;
		Cached.Login = Access.Login;
		Cached.ExpiresUtc = ExpiresMs > 0 ? FDateTime::FromUnixTimestamp(static_cast<int64>(ExpiresMs / 1000)) : FDateTime::UtcNow() + TokenMargin * 2;
	}

	for (const FString& Name : InBranchNames)
	{
		if (Name.IsEmpty() || Access.BranchIds.Contains(Name))
		{
			continue;
		}
		{
			FScopeLock Lock(&CacheMutex);
			if (const FString* Id = BranchIdByName.Find(Name))
			{
				Access.BranchIds.Add(Name, *Id);
				continue;
			}
		}

		FString Id;
		const auto Handler = [&Id](FLoreEventView Event, uint64)
		{
			if (FLoreBranchInfoEventDataView Info = Event.AsBranchInfo())
			{
				Id = Info.GetId().IsZero() ? FString() : Info.GetId().ToString().ToLower();
			}
		};
		FLoreBranchInfoArgs Args;
		Args.SetBranch(Name);
		FLoreEventCallbackConfig Callback(Handler, 0, ELoreFoldChannels::Errors | ELoreFoldChannels::Warnings);
		const FLoreResult Result = LoreCore::LoreBranchInfo(Globals, Args, Callback);
		if (Id.IsEmpty())
		{
			const FString Errors = Result.Errors.IsEmpty() ? FString::Printf(TEXT("status %d"), Result.StatusCode) : FString::Join(Result.Errors, TEXT(" | "));
			Access.Error = FString::Printf(TEXT("could not read the id of branch '%s' (%s)"), *Name, *Errors);
			continue;
		}
		Access.BranchIds.Add(Name, Id);
		FScopeLock Lock(&CacheMutex);
		BranchIdByName.Add(Name, Id);
	}
	return Access;
}

void FLoreWebApiAccessQuery::Resolve(const FString& InRootDir, const TArray<FString>& InBranchNames, float InTimeoutSeconds, FOnLoreWebApiAccess InOnComplete)
{
	ResolveWith([RootDir = InRootDir, BranchNames = InBranchNames]
	{
		return Query(RootDir, BranchNames);
	}, InTimeoutSeconds, MoveTemp(InOnComplete));
}

void FLoreWebApiAccessQuery::ResolveWith(TUniqueFunction<FLoreWebApiAccess()> InQuery, float InTimeoutSeconds, FOnLoreWebApiAccess InOnComplete)
{
	UE::Tasks::TTask<FLoreWebApiAccess> Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [RunQuery = MoveTemp(InQuery)]
	{
		return RunQuery();
	});
	const float TimeoutSeconds = InTimeoutSeconds > 0.f ? InTimeoutSeconds : 120.f;
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Task, TimeoutSeconds, ElapsedSeconds = 0.f, OnComplete = MoveTemp(InOnComplete)](float InDeltaTime) mutable
	{
		if (Task.IsCompleted())
		{
			OnComplete(Task.GetResult());
			return false;
		}
		ElapsedSeconds += InDeltaTime;
		if (ElapsedSeconds < TimeoutSeconds)
		{
			return true;
		}
		// The task is not cancelled; its result goes with the last handle.
		FLoreWebApiAccess TimedOut;
		TimedOut.Error = FString::Printf(TEXT("the Lore token and branch id lookup did not answer within %.0f s"), TimeoutSeconds);
		OnComplete(TimedOut);
		return false;
	}));
}

FLoreWebApiAccessResolver FLoreWebApiAccessQuery::MakeResolver(const FString& InRootDir, float InTimeoutSeconds)
{
	return [InRootDir, InTimeoutSeconds](const TArray<FString>& InBranchNames, FOnLoreWebApiAccess InOnComplete)
	{
		Resolve(InRootDir, InBranchNames, InTimeoutSeconds, MoveTemp(InOnComplete));
	};
}
