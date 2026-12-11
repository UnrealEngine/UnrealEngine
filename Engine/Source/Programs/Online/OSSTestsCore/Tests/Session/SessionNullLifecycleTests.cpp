// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/Platform.h"

// Desktop only until the cases are run on the console OSSTests lanes that also use the Null subsystem.
#if PLATFORM_DESKTOP

#include "TestDriver.h"
#include "TestUtilities.h"

#include "Interfaces/OnlineIdentityInterface.h"

#include "Misc/ScopeExit.h"

#include "OnlineSubsystemCatchHelper.h"

#include "Helpers/Session/SessionNullLifecycleHelper.h"

// Null-only OSSv1 session lifecycle cases (UpdateSession, StartSession/EndSession, DestroySession,
// RegisterPlayer/UnregisterPlayer, IsPlayerInSession). [.NULL] keeps them from being generated for other subsystems,
// and each case also skips at runtime when it is not running on Null.
// FOnlineSessionNull completes these calls synchronously; the expected values pin its current behaviour.

#define SESSION_TAG "[suite_session]"
#define EG_SESSION_NULL_LIFECYCLE_TAG SESSION_TAG "[sessionnulllifecycle][.NULL]"

#define SESSION_NULL_LIFECYCLE_TEST_CASE(x, ...) ONLINESUBSYSTEM_TEST_CASE(x, SESSION_TAG __VA_ARGS__)

#define SESSION_NULL_LIFECYCLE_REQUIRE_NULL() \
	if (!GetSubsystem().Equals(TEXT("NULL"), ESearchCase::IgnoreCase)) \
	{ \
		SKIP("Null-only case: expectations pin FOnlineSessionNull behaviour"); \
	}

namespace SessionNullLifecycle
{
	using EOp = ESessionNullLifecycleOp;

	FName CustomSettingKey()
	{
		return FName(TEXT("SessionNullLifecycleKey"));
	}

	FName MakeSessionName(const TCHAR* Suffix)
	{
		return FName(FString::Printf(TEXT("SessionNullLifecycle_%s_%s"), Suffix, *FTestUtilities::GetUniqueTestString()));
	}

	// Not advertised and not LAN, so no LAN beacon is involved.
	FOnlineSessionSettings MakeSettings(int32 NumPublicConnections, const FString& CustomValue)
	{
		FOnlineSessionSettings Settings;
		Settings.NumPublicConnections = NumPublicConnections;
		Settings.NumPrivateConnections = 0;
		Settings.bShouldAdvertise = false;
		Settings.bIsLANMatch = false;
		Settings.bUsesPresence = false;
		Settings.bAllowJoinViaPresence = false;
		Settings.Set(CustomSettingKey(), CustomValue, EOnlineDataAdvertisementType::DontAdvertise);
		return Settings;
	}

	FString GetCustomValue(const FOnlineSessionSettings& Settings)
	{
		FString Value;
		Settings.Get(CustomSettingKey(), Value);
		return Value;
	}
}

SESSION_NULL_LIFECYCLE_TEST_CASE("SubsystemNull. Verify UpdateSession replaces NumPublicConnections and a custom setting", EG_SESSION_NULL_LIFECYCLE_TAG)
{
	SESSION_NULL_LIFECYCLE_REQUIRE_NULL();
	using namespace SessionNullLifecycle;

	const FName SessionName = MakeSessionName(TEXT("Update"));
	const FOnlineSessionSettings OldSettings = MakeSettings(2, TEXT("OldValue"));
	const FOnlineSessionSettings NewSettings = MakeSettings(5, TEXT("NewValue"));
	ON_SCOPE_EXIT{ DestroyIfPresent(GetSubsystemPtr(), SessionName); };

	GetPipeline()
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Create, SessionName, true, true, true, OldSettings)
		.EmplaceLambda([SessionName](IOnlineSubsystem* OnlineSubsystem)
			{
				// Positive control: the old values are in place before the update.
				FOnlineSessionSettings* Settings = OnlineSubsystem->GetSessionInterface()->GetSessionSettings(SessionName);
				REQUIRE(Settings != nullptr);
				CHECK(Settings->NumPublicConnections == 2);
				CHECK(GetCustomValue(*Settings) == TEXT("OldValue"));
			})
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Update, SessionName, true, true, true, NewSettings)
		.EmplaceLambda([SessionName](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineSessionPtr SessionPtr = OnlineSubsystem->GetSessionInterface();
				FOnlineSessionSettings* Settings = SessionPtr->GetSessionSettings(SessionName);
				REQUIRE(Settings != nullptr);
				CHECK(Settings->NumPublicConnections == 5);
				CHECK(GetCustomValue(*Settings) == TEXT("NewValue"));

				// Pins current FOnlineSessionNull::UpdateSession behaviour: only SessionSettings is replaced, NumOpenPublicConnections keeps its value; open question for the subsystem owner.
				FNamedOnlineSession* Session = SessionPtr->GetNamedSession(SessionName);
				REQUIRE(Session != nullptr);
				CHECK(Session->NumOpenPublicConnections == 2);
			})
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Destroy, SessionName, true, true, true);

	RunToCompletion();
}

