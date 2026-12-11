// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/Platform.h"

// Desktop only until the cases are run on the console OSSTests lanes that also use the Null subsystem.
#if PLATFORM_DESKTOP

#include "TestDriver.h"
#include "TestUtilities.h"

#include "OnlineSubsystemCatchHelper.h"
#include "Misc/ScopeExit.h"

#include "Helpers/Session/SessionCreateSessionHelper.h"
#include "Helpers/Session/SessionDestroySessionHelper.h"
#include "Helpers/Session/SessionNullJoinHelper.h"

// Null-only OSSv1 JoinSession / GetResolvedConnectString cases. [.NULL] keeps them from being generated
// for other subsystems, and each case also skips at runtime when it is not running on Null.
// The search result is built in-process from the hosted session (its Session copies the host's
// FNamedOnlineSession), so no LAN search is involved. The host does not advertise, so no LAN beacon is started.

#define SESSION_TAG "[suite_session]"
#define EG_SESSION_NULL_JOIN_TAG SESSION_TAG "[sessionnulljoin][.NULL]"

#define SESSION_TEST_CASE(x, ...) ONLINESUBSYSTEM_TEST_CASE(x, SESSION_TAG __VA_ARGS__)

#define SESSION_NULL_JOIN_REQUIRE_NULL() \
	if (GetSubsystem() != TEXT("NULL")) \
	{ \
		SKIP("Null-only case: expectations pin FOnlineSessionNull join behaviour"); \
	}

namespace SessionNullJoinTests
{
	static FName MakeSessionName(const TCHAR* Prefix)
	{
		return FName(FString::Printf(TEXT("%s_%s"), Prefix, *FTestUtilities::GetUniqueTestString()));
	}

	static FOnlineSessionSettings MakeHostSettings()
	{
		FOnlineSessionSettings Settings;
		Settings.bShouldAdvertise = false;
		Settings.bIsLANMatch = false;
		Settings.NumPublicConnections = 2;
		return Settings;
	}

	/** Copies the hosted session into a search result, the way a search would hand it to a client. */
	static void BuildSearchResultFromHost(IOnlineSubsystem* OnlineSubsystem, FName HostSessionName, TSharedPtr<FOnlineSessionSearchResult>& OutSearchResult)
	{
		IOnlineSessionPtr SessionInt = OnlineSubsystem->GetSessionInterface();
		REQUIRE(SessionInt.IsValid());
		FNamedOnlineSession* HostSession = SessionInt->GetNamedSession(HostSessionName);
		REQUIRE(HostSession != nullptr);
		REQUIRE(HostSession->SessionInfo.IsValid());
		REQUIRE(HostSession->SessionInfo->IsValid());
		REQUIRE(!HostSession->GetSessionIdStr().IsEmpty());

		OutSearchResult = MakeShared<FOnlineSessionSearchResult>();
		OutSearchResult->Session = *HostSession;
	}

	/** Destroys any of the named sessions that still exist, so a failed REQUIRE or a timeout does not leave them behind. */
	static void DestroyRemainingSessions(IOnlineSubsystem* OnlineSubsystem, const TArray<FName>& SessionNames)
	{
		if (OnlineSubsystem == nullptr)
		{
			return;
		}
		IOnlineSessionPtr SessionInt = OnlineSubsystem->GetSessionInterface();
		if (!SessionInt.IsValid())
		{
			return;
		}
		for (const FName& SessionName : SessionNames)
		{
			if (SessionInt->GetNamedSession(SessionName) != nullptr)
			{
				SessionInt->DestroySession(SessionName);
			}
		}
	}
}

