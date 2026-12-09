// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "AIAssistantEditorHostAccessToken.h"

#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformTime.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "IEditorAccount.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Base64.h"
#include "Misc/DateTime.h"
#include "Misc/Optional.h"
#include "Misc/PackageName.h"
#include "PlatformHttp.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Templates/Casts.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/SoftObjectPath.h"

#include "AIAssistantEditorHostAccessTokenClient.h"
#include "AIAssistantEditorHostSignIn.h"
#include "AIAssistantEditorPkce.h"
#include "AIAssistantLog.h"

namespace UE::AIAssistant
{
	namespace EditorHostAccessTokenPrivate
	{
		// The assistant service's Epic Account Services client. Tokens are made for this client.
		const TCHAR* const ClientId = TEXT("xyza7891ucYmV48Mi7ETzEmCGaQKC6eM");

		// Compiled in and not configurable: the client secret and the exchange code go to this
		// host, so a config file must not be able to send them elsewhere.
		const TCHAR* const TokenUrl = TEXT("https://api.epicgames.dev/epic/oauth/v2/token");

		// The type of token Epic Account Services issues for an Epic account.
		const TCHAR* const EpicIdTokenType = TEXT("epic_id");

		// A token this close to its expiry is not handed out, so the consumer has time to use it.
		constexpr double ExpiryMarginSeconds = 5.0 * 60.0;

		// MintIfNeeded() replaces a token this close to its expiry. Longer than
		// ExpiryMarginSeconds, so the new token arrives while the old one is still handed out.
		constexpr double RenewMarginSeconds = 10.0 * 60.0;

		// How often MintIfNeeded() runs once MintWhenSignedIn() was called. Also the delay before
		// a failed mint is tried again.
		constexpr float MintCheckIntervalSeconds = 60.0f;

		// MintIfNeeded() starts no mint after this many failed in a row, so a fault that lasts
		// does not send a request each minute from every signed-in editor.
		constexpr int32 MaxConsecutiveMintFailures = 3;

		constexpr float RedeemTimeoutSeconds = 30.0f;

		// The client's secret, from its data asset, or empty when the build has no such asset, in
		// which case no token is made. The only place that knows where the secret lives. Do not
		// log what it returns.
		FString GetClientSecret()
		{
			check(IsInGameThread());

			// Checked first: loading a package that does not exist logs a warning each time.
			const FSoftObjectPath AssetPath(HostAccessTokenClientAssetPath);
			if (!FPackageName::DoesPackageExist(AssetPath.GetLongPackageName()))
			{
				return FString();
			}

			// The secret is copied out and the asset is not held on to.
			const UAIAssistantHostAccessTokenClientData* const Client =
				Cast<UAIAssistantHostAccessTokenClientData>(AssetPath.TryLoad());
			return Client ? Client->ClientSecret : FString();
		}

		// Redeem an exchange code with the token service as the assistant's client.
		void RedeemOverHttp(
			const FString& ExchangeCode, const FString& CodeVerifier, FEditorHostAccessToken::FRedeemComplete OnComplete)
		{
			const FString ClientSecret = GetClientSecret();
			if (ClientSecret.IsEmpty())
			{
				OnComplete(0, FString());
				return;
			}

			const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
			Request->SetURL(TokenUrl);
			Request->SetVerb(TEXT("POST"));
			Request->SetHeader(TEXT("Accept"), TEXT("application/json"));
			Request->SetHeader(TEXT("Content-Type"), TEXT("application/x-www-form-urlencoded"));
			Request->SetHeader(
				TEXT("Authorization"),
				TEXT("Basic ") + FBase64::Encode(FString::Printf(TEXT("%s:%s"), ClientId, *ClientSecret)));
			Request->SetContentAsString(
				TEXT("grant_type=exchange_code&exchange_code=") + FPlatformHttp::UrlEncode(ExchangeCode) +
				TEXT("&code_verifier=") + FPlatformHttp::UrlEncode(CodeVerifier));
			Request->SetTimeout(RedeemTimeoutSeconds);
			Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnGameThread);
			Request->OnProcessRequestComplete().BindLambda(
				[OnComplete = MoveTemp(OnComplete)](FHttpRequestPtr, FHttpResponsePtr Response, bool bSucceeded)
				{
					if (!bSucceeded || !Response.IsValid())
					{
						OnComplete(0, FString());
						return;
					}
					OnComplete(Response->GetResponseCode(), Response->GetContentAsString());
				});