SESSION_NULL_LIFECYCLE_TEST_CASE("SubsystemNull. Verify StartSession then EndSession moves the state Pending -> InProgress -> Ended", EG_SESSION_NULL_LIFECYCLE_TAG)
{
	SESSION_NULL_LIFECYCLE_REQUIRE_NULL();
	using namespace SessionNullLifecycle;

	const FName SessionName = MakeSessionName(TEXT("End"));
	ON_SCOPE_EXIT{ DestroyIfPresent(GetSubsystemPtr(), SessionName); };

	GetPipeline()
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Create, SessionName, true, true, true, MakeSettings(2, TEXT("End")))
		.EmplaceLambda([SessionName](IOnlineSubsystem* OnlineSubsystem)
			{
				// Pins current FOnlineSessionNull::CreateSession behaviour: the session is Pending once creation completes.
				CHECK(OnlineSubsystem->GetSessionInterface()->GetSessionState(SessionName) == EOnlineSessionState::Pending);
			})
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Start, SessionName, true, true, true)
		.EmplaceLambda([SessionName](IOnlineSubsystem* OnlineSubsystem)
			{
				CHECK(OnlineSubsystem->GetSessionInterface()->GetSessionState(SessionName) == EOnlineSessionState::InProgress);
			})
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::End, SessionName, true, true, true)
		.EmplaceLambda([SessionName](IOnlineSubsystem* OnlineSubsystem)
			{
				// Pins current FOnlineSessionNull::EndSession behaviour: InProgress -> Ended.
				CHECK(OnlineSubsystem->GetSessionInterface()->GetSessionState(SessionName) == EOnlineSessionState::Ended);
			})
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Destroy, SessionName, true, true, true);

	RunToCompletion();
}

SESSION_NULL_LIFECYCLE_TEST_CASE("SubsystemNull. Verify DestroySession removes the named session and lowers GetNumSessions by one", EG_SESSION_NULL_LIFECYCLE_TAG)
{
	SESSION_NULL_LIFECYCLE_REQUIRE_NULL();
	using namespace SessionNullLifecycle;

	const FName SessionName = MakeSessionName(TEXT("Destroy"));
	int32 NumSessionsBeforeDestroy = INDEX_NONE;
	ON_SCOPE_EXIT{ DestroyIfPresent(GetSubsystemPtr(), SessionName); };

	GetPipeline()
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Create, SessionName, true, true, true, MakeSettings(2, TEXT("Destroy")))
		.EmplaceLambda([SessionName, &NumSessionsBeforeDestroy](IOnlineSubsystem* OnlineSubsystem)
			{
				// Positive control: the session exists before the destroy.
				IOnlineSessionPtr SessionPtr = OnlineSubsystem->GetSessionInterface();
				CHECK(SessionPtr->GetNamedSession(SessionName) != nullptr);
				NumSessionsBeforeDestroy = SessionPtr->GetNumSessions();
				CHECK(NumSessionsBeforeDestroy >= 1);
			})
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Destroy, SessionName, true, true, true)
		.EmplaceLambda([SessionName, &NumSessionsBeforeDestroy](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineSessionPtr SessionPtr = OnlineSubsystem->GetSessionInterface();
				CHECK(SessionPtr->GetNamedSession(SessionName) == nullptr);
				CHECK(SessionPtr->GetNumSessions() == NumSessionsBeforeDestroy - 1);
				CHECK(SessionPtr->GetSessionState(SessionName) == EOnlineSessionState::NoSession);
			});

	RunToCompletion();
}

