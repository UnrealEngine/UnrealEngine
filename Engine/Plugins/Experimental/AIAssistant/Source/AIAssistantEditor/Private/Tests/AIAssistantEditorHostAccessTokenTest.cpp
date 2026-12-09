// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AIAssistantEditorHostAccessToken.h"

#include "Containers/Array.h"
#include "Containers/StringConv.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Features/IModularFeatures.h"
#include "IEditorAccount.h"
#include "Misc/AutomationTest.h"
#include "Misc/DateTime.h"
#include "Templates/Casts.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"

#include "AIAssistantEditorHostAccessTokenClient.h"
#include "AIAssistantEditorHostSignIn.h"
#include "AIAssistantEditorPkce.h"
#include "AIAssistantLog.h"
#include "AIAssistantTestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAssistant::EditorHostAccessTokenTest::Private
{
	// Registered under a feature name of its own, so the host's real implementation, registered
	// in the editor running the tests, never takes part.
	const FName TestFeatureName("AIAssistantTest.EditorAccount.AccessToken");

	// Written out here and not shared with the implementation, so a change to the client the
	// implementation asks for fails these tests.
	const TCHAR* const AssistantClientId = TEXT("xyza7891ucYmV48Mi7ETzEmCGaQKC6eM");

	// Everything below is made up: no code, verifier or token here ever came from a service.
	const TCHAR* const FakeExchangeCode = TEXT("made-up-exchange-code");

	class FFakeEditorAccount : public IEditorAccount
	{
	public:
		FFakeEditorAccount() = default;

		// Prevent copy: the modular feature list holds this object's address.
		FFakeEditorAccount(const FFakeEditorAccount&) = delete;
		FFakeEditorAccount& operator=(const FFakeEditorAccount&) = delete;

		virtual ~FFakeEditorAccount() override
		{
			Unregister();
		}

		void Register()
		{
			if (!bRegistered)
			{
				IModularFeatures::Get().RegisterModularFeature(TestFeatureName, this);
				bRegistered = true;
			}
		}

		void Unregister()
		{
			if (bRegistered)
			{
				IModularFeatures::Get().UnregisterModularFeature(TestFeatureName, this);
				bRegistered = false;
			}
		}

		// Report a sign-in, or a sign-out, as the host does when it ends.
		void SetSignedIn(bool bInIsSignedIn)
		{
			bIsSignedIn = bInIsSignedIn;
			ChangedDelegate.Broadcast();
		}

		// Answer the oldest exchange code request still waiting, as the host does later.
		void CompleteCodeRequest(const FString& ExchangeCode)
		{
			// Logged and not asserted: an assert would end the whole test run.
			if (CodeCallbacks.IsEmpty())
			{
				UE_LOGF(LogAIAssistant, Error, "No exchange code request is waiting");
				return;
			}
			TFunction<void(const FString&)> Callback = MoveTemp(CodeCallbacks[0]);
			CodeCallbacks.RemoveAt(0);
			Callback(ExchangeCode);
		}

		//~ Begin IEditorAccount interface
		virtual bool IsSignedIn() const override
		{
			return bIsSignedIn;
		}

		virtual bool CanSignIn() const override
		{
			return !bIsSignedIn;
		}

		virtual bool StartSignIn() override
		{
			return false;
		}

		virtual FSimpleMulticastDelegate& OnAccountChanged() override
		{
			return ChangedDelegate;
		}

		using IEditorAccount::RequestExchangeCode;

		virtual void RequestExchangeCode(
			const FEditorAccountExchangeCodeOptions& Options,
			TFunction<void(const FString& ExchangeCode)> Callback) override
		{
			CodeRequests.Add(Options);
			CodeCallbacks.Add(MoveTemp(Callback));
		}
		//~ End IEditorAccount interface

	public:
		bool bIsSignedIn = false;
		// Every exchange code request made, answered or not.
		TArray<FEditorAccountExchangeCodeOptions> CodeRequests;
		TArray<TFunction<void(const FString&)>> CodeCallbacks;
		FSimpleMulticastDelegate ChangedDelegate;

	private:
		bool bRegistered = false;
	};

	// Stands in for the token service, so no test reaches the network.
	class FFakeRedeemer
	{
	public:
		struct FRequest
		{
			FString ExchangeCode;
			FString CodeVerifier;
		};

		// Answer the oldest redeem still waiting, as the token service does later.
		void Complete(int32 StatusCode, const FString& Body)
		{
			if (Completions.IsEmpty())
			{
				UE_LOGF(LogAIAssistant, Error, "No redeem is waiting");
				return;
			}
			FEditorHostAccessToken::FRedeemComplete OnComplete = MoveTemp(Completions[0]);
			Completions.RemoveAt(0);
			OnComplete(StatusCode, Body);
		}

	public:
		// Every redeem made, answered or not.
		TArray<FRequest> Requests;
		TArray<FEditorHostAccessToken::FRedeemComplete> Completions;
	};

	FString EncodeJsonBase64Url(const FString& Json)
	{
		const FTCHARToUTF8 Utf8Json(*Json);
		return EncodeBase64Url(MakeArrayView(reinterpret_cast<const uint8*>(Utf8Json.Get()), Utf8Json.Length()));
	}

	// A made-up, unsigned token with the claims the implementation reads. Id tells tokens apart.
	FString MakeToken(const FString& Audience, const FString& TokenType, int32 Id = 1)
	{
		const int64 Expiry = FDateTime::UtcNow().ToUnixTimestamp() + 7200;
		return FString::Printf(
			TEXT("%s.%s.made-up-signature"),
			*EncodeJsonBase64Url(TEXT(R"json({"alg":"none"})json")),
			*EncodeJsonBase64Url(FString::Printf(
				TEXT(R"json({"aud":"%s","t":"%s","exp":%lld,"jti":"made-up-%d"})json"),
				*Audience, *TokenType, Expiry, Id)));
	}

	// A token the implementation accepts.
	FString MakeValidToken(int32 Id = 1)
	{
		return MakeToken(AssistantClientId, TEXT("epic_id"), Id);
	}

	// The token service's response to a successful redeem. Leaves expires_in out when it is 0.
	FString MakeResponse(const FString& Token, int32 ExpiresInSeconds = 7200)
	{
		const FString ExpiresIn = ExpiresInSeconds != 0
			? FString::Printf(TEXT(R"json(,"expires_in":%d)json"), ExpiresInSeconds)
			: FString();
		return FString::Printf(
			TEXT(R"json({"access_token":"%s","refresh_token":"made-up-refresh-token"%s})json"), *Token, *ExpiresIn);
	}

	// A signed-in host account, the token service and the object under test.
	struct FFixture
	{
		explicit FFixture(bool bRegisterAccount = true, bool bSignedIn = true)
		{
			Account.bIsSignedIn = bSignedIn;
			if (bRegisterAccount)
			{
				Account.Register();
			}
			HostAccessToken = MakeShared<FEditorHostAccessToken>(
				HostSignIn,
				[Redeemer = Redeemer](
					const FString& ExchangeCode, const FString& CodeVerifier,
					FEditorHostAccessToken::FRedeemComplete OnComplete)
				{
					Redeemer->Requests.Add({ ExchangeCode, CodeVerifier });
					Redeemer->Completions.Add(MoveTemp(OnComplete));
				});
			HostAccessToken->OnChanged().AddLambda([this]() { ++ChangeCount; });
		}

		// Prevent copy: the callbacks it makes hold this object's address.
		FFixture(const FFixture&) = delete;
		FFixture& operator=(const FFixture&) = delete;

		// Request a token, collecting the answer in Answers.
		void Request()
		{
			HostAccessToken->RequestToken([this](const FString& AccessToken) { Answers.Add(AccessToken); });
		}

		// Have the host make a code and the token service answer its redeem.
		void CompleteMint(int32 StatusCode, const FString& Body)
		{
			Account.CompleteCodeRequest(FakeExchangeCode);
			Redeemer->Complete(StatusCode, Body);
		}

		FFakeEditorAccount Account;
		// Follows whichever account is registered under the test's feature name.
		TSharedRef<FEditorHostSignIn> HostSignIn = MakeShared<FEditorHostSignIn>(TestFeatureName);
		TSharedRef<FFakeRedeemer> Redeemer = MakeShared<FFakeRedeemer>();
		TArray<FString> Answers;
		int32 ChangeCount = 0;
		// Last, so it is destroyed first: it answers the requests still waiting then.
		TSharedPtr<FEditorHostAccessToken> HostAccessToken;
	};
}