SESSION_TEST_CASE("SubsystemNull. Verify JoinSession with a search result copied from the host creates the joined named session", EG_SESSION_NULL_JOIN_TAG)
{
	SESSION_NULL_JOIN_REQUIRE_NULL();

	const int32 LocalUserNum = 0;
	const FName HostSessionName = SessionNullJoinTests::MakeSessionName(TEXT("NullJoinHost"));
	const FName JoinSessionName = SessionNullJoinTests::MakeSessionName(TEXT("NullJoinClient"));
	TSharedPtr<FOnlineSessionSearchResult> SearchResult;
	ON_SCOPE_EXIT{ SessionNullJoinTests::DestroyRemainingSessions(GetSubsystemPtr(), { JoinSessionName, HostSessionName }); };

	GetLoginPipeline(1)
		.EmplaceStep<FSessionCreateSessionStep>(LocalUserNum, HostSessionName, SessionNullJoinTests::MakeHostSettings())
		.EmplaceLambda([&HostSessionName, &JoinSessionName, &SearchResult](IOnlineSubsystem* OnlineSubsystem)
			{
				SessionNullJoinTests::BuildSearchResultFromHost(OnlineSubsystem, HostSessionName, SearchResult);
				// The search result advertises, so the joined copy's bShouldAdvertise == false comes from JoinSession.
				SearchResult->Session.SessionSettings.bShouldAdvertise = true;
				// The search result is a value copy: the write leaves the host session unaffected.
				FNamedOnlineSession* HostSession = OnlineSubsystem->GetSessionInterface()->GetNamedSession(HostSessionName);
				REQUIRE(HostSession != nullptr);
				CHECK(HostSession->SessionSettings.bShouldAdvertise == false);
				// The joined name is free before the join.
				CHECK(OnlineSubsystem->GetSessionInterface()->GetNamedSession(JoinSessionName) == nullptr);
			})
		.EmplaceStep<FSessionNullJoinStep>(LocalUserNum, JoinSessionName, &SearchResult, [&JoinSessionName](const FSessionNullJoinStep::FResult& Result)
			{
				CHECK(Result.bCallReturned);
				CHECK(Result.NumDelegateCalls == 1);
				CHECK(Result.DelegateSessionName == JoinSessionName);
				CHECK(Result.DelegateResult == EOnJoinSessionCompleteResult::Success);
			})
		.EmplaceLambda([&HostSessionName, &JoinSessionName](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineSessionPtr SessionInt = OnlineSubsystem->GetSessionInterface();
				FNamedOnlineSession* HostSession = SessionInt->GetNamedSession(HostSessionName);
				FNamedOnlineSession* JoinedSession = SessionInt->GetNamedSession(JoinSessionName);
				REQUIRE(HostSession != nullptr);
				REQUIRE(JoinedSession != nullptr);
				CHECK(JoinedSession != HostSession);
				CHECK(JoinedSession->SessionName == JoinSessionName);
				REQUIRE(JoinedSession->SessionInfo.IsValid());
				CHECK(JoinedSession->SessionInfo->IsValid());
				CHECK(JoinedSession->GetSessionIdStr() == HostSession->GetSessionIdStr());
				// Pins current FOnlineSessionNull::JoinLANSession behaviour (state set to Pending); open question for the subsystem owner.
				CHECK(JoinedSession->SessionState == EOnlineSessionState::Pending);
				CHECK(SessionInt->GetSessionState(JoinSessionName) == EOnlineSessionState::Pending);
				// Pins current FOnlineSessionNull::JoinSession behaviour (joined copy is not hosting, advertising turned off although the search result advertises); open question for the subsystem owner.
				CHECK(JoinedSession->bHosting == false);
				CHECK(JoinedSession->SessionSettings.bShouldAdvertise == false);
				CHECK(HostSession->bHosting == true);
			})
		.EmplaceStep<FSessionDestroySessionStep>(JoinSessionName)
		.EmplaceStep<FSessionDestroySessionStep>(HostSessionName);

	RunToCompletion();
}