SESSION_NULL_LIFECYCLE_TEST_CASE("SubsystemNull. Verify RegisterPlayer then UnregisterPlayer of a made-up id updates IsPlayerInSession and RegisteredPlayers", EG_SESSION_NULL_LIFECYCLE_TAG)
{
	SESSION_NULL_LIFECYCLE_REQUIRE_NULL();
	using namespace SessionNullLifecycle;

	const FName SessionName = MakeSessionName(TEXT("Register"));
	const FString MadeUpIdString = FString::Printf(TEXT("SessionNullLifecycle_Player_%s"), *FTestUtilities::GetUniqueTestString());
	FUniqueNetIdPtr MadeUpId;
	ON_SCOPE_EXIT{ DestroyIfPresent(GetSubsystemPtr(), SessionName); };

	GetPipeline()
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Create, SessionName, true, true, true, MakeSettings(2, TEXT("Register")))
		.EmplaceLambda([SessionName, MadeUpIdString, &MadeUpId](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineIdentityPtr IdentityPtr = OnlineSubsystem->GetIdentityInterface();
				REQUIRE(IdentityPtr != nullptr);
				MadeUpId = IdentityPtr->CreateUniquePlayerId(MadeUpIdString);
				REQUIRE(MadeUpId.IsValid());

				IOnlineSessionPtr SessionPtr = OnlineSubsystem->GetSessionInterface();
				FNamedOnlineSession* Session = SessionPtr->GetNamedSession(SessionName);
				REQUIRE(Session != nullptr);
				CHECK_FALSE(SessionPtr->IsPlayerInSession(SessionName, *MadeUpId));
				// Pins current FOnlineSessionNull::CreateSession behaviour: RegisteredPlayers starts empty and all public connections are open.
				CHECK(Session->RegisteredPlayers.Num() == 0);
				CHECK(Session->NumOpenPublicConnections == 2);
			})
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::RegisterPlayer, SessionName, true, true, true, FOnlineSessionSettings(), &MadeUpId)
		.EmplaceLambda([SessionName, &MadeUpId](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineSessionPtr SessionPtr = OnlineSubsystem->GetSessionInterface();
				FNamedOnlineSession* Session = SessionPtr->GetNamedSession(SessionName);
				REQUIRE(Session != nullptr);
				CHECK(SessionPtr->IsPlayerInSession(SessionName, *MadeUpId));
				REQUIRE(Session->RegisteredPlayers.Num() == 1);
				CHECK(*Session->RegisteredPlayers[0] == *MadeUpId);
				// Pins current FOnlineSessionNull::RegisterPlayers behaviour: one open public connection is used.
				CHECK(Session->NumOpenPublicConnections == 1);
			})
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::UnregisterPlayer, SessionName, true, true, true, FOnlineSessionSettings(), &MadeUpId)
		.EmplaceLambda([SessionName, &MadeUpId](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineSessionPtr SessionPtr = OnlineSubsystem->GetSessionInterface();
				FNamedOnlineSession* Session = SessionPtr->GetNamedSession(SessionName);
				REQUIRE(Session != nullptr);
				CHECK_FALSE(SessionPtr->IsPlayerInSession(SessionName, *MadeUpId));
				CHECK(Session->RegisteredPlayers.Num() == 0);
				// Pins current FOnlineSessionNull::UnregisterPlayers behaviour: the public connection is given back.
				CHECK(Session->NumOpenPublicConnections == 2);
			})
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Destroy, SessionName, true, true, true);

	RunToCompletion();
}

SESSION_NULL_LIFECYCLE_TEST_CASE("SubsystemNull. Verify UpdateSession on an unknown session name fails and creates no session", EG_SESSION_NULL_LIFECYCLE_TAG)
{
	SESSION_NULL_LIFECYCLE_REQUIRE_NULL();
	using namespace SessionNullLifecycle;

	const FName SessionName = MakeSessionName(TEXT("UpdateKnown"));
	const FName UnknownSessionName = MakeSessionName(TEXT("UpdateUnknown"));
	int32 NumSessionsBefore = INDEX_NONE;
	ON_SCOPE_EXIT{ DestroyIfPresent(GetSubsystemPtr(), SessionName); DestroyIfPresent(GetSubsystemPtr(), UnknownSessionName); };

	GetPipeline()
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Create, SessionName, true, true, true, MakeSettings(2, TEXT("Old")))
		.EmplaceLambda([&NumSessionsBefore](IOnlineSubsystem* OnlineSubsystem)
			{
				NumSessionsBefore = OnlineSubsystem->GetSessionInterface()->GetNumSessions();
			})
		// FOnlineSessionNull::UpdateSession on an unknown name returns false and OnUpdateSessionComplete fires once with false.
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Update, UnknownSessionName, false, true, false, MakeSettings(3, TEXT("Unknown")))
		.EmplaceLambda([UnknownSessionName, &NumSessionsBefore](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineSessionPtr SessionPtr = OnlineSubsystem->GetSessionInterface();
				CHECK(SessionPtr->GetNamedSession(UnknownSessionName) == nullptr);
				CHECK(SessionPtr->GetNumSessions() == NumSessionsBefore);
			})
		// Positive control: the same call on the created session fires once with success and applies the settings.
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Update, SessionName, true, true, true, MakeSettings(3, TEXT("New")))
		.EmplaceLambda([SessionName](IOnlineSubsystem* OnlineSubsystem)
			{
				FOnlineSessionSettings* Settings = OnlineSubsystem->GetSessionInterface()->GetSessionSettings(SessionName);
				REQUIRE(Settings != nullptr);
				CHECK(Settings->NumPublicConnections == 3);
				CHECK(GetCustomValue(*Settings) == TEXT("New"));
			})
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Destroy, SessionName, true, true, true);

	RunToCompletion();
}