			// A request that fails to start still completes with bSucceeded false.
			Request->ProcessRequest();
		}

		TSharedPtr<FJsonObject> ParseJsonObject(const FString& Json)
		{
			TSharedPtr<FJsonObject> Object;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
			return FJsonSerializer::Deserialize(Reader, Object) ? Object : nullptr;
		}

		// The claims of a JSON Web Token, without checking its signature: the token came straight
		// from the token service over TLS, and the service it is sent to checks it.
		TSharedPtr<FJsonObject> ReadJwtClaims(const FString& Token)
		{
			TArray<FString> Parts;
			Token.ParseIntoArray(Parts, TEXT("."), false);
			FString ClaimsJson;
			if (Parts.Num() != 3 || !FBase64::Decode(Parts[1], ClaimsJson, EBase64Mode::UrlSafe))
			{
				return nullptr;
			}
			return ParseJsonObject(ClaimsJson);
		}

		// What the token service says went wrong, for the log. An error response holds no secret.
		FString DescribeRedeemError(const FString& Body)
		{
			FString ErrorCode;
			FString ErrorMessage;
			if (const TSharedPtr<FJsonObject> Error = ParseJsonObject(Body))
			{
				if (!Error->TryGetStringField(TEXT("errorCode"), ErrorCode))
				{
					Error->TryGetStringField(TEXT("error"), ErrorCode);
				}
				if (!Error->TryGetStringField(TEXT("errorMessage"), ErrorMessage))
				{
					Error->TryGetStringField(TEXT("error_description"), ErrorMessage);
				}
			}
			return FString::Printf(TEXT("errorCode '%s', errorMessage '%s'"), *ErrorCode, *ErrorMessage);
		}

		struct FRedeemedToken
		{
			FString AccessToken;
			double ExpiresInSeconds = 0.0;
		};