SESSION_TEST_CASE("SubsystemNull. Verify GetResolvedConnectString for a joined session matches the search result and the host", EG_SESSION_NULL_JOIN_TAG)
{
	SESSION_NULL_JOIN_REQUIRE_NULL();

	const int32 LocalUserNum = 0;
	const FName HostSessionName = SessionNullJoinTests::MakeSessionName(TEXT("NullConnectHost"));
	const FName JoinSessionName = SessionNullJoinTests::MakeSessionName(TEXT("NullConnectClient"));
	TSharedPtr<FOnlineSessionSearchResult> SearchResult;
	ON_SCOPE_EXIT{ SessionNullJoinTests::DestroyRemainingSessions(GetSubsystemPtr(), { JoinSessionName, HostSessionName }); };

	GetLoginPipeline(1)
		.EmplaceStep<FSessionCreateSessionStep>(LocalUserNum, HostSessionName, SessionNullJoinTests::MakeHostSettings())
		.EmplaceLambda([&HostSessionName, &SearchResult](IOnlineSubsystem* OnlineSubsystem)
			{
				SessionNullJoinTests::BuildSearchResultFromHost(OnlineSubsystem, HostSessionName, SearchResult);
			})
		.EmplaceStep<FSessionNullJoinStep>(LocalUserNum, JoinSessionName, &SearchResult, [](const FSessionNullJoinStep::FResult& Result)
			{
				REQUIRE(Result.bCallReturned);
				REQUIRE(Result.NumDelegateCalls == 1);
				REQUIRE(Result.DelegateResult == EOnJoinSessionCompleteResult::Success);
			})
		.EmplaceLambda([&HostSessionName, &JoinSessionName, &SearchResult](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineSessionPtr SessionInt = OnlineSubsystem->GetSessionInterface();

				FString JoinedConnectString;
				CHECK(SessionInt->GetResolvedConnectString(JoinSessionName, JoinedConnectString, NAME_GamePort));
				CHECK(!JoinedConnectString.IsEmpty());

				FString SearchResultConnectString;
				CHECK(SessionInt->GetResolvedConnectString(*SearchResult, NAME_GamePort, SearchResultConnectString));
				CHECK(!SearchResultConnectString.IsEmpty());
				CHECK(SearchResultConnectString == JoinedConnectString);

				// The joined session copies the host address, so the host's own string is the same.
				FString HostConnectString;
				CHECK(SessionInt->GetResolvedConnectString(HostSessionName, HostConnectString, NAME_GamePort));
				CHECK(HostConnectString == JoinedConnectString);
			})
		.EmplaceStep<FSessionDestroySessionStep>(JoinSessionName)
		.EmplaceStep<FSessionDestroySessionStep>(HostSessionName);

	RunToCompletion();
}

