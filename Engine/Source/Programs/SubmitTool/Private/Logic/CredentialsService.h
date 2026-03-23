// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Misc/AES.h"
#include "IHttpRouter.h"
#include "HttpServerRequest.h"
#include "Parameters/SubmitToolParameters.h"
#include "Tasks/Task.h"
#include "Services/Interfaces/ISubmitToolService.h"

#include "CredentialsService.generated.h"

class FProcessWrapper;

class FHttpServerListener
{
public:
	FHttpServerListener(const FString& InURI, const EHttpServerRequestVerbs& InVerb, uint32 InPort, FHttpRequestHandler InCallback) : URI(InURI), Verb(InVerb), Port(InPort), Callback(InCallback)
	{}
	~FHttpServerListener()
	{
		StopListening();
	}

	bool StartListening();
	void StopListening();

	bool IsListening() const
	{
		return HttpRouter.IsValid();
	}

private:
	TSharedPtr<IHttpRouter> HttpRouter = nullptr;
	FHttpRouteHandle RouteHandle = nullptr;
	FString URI;
	EHttpServerRequestVerbs Verb;
	uint32 Port;
	FHttpRequestHandler Callback;
};

USTRUCT()
struct FJiraToken
{
	GENERATED_BODY()

	UPROPERTY()
	FString Access_Token;
	UPROPERTY()
	int32 Expires_In;
	UPROPERTY()
	FString Refresh_Token;
};

class FCredentialsService : public ISubmitToolService
{
public:
	FCredentialsService(const FSubmitToolParameters& InParameters);
	virtual ~FCredentialsService();

	bool HasJiraCredentials() const
	{
		return Parameters.JiraParameters.OAuthClientId.IsEmpty() ? !LoginString.IsEmpty() : JiraOAuthToken != nullptr;
	}

	void InvalidateCredentials()
	{
		LoginString.Empty();
		JiraOAuthToken = nullptr;
	}

	const FString& GetEncodedLoginString() const
	{
		return LoginString;
	}

	FString GetUsername() const;
	void SetLogin(const FString& InUsername, const FString& InPassword);

	bool IsOIDCTokenEnabled()
	{
		return !Parameters.OAuthParameters.OAuthTokenTool.IsEmpty();
	}

	bool IsTokenReady() const
	{
		return !OIDCToken.IsEmpty();
	}

	const FString& GetToken() const
	{
		return OIDCToken;
	}

	static const TUniquePtr<FAES::FAESKey>& GetEncryptionKey()
	{
		if(!Key.IsValid())
		{
			LoadKey();
		}

		return Key;
	}

	UE::Tasks::TTask<void> QueueWorkForToken(TFunction<void(const FString&)> InFunction);

	void SetJiraToken(FJiraToken&& InJiraToken)
	{
		JiraOAuthToken = MakeUnique<FJiraToken>(MoveTemp(InJiraToken));
		SaveCredentials();
	}

	const TUniquePtr<FJiraToken>& GetJiraToken() const
	{
		return JiraOAuthToken;
	}

private:
	TUniquePtr<FJiraToken> JiraOAuthToken;
	static TUniquePtr<FAES::FAESKey> Key;
	static void LoadKey();
	static void GenerateKey();
	static const FString GetKeyFilepath();

	UE::Tasks::TTask<bool> GetOIDCTask;
	TUniquePtr<FProcessWrapper> OIDCProcess;
	FString OIDCToken;
	FDateTime TokenExpiration;
	const FSubmitToolParameters Parameters;

	void GetOIDCToken();
	bool ParseOIDCTokenData(const FString& InToken);
	FString GetPassword() const;
	void SaveCredentials() const;
	void LoadCredentials();

	bool Tick(float DeltaTime);

	const FString GetCredentialsFilepath() const;

	FString LoginString;
	bool bValidatedCredentials = true;
};

Expose_TNameOf(FCredentialsService);