		// Read the token out of a successful response, accepting it only if it is the assistant
		// client's token for an Epic account. On failure OutProblem says why, without the token.
		TOptional<FRedeemedToken> ReadRedeemedToken(const FString& Body, const TCHAR*& OutProblem)
		{
			const TSharedPtr<FJsonObject> Response = ParseJsonObject(Body);
			FRedeemedToken Token;
			if (!Response || !Response->TryGetStringField(TEXT("access_token"), Token.AccessToken) || Token.AccessToken.IsEmpty())
			{
				OutProblem = TEXT("the response has no access token");
				return {};
			}

			const TSharedPtr<FJsonObject> Claims = ReadJwtClaims(Token.AccessToken);
			if (!Claims)
			{
				OutProblem = TEXT("the access token is not a JSON Web Token");
				return {};
			}

			// Client ids differ by case, and FString's default comparison ignores it.
			FString Audience;
			if (!Claims->TryGetStringField(TEXT("aud"), Audience) || !Audience.Equals(ClientId, ESearchCase::CaseSensitive))
			{
				OutProblem = TEXT("the access token is for another client");
				return {};
			}

			FString TokenType;
			if (!Claims->TryGetStringField(TEXT("t"), TokenType) || !TokenType.Equals(EpicIdTokenType, ESearchCase::CaseSensitive))
			{
				OutProblem = TEXT("the access token is not an Epic account token");
				return {};
			}

			if (!Response->TryGetNumberField(TEXT("expires_in"), Token.ExpiresInSeconds) || Token.ExpiresInSeconds <= 0.0)
			{
				double ExpiryUnixSeconds = 0.0;
				Token.ExpiresInSeconds = Claims->TryGetNumberField(TEXT("exp"), ExpiryUnixSeconds)
					? ExpiryUnixSeconds - static_cast<double>(FDateTime::UtcNow().ToUnixTimestamp())
					: 0.0;
			}
			if (Token.ExpiresInSeconds <= 0.0)
			{
				OutProblem = TEXT("the access token has no expiry or has expired");
				return {};
			}
			return Token;
		}
	}

	FEditorHostAccessToken::FEditorHostAccessToken(
		TSharedRef<FEditorHostSignIn> InHostSignIn, FRedeemExchangeCode InRedeem) :
		HostSignIn(MoveTemp(InHostSignIn)),
		Redeem(MoveTemp(InRedeem)),
		LastAccount(HostSignIn->GetAccount()),
		bIsSignedIn(HostSignIn->IsSignedIn())
	{
		HostSignInChangedHandle = HostSignIn->OnChanged().AddRaw(this, &FEditorHostAccessToken::OnHostSignInChanged);
	}

	FEditorHostAccessToken::~FEditorHostAccessToken()
	{
		HostSignIn->OnChanged().Remove(HostSignInChangedHandle);
		if (MintTickerHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(MintTickerHandle);
		}

		// Each request is answered once, and no mint can answer these now.
		AnswerPendingRequests(FString());
	}

	void FEditorHostAccessToken::MintWhenSignedIn()
	{
		check(IsInGameThread());
		bMintWhenSignedIn = true;
		if (!MintTickerHandle.IsValid())
		{
			MintTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
				TEXT("AI assistant host access token"),
				EditorHostAccessTokenPrivate::MintCheckIntervalSeconds,
				[WeakThis = AsWeak()](float /*DeltaTime*/) -> bool
				{
					const TSharedPtr<FEditorHostAccessToken> This = WeakThis.Pin();
					if (This.IsValid())
					{
						This->MintIfNeeded();
					}
					return This.IsValid();
				});
		}
		MintIfNeeded();
	}

	void FEditorHostAccessToken::MintIfNeeded()
	{
		check(IsInGameThread());
		UpdateSignInState();

		const bool bExpiresSoon =
			FPlatformTime::Seconds() >= CachedTokenExpirySeconds - EditorHostAccessTokenPrivate::RenewMarginSeconds;
		const bool bGaveUp = ConsecutiveMintFailures >= EditorHostAccessTokenPrivate::MaxConsecutiveMintFailures;
		if (bIsSignedIn && !bMinting && !bGaveUp && (CachedToken.IsEmpty() || bExpiresSoon))
		{
			StartMint();
		}
	}

	void FEditorHostAccessToken::OnHostSignInChanged()
	{
		UpdateSignInState();
		if (bMintWhenSignedIn)
		{
			MintIfNeeded();
		}
	}

	FString FEditorHostAccessToken::GetToken() const
	{
		check(IsInGameThread());
		return !CachedToken.IsEmpty() && !IsTokenExpired() ? CachedToken : FString();
	}

	void FEditorHostAccessToken::RequestToken(TFunction<void(const FString& AccessToken)> Callback)
	{
		check(IsInGameThread());

		// The host may not have reported a change yet when this is called from another of its
		// listeners, and a mint started now must not be discarded when it does.
		UpdateSignInState();

		if (!CachedToken.IsEmpty() && IsTokenExpired())
		{
			UE_LOGF(LogAIAssistant, Log, "Host access token dropped: it is about to expire");
			CachedToken.Reset();
			ChangedDelegate.Broadcast();
		}

		if (!CachedToken.IsEmpty())
		{
			// A copy, as the callback may drop the token.
			const FString Token = CachedToken;
			Callback(Token);
			return;
		}

		PendingRequests.Add(MoveTemp(Callback));
		if (!bMinting)
		{
			StartMint();
		}
	}

	void FEditorHostAccessToken::Invalidate()
	{
		check(IsInGameThread());
		Reset(TEXT("it was invalidated"));
	}

	FSimpleMulticastDelegate& FEditorHostAccessToken::OnChanged()
	{
		return ChangedDelegate;
	}

	void FEditorHostAccessToken::UpdateSignInState()
	{
		const IEditorAccount* const NowAccount = HostSignIn->GetAccount();
		const bool bNowSignedIn = HostSignIn->IsSignedIn();

		// The host may register another account in place of the one it had, both signed in, so
		// the signed-in state alone does not show it.
		if (NowAccount != LastAccount)
		{
			LastAccount = NowAccount;
			bIsSignedIn = bNowSignedIn;
			Reset(TEXT("the host's account changed"));
			return;
		}

		// The host also reports changes that leave it signed in or signed out, such as a sign-in
		// starting. Those change nothing a token depends on. Changing to another user does, and
		// passes through signed out.
		if (bNowSignedIn != bIsSignedIn)
		{
			bIsSignedIn = bNowSignedIn;
			Reset(bNowSignedIn ? TEXT("the host signed in") : TEXT("the host signed out"));
		}
	}

	void FEditorHostAccessToken::Reset(const TCHAR* Why)
	{
		++Generation;
		LastLoggedReason = ENoTokenReason::None;
		ConsecutiveMintFailures = 0;

		const bool bHadToken = !CachedToken.IsEmpty();
		if (bHadToken)
		{
			UE_LOGF(LogAIAssistant, Log, "Host access token dropped: %ls", Why);
			CachedToken.Reset();
		}

		AnswerPendingRequests(FString());
		if (bHadToken)
		{
			ChangedDelegate.Broadcast();
		}
	}

	void FEditorHostAccessToken::StartMint()
	{
		using namespace EditorHostAccessTokenPrivate;

		bMinting = true;

		// Asked for each time and not kept: the host may unregister it.
		IEditorAccount* const Account = HostSignIn->GetAccount();
		if (!Account)
		{
			if (ShouldLog(ENoTokenReason::NoAccount))
			{
				UE_LOGF(LogAIAssistant, Log, "No host access token: the host has no account to sign in with");
			}
			EndFailedMint();
			return;
		}

		if (!Account->IsSignedIn())
		{
			if (ShouldLog(ENoTokenReason::SignedOut))
			{
				UE_LOGF(LogAIAssistant, Log, "No host access token: the host is signed out");
			}
			EndFailedMint();
			return;
		}

		// Checked before asking for a code, so none is made that cannot be redeemed.
		if (!Redeem && GetClientSecret().IsEmpty())
		{
			if (ShouldLog(ENoTokenReason::NoClientSecret))
			{
				UE_LOGF(
					LogAIAssistant, Log, "No host access token: no client secret in the data asset %ls",
					HostAccessTokenClientAssetPath);
			}
			EndFailedMint();
			return;
		}

		// A code made without a challenge could be redeemed by anyone who saw it, so none is.
		TOptional<FPkcePair> Pkce = CreatePkcePair();
		if (!Pkce.IsSet())
		{
			if (ShouldLog(ENoTokenReason::NoPkce))
			{
				UE_LOGF(LogAIAssistant, Warning, "No host access token: could not make a PKCE verifier and challenge");
			}
			EndFailedMint();
			return;
		}

		Account->RequestExchangeCode(
			FEditorAccountExchangeCodeOptions{ FString(ClientId), Pkce->Challenge },
			[WeakThis = AsWeak(), MintGeneration = Generation, CodeVerifier = MoveTemp(Pkce->Verifier)](
				const FString& ExchangeCode)
			{
				if (const TSharedPtr<FEditorHostAccessToken> This = WeakThis.Pin())
				{
					This->OnExchangeCode(MintGeneration, ExchangeCode, CodeVerifier);
				}
			});
	}

	void FEditorHostAccessToken::OnExchangeCode(
		uint32 MintGeneration, const FString& ExchangeCode, const FString& CodeVerifier)
	{
		if (MintGeneration != Generation)
		{
			return;
		}

		if (ExchangeCode.IsEmpty())
		{
			if (ShouldLog(ENoTokenReason::NoExchangeCode))
			{
				UE_LOGF(LogAIAssistant, Warning, "No host access token: the host made no exchange code");
			}
			EndFailedMint();
			return;
		}

		FRedeemComplete OnComplete =
			[WeakThis = AsWeak(), MintGeneration](int32 StatusCode, const FString& Body)
			{
				if (const TSharedPtr<FEditorHostAccessToken> This = WeakThis.Pin())
				{
					This->OnRedeemComplete(MintGeneration, StatusCode, Body);
				}
			};
		if (Redeem)
		{
			Redeem(ExchangeCode, CodeVerifier, MoveTemp(OnComplete));
		}
		else
		{
			EditorHostAccessTokenPrivate::RedeemOverHttp(ExchangeCode, CodeVerifier, MoveTemp(OnComplete));
		}
	}

	void FEditorHostAccessToken::OnRedeemComplete(uint32 MintGeneration, int32 StatusCode, const FString& Body)
	{
		using namespace EditorHostAccessTokenPrivate;

		// The sign-in this token was made from is no longer the host's, so it is not kept.
		if (MintGeneration != Generation)
		{
			return;
		}

		// Never log the body of a successful response: it holds the tokens.
		if (StatusCode != EHttpResponseCodes::Ok)
		{
			if (ShouldLog(ENoTokenReason::RedeemFailed))
			{
				UE_LOGF(
					LogAIAssistant, Warning,
					"No host access token: redeeming the exchange code failed with HTTP %d, %ls",
					StatusCode, *DescribeRedeemError(Body));
			}
			EndFailedMint();
			return;
		}

		const TCHAR* Problem = TEXT("");
		const TOptional<FRedeemedToken> Token = ReadRedeemedToken(Body, Problem);
		if (!Token.IsSet())
		{
			if (ShouldLog(ENoTokenReason::InvalidToken))
			{
				UE_LOGF(LogAIAssistant, Warning, "No host access token: %ls", Problem);
			}
			EndFailedMint();
			return;
		}

		CachedToken = Token->AccessToken;
		CachedTokenExpirySeconds = FPlatformTime::Seconds() + Token->ExpiresInSeconds;
		LastLoggedReason = ENoTokenReason::None;
		ConsecutiveMintFailures = 0;
		UE_LOGF(
			LogAIAssistant, Log, "Host access token made, expiring in %d seconds",
			static_cast<int32>(Token->ExpiresInSeconds));

		// A copy, as a listener or a callback may drop the token.
		const FString NewToken = CachedToken;
		TArray<TFunction<void(const FString& AccessToken)>> Requests = MoveTemp(PendingRequests);
		PendingRequests.Reset();
		bMinting = false;
		ChangedDelegate.Broadcast();
		for (const TFunction<void(const FString& AccessToken)>& Request : Requests)
		{
			Request(NewToken);
		}
	}

	bool FEditorHostAccessToken::ShouldLog(ENoTokenReason Reason)
	{
		if (Reason == LastLoggedReason)
		{
			return false;
		}
		LastLoggedReason = Reason;
		return true;
	}

	void FEditorHostAccessToken::EndFailedMint()
	{
		++ConsecutiveMintFailures;
		if (ConsecutiveMintFailures == EditorHostAccessTokenPrivate::MaxConsecutiveMintFailures)
		{
			UE_LOGF(
				LogAIAssistant, Warning,
				"No host access token after %d attempts in a row: the next one waits for a request or a change of the host's sign-in",
				ConsecutiveMintFailures);
		}
		AnswerPendingRequests(FString());
	}

	void FEditorHostAccessToken::AnswerPendingRequests(const FString& InAccessToken)
	{
		// Moved out first: a callback may request a token again.
		TArray<TFunction<void(const FString& AccessToken)>> Requests = MoveTemp(PendingRequests);
		PendingRequests.Reset();
		bMinting = false;
		for (const TFunction<void(const FString& AccessToken)>& Request : Requests)
		{
			Request(InAccessToken);
		}
	}

	bool FEditorHostAccessToken::IsTokenExpired() const
	{
		return FPlatformTime::Seconds() >= CachedTokenExpirySeconds - EditorHostAccessTokenPrivate::ExpiryMarginSeconds;
	}
}