SESSION_TEST_CASE("SubsystemNull. Verify JoinSession twice under the same name fails the second join and keeps the first", EG_SESSION_NULL_JOIN_TAG)
{
	SESSION_NULL_JOIN_REQUIRE_NULL();

	const int32 LocalUserNum = 0;
	const FName HostSessionName = SessionNullJoinTests::MakeSessionName(TEXT("NullJoinTwiceHost"));
	const FName OtherHostSessionName = SessionNullJoinTests::MakeSessionName(TEXT("NullJoinTwiceOtherHost"));
	const FName JoinSessionName = SessionNullJoinTests::MakeSessionName(TEXT("NullJoinTwiceClient"));
	TSharedPtr<FOnlineSessionSearchResult> SearchResult;
	TSharedPtr<FOnlineSessionSearchResult> OtherSearchResult;
	FString FirstJoinSessionId;
	FString FirstJoinConnectString;
	ON_SCOPE_EXIT{ SessionNullJoinTests::DestroyRemainingSessions(GetSubsystemPtr(), { JoinSessionName, OtherHostSessionName, HostSessionName }); };

	GetLoginPipeline(1)
		.EmplaceStep<FSessionCreateSessionStep>(LocalUserNum, HostSessionName, SessionNullJoinTests::MakeHostSettings())
		.EmplaceStep<FSessionCreateSessionStep>(LocalUserNum, OtherHostSessionName, SessionNullJoinTests::MakeHostSettings())
		.EmplaceLambda([&HostSessionName, &OtherHostSessionName, &SearchResult, &OtherSearchResult](IOnlineSubsystem* OnlineSubsystem)
			{
				SessionNullJoinTests::BuildSearchResultFromHost(OnlineSubsystem, HostSessionName, SearchResult);
				SessionNullJoinTests::BuildSearchResultFromHost(OnlineSubsystem, OtherHostSessionName, OtherSearchResult);
				// The two hosted sessions have different ids, so the second join could not leave the same id by accident.
				REQUIRE(SearchResult->GetSessionIdStr() != OtherSearchResult->GetSessionIdStr());
			})
		// Positive control: the first join under this name succeeds.
		.EmplaceStep<FSessionNullJoinStep>(LocalUserNum, JoinSessionName, &SearchResult, [&JoinSessionName](const FSessionNullJoinStep::FResult& Result)
			{
				CHECK(Result.bCallReturned);
				CHECK(Result.NumDelegateCalls == 1);
				CHECK(Result.DelegateSessionName == JoinSessionName);
				CHECK(Result.DelegateResult == EOnJoinSessionCompleteResult::Success);
			})
		.EmplaceLambda([&JoinSessionName, &SearchResult, &FirstJoinSessionId, &FirstJoinConnectString](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineSessionPtr SessionInt = OnlineSubsystem->GetSessionInterface();
				FNamedOnlineSession* JoinedSession = SessionInt->GetNamedSession(JoinSessionName);
				REQUIRE(JoinedSession != nullptr);
				FirstJoinSessionId = JoinedSession->GetSessionIdStr();
				CHECK(FirstJoinSessionId == SearchResult->GetSessionIdStr());
				REQUIRE(SessionInt->GetResolvedConnectString(JoinSessionName, FirstJoinConnectString, NAME_GamePort));
			})
		// Negative: a second join under the same name, with a different session, fails.
		.EmplaceStep<FSessionNullJoinStep>(LocalUserNum, JoinSessionName, &OtherSearchResult, [&JoinSessionName](const FSessionNullJoinStep::FResult& Result)
			{
				CHECK(Result.bCallReturned == false);
				CHECK(Result.NumDelegateCalls == 1);
				CHECK(Result.DelegateSessionName == JoinSessionName);
				CHECK(Result.DelegateResult == EOnJoinSessionCompleteResult::UnknownError);
			})
		.EmplaceLambda([&JoinSessionName, &FirstJoinSessionId, &FirstJoinConnectString](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineSessionPtr SessionInt = OnlineSubsystem->GetSessionInterface();
				FNamedOnlineSession* JoinedSession = SessionInt->GetNamedSession(JoinSessionName);
				REQUIRE(JoinedSession != nullptr);
				CHECK(JoinedSession->GetSessionIdStr() == FirstJoinSessionId);
				CHECK(JoinedSession->SessionState == EOnlineSessionState::Pending);
				FString ConnectStringAfter;
				CHECK(SessionInt->GetResolvedConnectString(JoinSessionName, ConnectStringAfter, NAME_GamePort));
				CHECK(ConnectStringAfter == FirstJoinConnectString);
			})
		.EmplaceStep<FSessionDestroySessionStep>(JoinSessionName)
		.EmplaceStep<FSessionDestroySessionStep>(OtherHostSessionName)
		.EmplaceStep<FSessionDestroySessionStep>(HostSessionName);

	RunToCompletion();
}