SESSION_NULL_LIFECYCLE_TEST_CASE("SubsystemNull. Verify EndSession on an unknown session name fails", EG_SESSION_NULL_LIFECYCLE_TAG)
{
	SESSION_NULL_LIFECYCLE_REQUIRE_NULL();
	using namespace SessionNullLifecycle;

	const FName SessionName = MakeSessionName(TEXT("EndKnown"));
	const FName UnknownSessionName = MakeSessionName(TEXT("EndUnknown"));
	ON_SCOPE_EXIT{ DestroyIfPresent(GetSubsystemPtr(), SessionName); DestroyIfPresent(GetSubsystemPtr(), UnknownSessionName); };

	GetPipeline()
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Create, SessionName, true, true, true, MakeSettings(2, TEXT("EndKnown")))
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Start, SessionName, true, true, true)
		// Pins current FOnlineSessionNull::EndSession behaviour: an unknown name returns false and OnEndSessionComplete fires once with false.
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::End, UnknownSessionName, false, true, false)
		.EmplaceLambda([SessionName, UnknownSessionName](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineSessionPtr SessionPtr = OnlineSubsystem->GetSessionInterface();
				CHECK(SessionPtr->GetNamedSession(UnknownSessionName) == nullptr);
				// The failed call leaves the real session alone.
				CHECK(SessionPtr->GetSessionState(SessionName) == EOnlineSessionState::InProgress);
			})
		// Positive control: ending the started session succeeds.
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::End, SessionName, true, true, true)
		.EmplaceLambda([SessionName](IOnlineSubsystem* OnlineSubsystem)
			{
				CHECK(OnlineSubsystem->GetSessionInterface()->GetSessionState(SessionName) == EOnlineSessionState::Ended);
			})
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Destroy, SessionName, true, true, true);

	RunToCompletion();
}

SESSION_NULL_LIFECYCLE_TEST_CASE("SubsystemNull. Verify a failed EndSession on a Pending session keeps the state Pending", EG_SESSION_NULL_LIFECYCLE_TAG)
{
	SESSION_NULL_LIFECYCLE_REQUIRE_NULL();
	using namespace SessionNullLifecycle;

	const FName SessionName = MakeSessionName(TEXT("EndPending"));
	ON_SCOPE_EXIT{ DestroyIfPresent(GetSubsystemPtr(), SessionName); };

	GetPipeline()
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Create, SessionName, true, true, true, MakeSettings(2, TEXT("EndPending")))
		.EmplaceLambda([SessionName](IOnlineSubsystem* OnlineSubsystem)
			{
				// Positive control: the session is Pending before the call.
				CHECK(OnlineSubsystem->GetSessionInterface()->GetSessionState(SessionName) == EOnlineSessionState::Pending);
			})
		// FOnlineSessionNull::EndSession on a session that was never started returns false and OnEndSessionComplete fires once with false.
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::End, SessionName, false, true, false)
		.EmplaceLambda([SessionName](IOnlineSubsystem* OnlineSubsystem)
			{
				// The failed call leaves the state unchanged.
				CHECK(OnlineSubsystem->GetSessionInterface()->GetSessionState(SessionName) == EOnlineSessionState::Pending);
			})
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Destroy, SessionName, true, true, true);

	RunToCompletion();
}

