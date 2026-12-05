// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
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
	// changes. Nothing renews it: the next request after that makes a new one.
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

		// Make a token as soon as the host is signed in, now and each time its sign-in changes
		// while it holds none, so that one is ready before anything asks for it. A token that
		// expires is still only replaced by the next request.
		void MintWhenSignedIn();

		//~ Begin IHostAccessToken interface
		virtual void RequestToken(TFunction<void(const FString& AccessToken)> Callback) override;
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

		// Increases each time what a mint in flight would make stops being wanted: the host's
		// sign-in changed or Invalidate() was called. A mint that completes in a later generation
		// than it started in is discarded.
		uint32 Generation = 0;
		bool bMinting = false;
		TArray<TFunction<void(const FString& AccessToken)>> PendingRequests;

		FString CachedToken;
		// When the token expires, in FPlatformTime::Seconds().
		double CachedTokenExpirySeconds = 0.0;

		ENoTokenReason LastLoggedReason = ENoTokenReason::None;
		FSimpleMulticastDelegate ChangedDelegate;
	};
}