SESSION_TEST_CASE("SubsystemNull. Verify JoinSession with a search result without session info fails and leaves no named session", EG_SESSION_NULL_JOIN_TAG)
{
	SESSION_NULL_JOIN_REQUIRE_NULL();

	const int32 LocalUserNum = 0;
	const FName HostSessionName = SessionNullJoinTests::MakeSessionName(TEXT("NullJoinNoInfoHost"));
	const FName JoinSessionName = SessionNullJoinTests::MakeSessionName(TEXT("NullJoinNoInfoClient"));
	TSharedPtr<FOnlineSessionSearchResult> SearchResult;
	TSharedPtr<FOnlineSessionSearchResult> NoInfoSearchResult;
	ON_SCOPE_EXIT{ SessionNullJoinTests::DestroyRemainingSessions(GetSubsystemPtr(), { JoinSessionName, HostSessionName }); };

	GetLoginPipeline(1)
		.EmplaceStep<FSessionCreateSessionStep>(LocalUserNum, HostSessionName, SessionNullJoinTests::MakeHostSettings())
		.EmplaceLambda([&HostSessionName, &SearchResult, &NoInfoSearchResult](IOnlineSubsystem* OnlineSubsystem)
			{
				SessionNullJoinTests::BuildSearchResultFromHost(OnlineSubsystem, HostSessionName, SearchResult);
				// Same session copy, with the session info removed.
				NoInfoSearchResult = MakeShared<FOnlineSessionSearchResult>(*SearchResult);
				NoInfoSearchResult->Session.SessionInfo.Reset();
				REQUIRE(SearchResult->Session.SessionInfo.IsValid());
			})
		// Negative: no session info, so the join fails.
		.EmplaceStep<FSessionNullJoinStep>(LocalUserNum, JoinSessionName, &NoInfoSearchResult, [&JoinSessionName](const FSessionNullJoinStep::FResult& Result)
			{
				CHECK(Result.bCallReturned == false);
				CHECK(Result.NumDelegateCalls == 1);
				CHECK(Result.DelegateSessionName == JoinSessionName);
				CHECK(Result.DelegateResult == EOnJoinSessionCompleteResult::UnknownError);
			})
		.EmplaceLambda([&JoinSessionName](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineSessionPtr SessionInt = OnlineSubsystem->GetSessionInterface();
				CHECK(SessionInt->GetNamedSession(JoinSessionName) == nullptr);
				CHECK(SessionInt->GetSessionState(JoinSessionName) == EOnlineSessionState::NoSession);
			})
		// Positive control: the same name with the full search result joins, so the failed join left the name free.
		.EmplaceStep<FSessionNullJoinStep>(LocalUserNum, JoinSessionName, &SearchResult, [&JoinSessionName](const FSessionNullJoinStep::FResult& Result)
			{
				CHECK(Result.bCallReturned);
				CHECK(Result.NumDelegateCalls == 1);
				CHECK(Result.DelegateSessionName == JoinSessionName);
				CHECK(Result.DelegateResult == EOnJoinSessionCompleteResult::Success);
			})
		.EmplaceLambda([&JoinSessionName, &SearchResult](IOnlineSubsystem* OnlineSubsystem)
			{
				FNamedOnlineSession* JoinedSession = OnlineSubsystem->GetSessionInterface()->GetNamedSession(JoinSessionName);
				REQUIRE(JoinedSession != nullptr);
				CHECK(JoinedSession->GetSessionIdStr() == SearchResult->GetSessionIdStr());
			})
		.EmplaceStep<FSessionDestroySessionStep>(JoinSessionName)
		.EmplaceStep<FSessionDestroySessionStep>(HostSessionName);

	RunToCompletion();
}

SESSION_TEST_CASE("SubsystemNull. Verify GetResolvedConnectString for an unknown session name returns false", EG_SESSION_NULL_JOIN_TAG)
{
	SESSION_NULL_JOIN_REQUIRE_NULL();

	const int32 LocalUserNum = 0;
	const FName HostSessionName = SessionNullJoinTests::MakeSessionName(TEXT("NullConnectUnknownHost"));
	const FName UnknownSessionName = SessionNullJoinTests::MakeSessionName(TEXT("NullConnectUnknown"));
	ON_SCOPE_EXIT{ SessionNullJoinTests::DestroyRemainingSessions(GetSubsystemPtr(), { HostSessionName }); };

	GetLoginPipeline(1)
		.EmplaceStep<FSessionCreateSessionStep>(LocalUserNum, HostSessionName, SessionNullJoinTests::MakeHostSettings())
		.EmplaceLambda([&HostSessionName, &UnknownSessionName](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineSessionPtr SessionInt = OnlineSubsystem->GetSessionInterface();

				// Positive control: a session that exists resolves.
				FString HostConnectString;
				CHECK(SessionInt->GetResolvedConnectString(HostSessionName, HostConnectString, NAME_GamePort));
				CHECK(!HostConnectString.IsEmpty());

				// Negative: a name with no session does not.
				REQUIRE(SessionInt->GetNamedSession(UnknownSessionName) == nullptr);
				FString UnknownConnectString;
				CHECK(SessionInt->GetResolvedConnectString(UnknownSessionName, UnknownConnectString, NAME_GamePort) == false);
				// Pins current FOnlineSessionNull::GetResolvedConnectString behaviour (output left untouched on failure); open question for the subsystem owner.
				CHECK(UnknownConnectString.IsEmpty());
			})
		.EmplaceStep<FSessionDestroySessionStep>(HostSessionName);

	RunToCompletion();
}

#endif // PLATFORM_DESKTOP
