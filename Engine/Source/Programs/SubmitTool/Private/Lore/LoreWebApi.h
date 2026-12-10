// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class FJsonObject;

// One HTTP answer of the Lore Web API, or a request that never got one.
struct FLoreWebApiResponse
{
	bool bConnected = false;
	int32 Status = 0;
	FString Body;
};

using FOnLoreWebApiResponse = TFunction<void(const FLoreWebApiResponse&)>;

// Sends one POST. Injected so tests can answer with canned responses.
class ILoreWebApiTransport
{
public:
	virtual ~ILoreWebApiTransport() = default;

	// InOnComplete runs on the game thread, at most once; never after CancelAll.
	virtual void Post(const FString& InUrl, const FString& InBody, const FString& InToken, float InTimeoutSeconds, FOnLoreWebApiResponse InOnComplete) = 0;
	virtual void CancelAll() = 0;
};

class FLoreWebApiHttpTransport final : public ILoreWebApiTransport
{
public:
	virtual ~FLoreWebApiHttpTransport() override;

	virtual void Post(const FString& InUrl, const FString& InBody, const FString& InToken, float InTimeoutSeconds, FOnLoreWebApiResponse InOnComplete) override;
	virtual void CancelAll() override;

private:
	struct FInFlight;
	TArray<TSharedRef<FInFlight>> InFlight;
	TSharedRef<bool> AliveToken = MakeShared<bool>(true);
};

// A Connect error body: {"code", "message", "details": [{"type", "debug": {...}}]}. Reason and Metadata
// come from the first ErrorInfo detail ({"reason", "metadata"}), RetryDelaySeconds from a RetryInfo
// detail ({"retryDelay": "<seconds>s"}).
struct FLoreWebApiError
{
	FString Code;
	FString Message;
	FString Reason;
	TMap<FString, FString> Metadata;
	// 0 when the server named no delay.
	float RetryDelaySeconds = 0.f;
};

struct FLoreWebApiResult
{
	bool bConnected = false;
	int32 Status = 0;
	// The answer body when it is a JSON object, also for an error.
	TSharedPtr<FJsonObject> Json;
	FLoreWebApiError Error;
	FString RawBody;

	bool IsSuccess() const { return bConnected && Status == 200 && Json.IsValid(); }
	bool HasCode(const TCHAR* InCode) const { return Error.Code.Equals(InCode); }
};

using FOnLoreWebApiResult = TFunction<void(const FLoreWebApiResult&)>;

// What calls on a workspace need from Lore itself: the repository-scoped access token, who the user
// is, and the ids of the branches named in the request.
struct FLoreWebApiAccess
{
	FString Token;
	FString UserId;
	FString Login;
	TMap<FString, FString> BranchIds;
	FString Error;

	bool IsValid() const { return !Token.IsEmpty(); }
};

using FOnLoreWebApiAccess = TFunction<void(const FLoreWebApiAccess&)>;
using FLoreWebApiAccessResolver = TFunction<void(const TArray<FString>& InBranchNames, FOnLoreWebApiAccess InOnComplete)>;

// Reads the access token and branch ids through LoreCore. Token acquisition is kept here only: the
// Lore auth flow for web callers is expected to change.
class FLoreWebApiAccessQuery
{
public:
	// Runs Query on a task and answers on the game thread from the core ticker; once InTimeoutSeconds
	// (120 when 0) pass first, it answers with an error and drops the late result.
	static void Resolve(const FString& InRootDir, const TArray<FString>& InBranchNames, float InTimeoutSeconds, FOnLoreWebApiAccess InOnComplete);
	// Resolve with InQuery in place of Query.
	static void ResolveWith(TUniqueFunction<FLoreWebApiAccess()> InQuery, float InTimeoutSeconds, FOnLoreWebApiAccess InOnComplete);
	// Blocking. Reuses the token until shortly before it expires and branch ids for the process lifetime.
	static FLoreWebApiAccess Query(const FString& InRootDir, const TArray<FString>& InBranchNames);
	static FLoreWebApiAccessResolver MakeResolver(const FString& InRootDir, float InTimeoutSeconds);
};

// Calls methods of the Lore Web API (Connect protocol, JSON) with one bearer token.
class FLoreWebApiClient
{
public:
	static constexpr const TCHAR* ListChangeRequests = TEXT("lore_web.changerequest.v1.ChangeRequestService/ListChangeRequests");
	static constexpr const TCHAR* CreateChangeRequest = TEXT("lore_web.changerequest.v1.ChangeRequestService/CreateChangeRequest");
	static constexpr const TCHAR* EditChangeRequest = TEXT("lore_web.changerequest.v1.ChangeRequestService/EditChangeRequest");
	static constexpr const TCHAR* SetReviewer = TEXT("lore_web.changerequest.v1.ChangeRequestService/SetReviewer");
	static constexpr const TCHAR* FindUser = TEXT("lore_web.user.v1.UserService/FindUser");
	static constexpr const TCHAR* GetUsers = TEXT("lore_web.user.v1.UserService/GetUsers");
	static constexpr const TCHAR* SetAttributes = TEXT("lore_web.attribute.v1.AttributeService/SetAttributes");
	static constexpr const TCHAR* ListAttributes = TEXT("lore_web.attribute.v1.AttributeService/ListAttributes");
	static constexpr const TCHAR* RemoveAttributes = TEXT("lore_web.attribute.v1.AttributeService/RemoveAttributes");

	FLoreWebApiClient(TSharedRef<ILoreWebApiTransport> InTransport, const FString& InBaseUrl, float InTimeoutSeconds);
	~FLoreWebApiClient();

	bool IsConfigured() const { return !BaseUrl.IsEmpty(); }
	void SetToken(const FString& InToken) { Token = InToken; }
	bool HasToken() const { return !Token.IsEmpty(); }

	// InMethod is "<package>.<Service>/<Method>". InOnComplete runs unless CancelAll comes first or the
	// client is destroyed.
	void Call(const TCHAR* InMethod, const TSharedRef<FJsonObject>& InBody, FOnLoreWebApiResult InOnComplete);
	void CancelAll();

	FString MakeUrl(const TCHAR* InMethod) const;
	// One line for the log and the user: what failed and the server's code and message.
	FString DescribeFailure(const TCHAR* InMethod, const FLoreWebApiResult& InResult) const;

	static FLoreWebApiResult ParseResponse(const FLoreWebApiResponse& InResponse);
	static bool ParseError(const TSharedPtr<FJsonObject>& InJson, FLoreWebApiError& OutError);
	// A protobuf JSON duration ("1.5s") in seconds; 0 when it is not one.
	static float ParseDurationSeconds(const FString& InDuration);
	static FString ToJson(const TSharedRef<FJsonObject>& InBody);

private:
	TSharedRef<ILoreWebApiTransport> Transport;
	FString BaseUrl;
	float TimeoutSeconds = 30.f;
	FString Token;
	TSharedRef<bool> AliveToken = MakeShared<bool>(true);
};
