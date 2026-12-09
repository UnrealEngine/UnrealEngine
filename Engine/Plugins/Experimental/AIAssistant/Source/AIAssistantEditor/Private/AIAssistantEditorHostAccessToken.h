// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Delegates/IDelegateInstance.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

#include "AIAssistantHostAccessToken.h"

class IEditorAccount;

namespace UE::AIAssistant
{
	class FEditorHostSignIn;

	// Access tokens for the assistant service, made from the sign-in of the IEditorAccount
	// modular feature the host registers: the host makes a single-use exchange code for the
	// assistant's client, bound to a PKCE challenge, and this redeems it for a token.
	// Learns which account the host registers, and when its sign-in changes, from the
	// FEditorHostSignIn it is given.
	//
	// The token is held in memory only, until shortly before it expires or the host's sign-in
	// changes. The next request after that makes a new one, unless MintWhenSignedIn() was
	// called, which keeps a token held while the host is signed in.
	//
	// Create with MakeShared: requests in flight hold a weak pointer to this object.
	class FEditorHostAccessToken : public IHostAccessToken, public TSharedFromThis<FEditorHostAccessToken>
	{
	public:
		// Called once on the game thread with the token service's HTTP status and response body.
		// The status is 0 when the request did not complete.
		using FRedeemComplete = TFunction<void(int32 StatusCode, const FString& Body)>;

		// Redeems an exchange code and its PKCE verifier with the token service.
		using FRedeemExchangeCode =
			TFunction<void(const FString& ExchangeCode, const FString& CodeVerifier, FRedeemComplete OnComplete)>;

		// Makes tokens from the account InHostSignIn follows. Only tests pass a redeem function,
		// so they stay off the network.
		explicit FEditorHostAccessToken(
			TSharedRef<FEditorHostSignIn> InHostSignIn,
			FRedeemExchangeCode InRedeem = nullptr);

		// Prevent copy: the delegates it binds hold this object's address.
		FEditorHostAccessToken(const FEditorHostAccessToken&) = delete;
		FEditorHostAccessToken& operator=(const FEditorHostAccessToken&) = delete;

		virtual ~FEditorHostAccessToken() override;

		// Keep a token held while the host is signed in, so that one is ready before anything
		// asks for it: calls MintIfNeeded() now, each time the host's sign-in changes, and on a
		// timer.
		void MintWhenSignedIn();

		// Start a mint if the host is signed in and no token is held, or the one held expires
		// soon. A token that expires soon is still handed out until the new one replaces it.
		// Starts none after three mints in a row failed, until a request makes a token or the
		// host's sign-in changes.
		void MintIfNeeded();

		//~ Begin IHostAccessToken interface
		virtual void RequestToken(TFunction<void(const FString& AccessToken)> Callback) override;
		virtual FString GetToken() const override;
		virtual void Invalidate() override;
		virtual FSimpleMulticastDelegate& OnChanged() override;
		//~ End IHostAccessToken interface

	private:
		// Why the last request got no token, so each reason is logged once and not per request.
		enum class ENoTokenReason : uint8
		{
			None,
			NoAccount,
			SignedOut,
			NoClientSecret,
			NoPkce,
			NoExchangeCode,
			RedeemFailed,
			InvalidToken,
		};

		void OnHostSignInChanged();

		// Drop what was made for the previous account or sign-in state if the host's has changed.
		void UpdateSignInState();

		// Start a new generation: drop the token, answer waiting requests with no token and
		// leave any mint in flight to be discarded when it completes.
		void Reset(const TCHAR* Why);

		void StartMint();
		void OnExchangeCode(uint32 MintGeneration, const FString& ExchangeCode, const FString& CodeVerifier);
		void OnRedeemComplete(uint32 MintGeneration, int32 StatusCode, const FString& Body);

		// Whether to log Reason, which is when it differs from the last one logged.
		bool ShouldLog(ENoTokenReason Reason);

		// End the mint in flight without a token, counting the failure.
		void EndFailedMint();

		// End the mint in flight, answering the requests that waited for it.
		void AnswerPendingRequests(const FString& AccessToken);

		bool IsTokenExpired() const;

	private:
		TSharedRef<FEditorHostSignIn> HostSignIn;
		FDelegateHandle HostSignInChangedHandle;
		FRedeemExchangeCode Redeem;

		// The account and sign-in state what is held was made for. The account is only compared
		// and never called: the host may have unregistered it.
		const IEditorAccount* LastAccount = nullptr;
		bool bIsSignedIn = false;
		bool bMintWhenSignedIn = false;
		// Calls MintIfNeeded() once MintWhenSignedIn() was called.
		FTSTicker::FDelegateHandle MintTickerHandle;

		// Increases each time what a mint in flight would make stops being wanted: the host's
		// sign-in changed or Invalidate() was called. A mint that completes in a later generation
		// than it started in is discarded.
		uint32 Generation = 0;
		bool bMinting = false;
		// Mints that failed since the last one that made a token, or since the host's sign-in changed.
		int32 ConsecutiveMintFailures = 0;
		TArray<TFunction<void(const FString& AccessToken)>> PendingRequests;

		FString CachedToken;
		// When the token expires, in FPlatformTime::Seconds().
		double CachedTokenExpirySeconds = 0.0;

		ENoTokenReason LastLoggedReason = ENoTokenReason::None;
		FSimpleMulticastDelegate ChangedDelegate;
	};
}