SESSION_NULL_LIFECYCLE_TEST_CASE("SubsystemNull. Verify DestroySession on an unknown session name fails", EG_SESSION_NULL_LIFECYCLE_TAG)
{
	SESSION_NULL_LIFECYCLE_REQUIRE_NULL();
	using namespace SessionNullLifecycle;

	const FName SessionName = MakeSessionName(TEXT("DestroyKnown"));
	const FName UnknownSessionName = MakeSessionName(TEXT("DestroyUnknown"));
	int32 NumSessionsBefore = INDEX_NONE;
	ON_SCOPE_EXIT{ DestroyIfPresent(GetSubsystemPtr(), SessionName); DestroyIfPresent(GetSubsystemPtr(), UnknownSessionName); };

	GetPipeline()
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Create, SessionName, true, true, true, MakeSettings(2, TEXT("DestroyKnown")))
		.EmplaceLambda([&NumSessionsBefore](IOnlineSubsystem* OnlineSubsystem)
			{
				NumSessionsBefore = OnlineSubsystem->GetSessionInterface()->GetNumSessions();
			})
		// Pins current FOnlineSessionNull::DestroySession behaviour: an unknown name returns false, and both the CompletionDelegate
		// and OnDestroySessionComplete fire once with false.
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Destroy, UnknownSessionName, false, true, false)
		.EmplaceLambda([SessionName, &NumSessionsBefore](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineSessionPtr SessionPtr = OnlineSubsystem->GetSessionInterface();
				CHECK(SessionPtr->GetNumSessions() == NumSessionsBefore);
				CHECK(SessionPtr->GetNamedSession(SessionName) != nullptr);
			})
		// Positive control: destroying the created session succeeds and removes it.
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Destroy, SessionName, true, true, true)
		.EmplaceLambda([SessionName, &NumSessionsBefore](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineSessionPtr SessionPtr = OnlineSubsystem->GetSessionInterface();
				CHECK(SessionPtr->GetNamedSession(SessionName) == nullptr);
				CHECK(SessionPtr->GetNumSessions() == NumSessionsBefore - 1);
			});

	RunToCompletion();
}

SESSION_NULL_LIFECYCLE_TEST_CASE("SubsystemNull. Verify UnregisterPlayer on an unknown session name fails", EG_SESSION_NULL_LIFECYCLE_TAG)
{
	SESSION_NULL_LIFECYCLE_REQUIRE_NULL();
	using namespace SessionNullLifecycle;

	const FName SessionName = MakeSessionName(TEXT("UnregisterKnown"));
	const FName UnknownSessionName = MakeSessionName(TEXT("UnregisterUnknown"));
	const FString MadeUpIdString = FString::Printf(TEXT("SessionNullLifecycle_UnregisterPlayer_%s"), *FTestUtilities::GetUniqueTestString());
	FUniqueNetIdPtr MadeUpId;
	ON_SCOPE_EXIT{ DestroyIfPresent(GetSubsystemPtr(), SessionName); DestroyIfPresent(GetSubsystemPtr(), UnknownSessionName); };

	GetPipeline()
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Create, SessionName, true, true, true, MakeSettings(2, TEXT("UnregisterKnown")))
		.EmplaceLambda([MadeUpIdString, &MadeUpId](IOnlineSubsystem* OnlineSubsystem)
			{
				IOnlineIdentityPtr IdentityPtr = OnlineSubsystem->GetIdentityInterface();
				REQUIRE(IdentityPtr != nullptr);
				MadeUpId = IdentityPtr->CreateUniquePlayerId(MadeUpIdString);
				REQUIRE(MadeUpId.IsValid());
			})
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::RegisterPlayer, SessionName, true, true, true, FOnlineSessionSettings(), &MadeUpId)
		// Pins current FOnlineSessionNull::UnregisterPlayers behaviour: an unknown name returns false and OnUnregisterPlayersComplete fires once with false.
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::UnregisterPlayer, UnknownSessionName, false, true, false, FOnlineSessionSettings(), &MadeUpId)
		.EmplaceLambda([SessionName, &MadeUpId](IOnlineSubsystem* OnlineSubsystem)
			{
				// The failed call leaves the player registered in the real session.
				CHECK(OnlineSubsystem->GetSessionInterface()->IsPlayerInSession(SessionName, *MadeUpId));
			})
		// Positive control: unregistering from the created session succeeds.
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::UnregisterPlayer, SessionName, true, true, true, FOnlineSessionSettings(), &MadeUpId)
		.EmplaceLambda([SessionName, &MadeUpId](IOnlineSubsystem* OnlineSubsystem)
			{
				CHECK_FALSE(OnlineSubsystem->GetSessionInterface()->IsPlayerInSession(SessionName, *MadeUpId));
			})
		.EmplaceStep<FSessionNullLifecycleStep>(EOp::Destroy, SessionName, true, true, true);

	RunToCompletion();
}

#endif // PLATFORM_DESKTOP