BEGIN_DEFINE_SPEC(FAIAssistantEditorHostAccessTokenTest, "AIAssistant.Assistant.EditorHostAccessToken", AIAssistantTest::Flags)
	// Request a token and have the mint end with this response, expecting no token.
	void TestNoTokenForResponse(int32 StatusCode, const FString& Body);
END_DEFINE_SPEC(FAIAssistantEditorHostAccessTokenTest)

void FAIAssistantEditorHostAccessTokenTest::TestNoTokenForResponse(int32 StatusCode, const FString& Body)
{
	using namespace UE::AIAssistant::EditorHostAccessTokenTest::Private;

	FFixture Fixture;
	Fixture.Request();
	Fixture.CompleteMint(StatusCode, Body);

	if (TestEqual(TEXT("Answers"), Fixture.Answers.Num(), 1))
	{
		TestTrue(TEXT("NoToken"), Fixture.Answers[0].IsEmpty());
	}
	TestEqual(TEXT("ChangeCount"), Fixture.ChangeCount, 0);

	// Nothing was kept, so the next request starts over.
	Fixture.Request();
	TestEqual(TEXT("CodeRequests"), Fixture.Account.CodeRequests.Num(), 2);
}

void FAIAssistantEditorHostAccessTokenTest::Define()
{
	using namespace UE::AIAssistant;
	using namespace UE::AIAssistant::EditorHostAccessTokenTest::Private;

	Describe(TEXT("PKCE"), [this]
	{
		It(TEXT("makes the S256 challenge of RFC 7636's example"), [this]
		{
			const FString Challenge = MakePkceS256Challenge(TEXT("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk"));

			// Base64 is case-sensitive, and FString's default comparison is not.
			TestTrue(
				TEXT("Challenge"),
				Challenge.Equals(TEXT("E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM"), ESearchCase::CaseSensitive));
		});

		It(TEXT("makes a 43 character verifier without padding and its challenge"), [this]
		{
			const TOptional<FPkcePair> First = CreatePkcePair();
			const TOptional<FPkcePair> Second = CreatePkcePair();
			if (!TestTrue(TEXT("First"), First.IsSet()) || !TestTrue(TEXT("Second"), Second.IsSet()))
			{
				return;
			}

			TestEqual(TEXT("VerifierLength"), First->Verifier.Len(), 43);
			TestFalse(TEXT("VerifierPadded"), First->Verifier.Contains(TEXT("=")));
			TestFalse(TEXT("ChallengePadded"), First->Challenge.Contains(TEXT("=")));
			TestTrue(
				TEXT("ChallengeOfVerifier"),
				First->Challenge.Equals(MakePkceS256Challenge(First->Verifier), ESearchCase::CaseSensitive));
			TestFalse(
				TEXT("SameVerifierTwice"), First->Verifier.Equals(Second->Verifier, ESearchCase::CaseSensitive));
		});
	});

	// Fails in a build without the asset, which could make no token.
	It(TEXT("has the data asset that holds the client secret"), [this]
	{
		const UAIAssistantHostAccessTokenClientData* const Client = Cast<UAIAssistantHostAccessTokenClientData>(
			FSoftObjectPath(HostAccessTokenClientAssetPath).TryLoad());
		if (!TestNotNull(TEXT("Asset"), Client))
		{
			return;
		}

		// Only whether there is one: the secret itself must not reach the log.
		TestFalse(TEXT("ClientSecretEmpty"), Client->ClientSecret.IsEmpty());
	});

	It(TEXT("makes a token from the host's exchange code"), [this]
	{
		FFixture Fixture;
		const FString Token = MakeValidToken();

		Fixture.Request();
		if (!TestEqual(TEXT("CodeRequests"), Fixture.Account.CodeRequests.Num(), 1))
		{
			return;
		}
		const FEditorAccountExchangeCodeOptions& CodeRequest = Fixture.Account.CodeRequests[0];
		TestTrue(
			TEXT("ConsumingClientId"),
			CodeRequest.ConsumingClientId.Equals(AssistantClientId, ESearchCase::CaseSensitive));
		TestFalse(TEXT("CodeChallengeEmpty"), CodeRequest.CodeChallenge.IsEmpty());
		TestEqual(TEXT("AnswersBeforeCode"), Fixture.Answers.Num(), 0);

		Fixture.Account.CompleteCodeRequest(FakeExchangeCode);
		if (!TestEqual(TEXT("Redeems"), Fixture.Redeemer->Requests.Num(), 1))
		{
			return;
		}
		const FFakeRedeemer::FRequest& Redeem = Fixture.Redeemer->Requests[0];
		TestEqual(TEXT("ExchangeCode"), Redeem.ExchangeCode, FString(FakeExchangeCode));
		TestTrue(
			TEXT("VerifierMatchesChallenge"),
			MakePkceS256Challenge(Redeem.CodeVerifier).Equals(CodeRequest.CodeChallenge, ESearchCase::CaseSensitive));
		TestEqual(TEXT("AnswersBeforeRedeem"), Fixture.Answers.Num(), 0);

		Fixture.Redeemer->Complete(200, MakeResponse(Token));
		if (TestEqual(TEXT("Answers"), Fixture.Answers.Num(), 1))
		{
			TestTrue(TEXT("Token"), Fixture.Answers[0].Equals(Token, ESearchCase::CaseSensitive));
		}
		TestEqual(TEXT("ChangeCount"), Fixture.ChangeCount, 1);
	});

	It(TEXT("answers later requests with the token it holds"), [this]
	{
		FFixture Fixture;
		const FString Token = MakeValidToken();
		Fixture.Request();
		Fixture.CompleteMint(200, MakeResponse(Token));

		Fixture.Request();

		TestEqual(TEXT("CodeRequests"), Fixture.Account.CodeRequests.Num(), 1);
		if (TestEqual(TEXT("Answers"), Fixture.Answers.Num(), 2))
		{
			TestTrue(TEXT("Token"), Fixture.Answers[1].Equals(Token, ESearchCase::CaseSensitive));
		}
	});

	It(TEXT("takes the expiry from the token when the response has none"), [this]
	{
		FFixture Fixture;
		Fixture.Request();
		Fixture.CompleteMint(200, MakeResponse(MakeValidToken(), 0));

		// Held, so it had an expiry more than the margin away.
		Fixture.Request();

		TestEqual(TEXT("CodeRequests"), Fixture.Account.CodeRequests.Num(), 1);
		if (TestEqual(TEXT("Answers"), Fixture.Answers.Num(), 2))
		{
			TestFalse(TEXT("NoToken"), Fixture.Answers[1].IsEmpty());
		}
	});

	It(TEXT("makes no token while the host registers no account"), [this]
	{
		FFixture Fixture(false);

		Fixture.Request();

		if (TestEqual(TEXT("Answers"), Fixture.Answers.Num(), 1))
		{
			TestTrue(TEXT("NoToken"), Fixture.Answers[0].IsEmpty());
		}
		TestEqual(TEXT("Redeems"), Fixture.Redeemer->Requests.Num(), 0);
	});

	It(TEXT("makes no token while the host is signed out"), [this]
	{
		FFixture Fixture(true, false);

		Fixture.Request();

		if (TestEqual(TEXT("Answers"), Fixture.Answers.Num(), 1))
		{
			TestTrue(TEXT("NoToken"), Fixture.Answers[0].IsEmpty());
		}
		TestEqual(TEXT("CodeRequests"), Fixture.Account.CodeRequests.Num(), 0);
	});

	It(TEXT("makes a token once the host registers an account and signs in"), [this]
	{
		FFixture Fixture(false, false);
		Fixture.Account.Register();
		Fixture.Account.SetSignedIn(true);

		Fixture.Request();
		Fixture.CompleteMint(200, MakeResponse(MakeValidToken()));

		if (TestEqual(TEXT("Answers"), Fixture.Answers.Num(), 1))
		{
			TestFalse(TEXT("NoToken"), Fixture.Answers[0].IsEmpty());
		}
	});

	It(TEXT("makes a token when the host signs in, once told to make one when signed in"), [this]
	{
		FFixture Fixture(true, false);
		Fixture.HostAccessToken->MintWhenSignedIn();
		TestEqual(TEXT("CodeRequestsSignedOut"), Fixture.Account.CodeRequests.Num(), 0);

		Fixture.Account.SetSignedIn(true);
		TestEqual(TEXT("CodeRequestsSignedIn"), Fixture.Account.CodeRequests.Num(), 1);
		Fixture.CompleteMint(200, MakeResponse(MakeValidToken()));

		// The token is held, so the request needs no mint of its own.
		Fixture.Request();
		if (TestEqual(TEXT("Answers"), Fixture.Answers.Num(), 1))
		{
			TestFalse(TEXT("NoToken"), Fixture.Answers[0].IsEmpty());
		}
		TestEqual(TEXT("CodeRequests"), Fixture.Account.CodeRequests.Num(), 1);
	});

	It(TEXT("makes a token at once when told to make one while the host is signed in"), [this]
	{
		FFixture Fixture;

		Fixture.HostAccessToken->MintWhenSignedIn();

		TestEqual(TEXT("CodeRequests"), Fixture.Account.CodeRequests.Num(), 1);
	});

	It(TEXT("hands out the token it holds without making one"), [this]
	{
		FFixture Fixture;
		const FString Token = MakeValidToken();
		TestTrue(TEXT("NoTokenBeforeMint"), Fixture.HostAccessToken->GetToken().IsEmpty());
		TestEqual(TEXT("CodeRequestsBeforeMint"), Fixture.Account.CodeRequests.Num(), 0);

		Fixture.Request();
		Fixture.CompleteMint(200, MakeResponse(Token));

		TestTrue(TEXT("Token"), Fixture.HostAccessToken->GetToken().Equals(Token, ESearchCase::CaseSensitive));
	});

	It(TEXT("hands out no token that is about to expire"), [this]
	{
		FFixture Fixture;
		Fixture.Request();

		// Four minutes left, inside the five the consumer is promised.
		Fixture.CompleteMint(200, MakeResponse(MakeValidToken(), 240));

		TestTrue(TEXT("NoToken"), Fixture.HostAccessToken->GetToken().IsEmpty());
	});

	It(TEXT("replaces a token that expires soon, and hands it out until then"), [this]
	{
		FFixture Fixture;
		const FString ExpiringToken = MakeValidToken(1);
		const FString NewToken = MakeValidToken(2);
		Fixture.HostAccessToken->MintWhenSignedIn();

		// Eight minutes left: still handed out, but inside the ten in which it is replaced.
		Fixture.CompleteMint(200, MakeResponse(ExpiringToken, 480));
		Fixture.HostAccessToken->MintIfNeeded();
		TestEqual(TEXT("CodeRequests"), Fixture.Account.CodeRequests.Num(), 2);
		TestTrue(
			TEXT("ExpiringToken"),
			Fixture.HostAccessToken->GetToken().Equals(ExpiringToken, ESearchCase::CaseSensitive));

		Fixture.CompleteMint(200, MakeResponse(NewToken));
		TestTrue(TEXT("NewToken"), Fixture.HostAccessToken->GetToken().Equals(NewToken, ESearchCase::CaseSensitive));

		// The new token has two hours left, so nothing more is made.
		Fixture.HostAccessToken->MintIfNeeded();
		TestEqual(TEXT("CodeRequestsAfterRenewal"), Fixture.Account.CodeRequests.Num(), 2);
	});

	It(TEXT("tries again after a mint that failed"), [this]
	{
		// Ignored and not counted: a project's automation settings can drop warnings before they are counted.
		AddExpectedError(TEXT("No host access token"), EAutomationExpectedErrorFlags::Contains, -1);
		FFixture Fixture;
		Fixture.HostAccessToken->MintWhenSignedIn();
		Fixture.CompleteMint(500, FString());

		Fixture.HostAccessToken->MintIfNeeded();

		TestEqual(TEXT("CodeRequests"), Fixture.Account.CodeRequests.Num(), 2);
	});

	It(TEXT("stops trying on its own after three mints in a row failed"), [this]
	{
		AddExpectedError(TEXT("No host access token"), EAutomationExpectedErrorFlags::Contains, -1);
		FFixture Fixture;
		Fixture.HostAccessToken->MintWhenSignedIn();
		Fixture.CompleteMint(500, FString());
		Fixture.HostAccessToken->MintIfNeeded();
		Fixture.CompleteMint(500, FString());
		Fixture.HostAccessToken->MintIfNeeded();
		Fixture.CompleteMint(500, FString());
		TestEqual(TEXT("CodeRequests"), Fixture.Account.CodeRequests.Num(), 3);

		Fixture.HostAccessToken->MintIfNeeded();
		TestEqual(TEXT("CodeRequestsAfterThreeFailures"), Fixture.Account.CodeRequests.Num(), 3);

		// A request still makes one, and a token it gets starts the count again.
		Fixture.Request();
		TestEqual(TEXT("CodeRequestsAfterRequest"), Fixture.Account.CodeRequests.Num(), 4);
		Fixture.CompleteMint(200, MakeResponse(MakeValidToken(), 480));
		Fixture.HostAccessToken->MintIfNeeded();
		TestEqual(TEXT("CodeRequestsAfterToken"), Fixture.Account.CodeRequests.Num(), 5);
	});

	It(TEXT("tries on its own again after the host signs in again"), [this]
	{
		AddExpectedError(TEXT("No host access token"), EAutomationExpectedErrorFlags::Contains, -1);
		FFixture Fixture;
		Fixture.HostAccessToken->MintWhenSignedIn();
		Fixture.CompleteMint(500, FString());
		Fixture.HostAccessToken->MintIfNeeded();
		Fixture.CompleteMint(500, FString());
		Fixture.HostAccessToken->MintIfNeeded();
		Fixture.CompleteMint(500, FString());

		Fixture.Account.SetSignedIn(false);
		Fixture.Account.SetSignedIn(true);

		TestEqual(TEXT("CodeRequests"), Fixture.Account.CodeRequests.Num(), 4);
	});

	It(TEXT("makes no token when the host makes no exchange code"), [this]
	{
		AddExpectedError(TEXT("No host access token: the host made no exchange code"), EAutomationExpectedErrorFlags::Contains, 1);
		FFixture Fixture;
		Fixture.Request();

		Fixture.Account.CompleteCodeRequest(FString());

		if (TestEqual(TEXT("Answers"), Fixture.Answers.Num(), 1))
		{
			TestTrue(TEXT("NoToken"), Fixture.Answers[0].IsEmpty());
		}
		TestEqual(TEXT("Redeems"), Fixture.Redeemer->Requests.Num(), 0);
	});

	It(TEXT("makes no token when the redeem fails"), [this]
	{
		AddExpectedError(TEXT("No host access token: redeeming the exchange code failed"), EAutomationExpectedErrorFlags::Contains, 1);
		TestNoTokenForResponse(
			400, TEXT(R"json({"errorCode":"errors.com.epicgames.made_up","errorMessage":"Made up for a test."})json"));
	});

	It(TEXT("makes no token when the redeem does not complete"), [this]
	{
		AddExpectedError(TEXT("No host access token: redeeming the exchange code failed"), EAutomationExpectedErrorFlags::Contains, 1);
		TestNoTokenForResponse(0, FString());
	});

	It(TEXT("makes no token when the response has none"), [this]
	{
		AddExpectedError(TEXT("No host access token: the response has no access token"), EAutomationExpectedErrorFlags::Contains, 1);
		TestNoTokenForResponse(200, TEXT("{}"));
	});

	It(TEXT("refuses a token for another client"), [this]
	{
		AddExpectedError(TEXT("No host access token: the access token is for another client"), EAutomationExpectedErrorFlags::Contains, 1);
		TestNoTokenForResponse(200, MakeResponse(MakeToken(TEXT("made-up-other-client"), TEXT("epic_id"))));
	});

	It(TEXT("refuses a token for a client whose id differs by case"), [this]
	{
		AddExpectedError(TEXT("No host access token: the access token is for another client"), EAutomationExpectedErrorFlags::Contains, 1);
		TestNoTokenForResponse(200, MakeResponse(MakeToken(FString(AssistantClientId).ToLower(), TEXT("epic_id"))));
	});

	It(TEXT("refuses a token of another type"), [this]
	{
		AddExpectedError(TEXT("No host access token: the access token is not an Epic account token"), EAutomationExpectedErrorFlags::Contains, 1);
		TestNoTokenForResponse(200, MakeResponse(MakeToken(AssistantClientId, TEXT("s2s"))));
	});

	It(TEXT("refuses a token that is not a JSON Web Token"), [this]
	{
		AddExpectedError(TEXT("No host access token: the access token is not a JSON Web Token"), EAutomationExpectedErrorFlags::Contains, 1);
		TestNoTokenForResponse(200, MakeResponse(TEXT("made-up-opaque-token")));
	});

	It(TEXT("answers requests made during a mint with that mint's token"), [this]
	{
		FFixture Fixture;
		const FString Token = MakeValidToken();

		Fixture.Request();
		Fixture.Request();
		Fixture.Account.CompleteCodeRequest(FakeExchangeCode);
		Fixture.Request();
		TestEqual(TEXT("CodeRequests"), Fixture.Account.CodeRequests.Num(), 1);
		TestEqual(TEXT("Redeems"), Fixture.Redeemer->Requests.Num(), 1);
		TestEqual(TEXT("AnswersBeforeRedeem"), Fixture.Answers.Num(), 0);

		Fixture.Redeemer->Complete(200, MakeResponse(Token));

		if (TestEqual(TEXT("Answers"), Fixture.Answers.Num(), 3))
		{
			for (const FString& Answer : Fixture.Answers)
			{
				TestTrue(TEXT("Token"), Answer.Equals(Token, ESearchCase::CaseSensitive));
			}
		}
		TestEqual(TEXT("ChangeCount"), Fixture.ChangeCount, 1);
	});

	It(TEXT("discards a mint the host signed out during"), [this]
	{
		FFixture Fixture;
		Fixture.Request();
		Fixture.Account.CompleteCodeRequest(FakeExchangeCode);

		Fixture.Account.SetSignedIn(false);
		if (TestEqual(TEXT("AnswersAfterSignOut"), Fixture.Answers.Num(), 1))
		{
			TestTrue(TEXT("NoToken"), Fixture.Answers[0].IsEmpty());
		}

		// The token of the user who signed out arrives late, after another has signed in.
		Fixture.Account.SetSignedIn(true);
		Fixture.Redeemer->Complete(200, MakeResponse(MakeValidToken(1)));
		TestEqual(TEXT("ChangeCount"), Fixture.ChangeCount, 0);

		// Not held: the next request makes a token for the user signed in now.
		const FString NewToken = MakeValidToken(2);
		Fixture.Request();
		TestEqual(TEXT("CodeRequests"), Fixture.Account.CodeRequests.Num(), 2);
		Fixture.CompleteMint(200, MakeResponse(NewToken));
		if (TestEqual(TEXT("Answers"), Fixture.Answers.Num(), 2))
		{
			TestTrue(TEXT("NewToken"), Fixture.Answers[1].Equals(NewToken, ESearchCase::CaseSensitive));
		}
	});

	It(TEXT("keeps a mint going through a change that leaves the host signed in"), [this]
	{
		FFixture Fixture;
		Fixture.Request();

		Fixture.Account.SetSignedIn(true);
		Fixture.CompleteMint(200, MakeResponse(MakeValidToken()));

		if (TestEqual(TEXT("Answers"), Fixture.Answers.Num(), 1))
		{
			TestFalse(TEXT("NoToken"), Fixture.Answers[0].IsEmpty());
		}
	});

	It(TEXT("drops the token when the host signs out"), [this]
	{
		FFixture Fixture;
		Fixture.Request();
		Fixture.CompleteMint(200, MakeResponse(MakeValidToken()));

		Fixture.Account.SetSignedIn(false);
		TestEqual(TEXT("ChangeCount"), Fixture.ChangeCount, 2);

		Fixture.Request();
		if (TestEqual(TEXT("Answers"), Fixture.Answers.Num(), 2))
		{
			TestTrue(TEXT("NoToken"), Fixture.Answers[1].IsEmpty());
		}
	});

	It(TEXT("drops the token when the host unregisters its account"), [this]
	{
		FFixture Fixture;
		Fixture.Request();
		Fixture.CompleteMint(200, MakeResponse(MakeValidToken()));

		Fixture.Account.Unregister();
		TestEqual(TEXT("ChangeCount"), Fixture.ChangeCount, 2);
		TestFalse(TEXT("StillBound"), Fixture.Account.ChangedDelegate.IsBound());

		Fixture.Request();
		if (TestEqual(TEXT("Answers"), Fixture.Answers.Num(), 2))
		{
			TestTrue(TEXT("NoToken"), Fixture.Answers[1].IsEmpty());
		}
	});

	It(TEXT("makes a new token when the one it holds is about to expire"), [this]
	{
		FFixture Fixture;
		const FString ExpiringToken = MakeValidToken(1);
		const FString NewToken = MakeValidToken(2);
		Fixture.Request();

		// Four minutes left, inside the five the consumer is promised.
		Fixture.CompleteMint(200, MakeResponse(ExpiringToken, 240));
		if (TestEqual(TEXT("AnswersToFirst"), Fixture.Answers.Num(), 1))
		{
			TestTrue(TEXT("ExpiringToken"), Fixture.Answers[0].Equals(ExpiringToken, ESearchCase::CaseSensitive));
		}

		Fixture.Request();
		TestEqual(TEXT("CodeRequests"), Fixture.Account.CodeRequests.Num(), 2);
		Fixture.CompleteMint(200, MakeResponse(NewToken));
		if (TestEqual(TEXT("Answers"), Fixture.Answers.Num(), 2))
		{
			TestTrue(TEXT("NewToken"), Fixture.Answers[1].Equals(NewToken, ESearchCase::CaseSensitive));
		}
	});

	It(TEXT("makes a new token after the one it holds is invalidated"), [this]
	{
		FFixture Fixture;
		const FString NewToken = MakeValidToken(2);
		Fixture.Request();
		Fixture.CompleteMint(200, MakeResponse(MakeValidToken(1)));

		Fixture.HostAccessToken->Invalidate();
		TestEqual(TEXT("ChangeCount"), Fixture.ChangeCount, 2);

		Fixture.Request();
		TestEqual(TEXT("CodeRequests"), Fixture.Account.CodeRequests.Num(), 2);
		Fixture.CompleteMint(200, MakeResponse(NewToken));
		if (TestEqual(TEXT("Answers"), Fixture.Answers.Num(), 2))
		{
			TestTrue(TEXT("NewToken"), Fixture.Answers[1].Equals(NewToken, ESearchCase::CaseSensitive));
		}
	});

	It(TEXT("discards a mint in flight when invalidated"), [this]
	{
		FFixture Fixture;
		Fixture.Request();
		Fixture.Account.CompleteCodeRequest(FakeExchangeCode);

		Fixture.HostAccessToken->Invalidate();
		if (TestEqual(TEXT("Answers"), Fixture.Answers.Num(), 1))
		{
			TestTrue(TEXT("NoToken"), Fixture.Answers[0].IsEmpty());
		}

		Fixture.Redeemer->Complete(200, MakeResponse(MakeValidToken()));
		Fixture.Request();
		TestEqual(TEXT("CodeRequests"), Fixture.Account.CodeRequests.Num(), 2);
	});

	It(TEXT("answers waiting requests and ignores a late response once destroyed"), [this]
	{
		FFixture Fixture;
		Fixture.Request();
		Fixture.Account.CompleteCodeRequest(FakeExchangeCode);

		Fixture.HostAccessToken.Reset();
		if (TestEqual(TEXT("Answers"), Fixture.Answers.Num(), 1))
		{
			TestTrue(TEXT("NoToken"), Fixture.Answers[0].IsEmpty());
		}
		// The host sign-in outlives it and must not call it again.
		TestFalse(TEXT("StillBound"), Fixture.HostSignIn->OnChanged().IsBound());

		Fixture.Redeemer->Complete(200, MakeResponse(MakeValidToken()));
		TestEqual(TEXT("AnswersAfterResponse"), Fixture.Answers.Num(), 1);
	});

	It(TEXT("drops the token when the host registers another signed-in account in its place"), [this]
	{
		FFixture Fixture;
		Fixture.Request();
		Fixture.CompleteMint(200, MakeResponse(MakeValidToken(1)));

		// Registered first, so the host is never without an account and never signed out.
		FFakeEditorAccount OtherAccount;
		OtherAccount.bIsSignedIn = true;
		OtherAccount.Register();
		Fixture.Account.Unregister();
		TestEqual(TEXT("ChangeCount"), Fixture.ChangeCount, 2);

		// Not held: the next request makes a token from the account registered now.
		const FString NewToken = MakeValidToken(2);
		Fixture.Request();
		TestEqual(TEXT("CodeRequests"), Fixture.Account.CodeRequests.Num(), 1);
		if (TestEqual(TEXT("OtherCodeRequests"), OtherAccount.CodeRequests.Num(), 1))
		{
			OtherAccount.CompleteCodeRequest(FakeExchangeCode);
			Fixture.Redeemer->Complete(200, MakeResponse(NewToken));
		}
		if (TestEqual(TEXT("Answers"), Fixture.Answers.Num(), 2))
		{
			TestTrue(TEXT("NewToken"), Fixture.Answers[1].Equals(NewToken, ESearchCase::CaseSensitive));
		}
	});

	It(TEXT("discards a mint the host registered another signed-in account during"), [this]
	{
		FFixture Fixture;
		Fixture.Request();
		Fixture.Account.CompleteCodeRequest(FakeExchangeCode);

		FFakeEditorAccount OtherAccount;
		OtherAccount.bIsSignedIn = true;
		OtherAccount.Register();
		Fixture.Account.Unregister();
		if (TestEqual(TEXT("AnswersAfterChange"), Fixture.Answers.Num(), 1))
		{
			TestTrue(TEXT("NoToken"), Fixture.Answers[0].IsEmpty());
		}

		// The token of the account that was unregistered arrives late.
		Fixture.Redeemer->Complete(200, MakeResponse(MakeValidToken(1)));
		TestEqual(TEXT("ChangeCount"), Fixture.ChangeCount, 0);
		TestEqual(TEXT("AnswersAfterResponse"), Fixture.Answers.Num(), 1);

		// Not held: the next request makes a token from the account registered now.
		Fixture.Request();
		TestEqual(TEXT("CodeRequests"), Fixture.Account.CodeRequests.Num(), 1);
		TestEqual(TEXT("OtherCodeRequests"), OtherAccount.CodeRequests.Num(), 1);
	});
}

#endif
