// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "CoreMinimal.h"
#include "HAL/Platform.h"
#include "TestDriver.h"
#include "TestHarness.h"

#include "Interfaces/OnlineSessionInterface.h"
#include "OnlineSubsystem.h"
#include "OnlineSessionSettings.h"

// Null-only Session steps. The state checks (FSessionNullCheck*) assert only when the running subsystem is
// OnlineSubsystemNull on a desktop platform and are a no-op otherwise, so shared cases keep their behaviour there.
// The expect-fail steps assert Null's error behaviour and are only used by Null-only cases.

inline bool SessionNullIsNullSubsystem(const IOnlineSubsystem* OnlineSubsystem)
{
	// Desktop only until the cases are run on the console OSSTests lanes that also use the Null subsystem.
#if PLATFORM_DESKTOP
	return OnlineSubsystem != nullptr && OnlineSubsystem->GetSubsystemName() == NULL_SUBSYSTEM;
#else
	return false;
#endif // PLATFORM_DESKTOP
}

/** Records every call of a completion delegate. Shared with the bound lambda so the lambda never captures the step. */
struct FSessionNullDelegateRecord
{
	int32 NumCalls = 0;
	bool bLastResult = false;
	FName LastSessionName = NAME_None;
};

/**
 * Destroys the named sessions (and cancels the search) a case created if they still exist when the case ends,
 * including when a REQUIRE aborted the pipeline or the pipeline timed out, so later cases start clean.
 * Null only: Null's DestroySession and CancelFindSessions complete synchronously.
 */
class FSessionNullCleanupGuard
{
public:
	FSessionNullCleanupGuard(IOnlineSubsystem* InOnlineSubsystem, TArray<FName> InSessionNames, TSharedPtr<FOnlineSessionSearch> InSearch = nullptr)
		: OnlineSubsystem(InOnlineSubsystem)
		, SessionNames(MoveTemp(InSessionNames))
		, Search(MoveTemp(InSearch))
	{}

	~FSessionNullCleanupGuard()
	{
		if (!SessionNullIsNullSubsystem(OnlineSubsystem))
		{
			return;
		}

		IOnlineSessionPtr OnlineSessionPtr = OnlineSubsystem->GetSessionInterface();
		if (!OnlineSessionPtr.IsValid())
		{
			return;
		}

		if (Search.IsValid() && Search->SearchState == EOnlineAsyncTaskState::InProgress)
		{
			OnlineSessionPtr->CancelFindSessions();
		}

		for (const FName& SessionName : SessionNames)
		{
			if (OnlineSessionPtr->GetNamedSession(SessionName) != nullptr)
			{
				OnlineSessionPtr->DestroySession(SessionName);
			}
		}
	}

private:
	IOnlineSubsystem* OnlineSubsystem = nullptr;
	TArray<FName> SessionNames;
	TSharedPtr<FOnlineSessionSearch> Search;
};

/** Null only: the named session exists, is hosted, is in ExpectedState and holds the settings it was created/updated with. */
struct FSessionNullCheckNamedSessionStep : public FTestPipeline::FStep
{
	FSessionNullCheckNamedSessionStep(FName InSessionName, const FOnlineSessionSettings& InExpectedSettings, EOnlineSessionState::Type InExpectedState)
		: SessionName(InSessionName)
		, ExpectedSettings(InExpectedSettings)
		, ExpectedState(InExpectedState)
	{}

	virtual ~FSessionNullCheckNamedSessionStep() = default;

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		if (!SessionNullIsNullSubsystem(OnlineSubsystem))
		{
			return EContinuance::Done;
		}

		IOnlineSessionPtr OnlineSessionPtr = OnlineSubsystem->GetSessionInterface();
		REQUIRE(OnlineSessionPtr != nullptr);

		CHECK(OnlineSessionPtr->GetSessionState(SessionName) == ExpectedState);

		FNamedOnlineSession* Session = OnlineSessionPtr->GetNamedSession(SessionName);
		REQUIRE(Session != nullptr);
		CHECK(Session->SessionName.ToString() == SessionName.ToString());
		CHECK(Session->bHosting);
		CHECK(Session->SessionState == ExpectedState);
		CHECK(OnlineSessionPtr->GetSessionSettings(SessionName) == &Session->SessionSettings);

		const FOnlineSessionSettings& ActualSettings = Session->SessionSettings;
		CHECK(ActualSettings.NumPublicConnections == ExpectedSettings.NumPublicConnections);
		CHECK(ActualSettings.NumPrivateConnections == ExpectedSettings.NumPrivateConnections);
		CHECK(ActualSettings.bShouldAdvertise == ExpectedSettings.bShouldAdvertise);
		CHECK(ActualSettings.bIsLANMatch == ExpectedSettings.bIsLANMatch);
		CHECK(ActualSettings.bAllowJoinInProgress == ExpectedSettings.bAllowJoinInProgress);

		CHECK(ActualSettings.Settings.Num() == ExpectedSettings.Settings.Num());
		for (const TPair<FName, FOnlineSessionSetting>& ExpectedSetting : ExpectedSettings.Settings)
		{
			INFO("Session setting " << TCHAR_TO_UTF8(*ExpectedSetting.Key.ToString()));
			const FOnlineSessionSetting* ActualSetting = ActualSettings.Settings.Find(ExpectedSetting.Key);
			CHECK(ActualSetting != nullptr);
			if (ActualSetting != nullptr)
			{
				CHECK(ActualSetting->Data == ExpectedSetting.Value.Data);
				CHECK(ActualSetting->AdvertisementType == ExpectedSetting.Value.AdvertisementType);
			}
		}

		return EContinuance::Done;
	}

protected:
	FName SessionName = {};
	FOnlineSessionSettings ExpectedSettings = {};
	EOnlineSessionState::Type ExpectedState = EOnlineSessionState::NoSession;
};

/** Null only: no session with this name exists. */
struct FSessionNullCheckNoSessionStep : public FTestPipeline::FStep
{
	FSessionNullCheckNoSessionStep(FName InSessionName)
		: SessionName(InSessionName)
	{}

	virtual ~FSessionNullCheckNoSessionStep() = default;

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		if (!SessionNullIsNullSubsystem(OnlineSubsystem))
		{
			return EContinuance::Done;
		}

		IOnlineSessionPtr OnlineSessionPtr = OnlineSubsystem->GetSessionInterface();
		REQUIRE(OnlineSessionPtr != nullptr);

		CHECK(OnlineSessionPtr->GetNamedSession(SessionName) == nullptr);
		CHECK(OnlineSessionPtr->GetSessionState(SessionName) == EOnlineSessionState::NoSession);
		CHECK(OnlineSessionPtr->GetSessionSettings(SessionName) == nullptr);

		return EContinuance::Done;
	}

protected:
	FName SessionName = {};
};

/**
 * Null only: RegisteredPlayers holds exactly the expected players and the open connection counts match.
 * Null opens all connections on CreateSession (FOnlineSessionNull::CreateSession); each registered player takes a public slot, then private (FOnlineSessionNull::RegisterPlayers).
 */
struct FSessionNullCheckRegisteredPlayersStep : public FTestPipeline::FStep
{
	/** Expects no registered player. */
	FSessionNullCheckRegisteredPlayersStep(FName InSessionName, int32 InExpectedOpenPublic, int32 InExpectedOpenPrivate)
		: SessionName(InSessionName)
		, ExpectedOpenPublic(InExpectedOpenPublic)
		, ExpectedOpenPrivate(InExpectedOpenPrivate)
	{}

	/** Expects exactly *InPlayer (read when the step runs). */
	FSessionNullCheckRegisteredPlayersStep(FName InSessionName, FUniqueNetIdPtr* InPlayer, int32 InExpectedOpenPublic, int32 InExpectedOpenPrivate)
		: SessionName(InSessionName)
		, Player(InPlayer)
		, ExpectedOpenPublic(InExpectedOpenPublic)
		, ExpectedOpenPrivate(InExpectedOpenPrivate)
	{}

	/** Expects exactly *InPlayers (read when the step runs). */
	FSessionNullCheckRegisteredPlayersStep(FName InSessionName, const TArray<FUniqueNetIdRef>* InPlayers, int32 InExpectedOpenPublic, int32 InExpectedOpenPrivate)
		: SessionName(InSessionName)
		, Players(InPlayers)
		, ExpectedOpenPublic(InExpectedOpenPublic)
		, ExpectedOpenPrivate(InExpectedOpenPrivate)
	{}

	virtual ~FSessionNullCheckRegisteredPlayersStep() = default;

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		if (!SessionNullIsNullSubsystem(OnlineSubsystem))
		{
			return EContinuance::Done;
		}

		IOnlineSessionPtr OnlineSessionPtr = OnlineSubsystem->GetSessionInterface();
		REQUIRE(OnlineSessionPtr != nullptr);

		TArray<FUniqueNetIdRef> ExpectedPlayers;
		if (Player != nullptr)
		{
			REQUIRE(Player->IsValid());
			ExpectedPlayers.Add(Player->ToSharedRef());
		}
		if (Players != nullptr)
		{
			ExpectedPlayers.Append(*Players);
		}

		FNamedOnlineSession* Session = OnlineSessionPtr->GetNamedSession(SessionName);
		REQUIRE(Session != nullptr);

		CHECK(Session->RegisteredPlayers.Num() == ExpectedPlayers.Num());
		for (const FUniqueNetIdRef& ExpectedPlayer : ExpectedPlayers)
		{
			const bool bIsRegistered = Session->RegisteredPlayers.ContainsByPredicate([&ExpectedPlayer](const FUniqueNetIdRef& RegisteredPlayer) { return *RegisteredPlayer == *ExpectedPlayer; });
			CHECK(bIsRegistered);
			CHECK(OnlineSessionPtr->IsPlayerInSession(SessionName, *ExpectedPlayer));
		}

		CHECK(Session->NumOpenPublicConnections == ExpectedOpenPublic);
		CHECK(Session->NumOpenPrivateConnections == ExpectedOpenPrivate);

		return EContinuance::Done;
	}

protected:
	FName SessionName = {};
	FUniqueNetIdPtr* Player = nullptr;
	const TArray<FUniqueNetIdRef>* Players = nullptr;
	int32 ExpectedOpenPublic = 0;
	int32 ExpectedOpenPrivate = 0;
};

/**
 * Null only: the search ended in ExpectedState (FOnlineSessionSearch documents Done or Failed as the end states).
 * Results are not checked: sessions of other Null hosts on the same LAN may appear.
 */
struct FSessionNullCheckSearchStep : public FTestPipeline::FStep
{
	FSessionNullCheckSearchStep(const TSharedRef<FOnlineSessionSearch>& InSearch, EOnlineAsyncTaskState::Type InExpectedState)
		: Search(InSearch)
		, ExpectedState(InExpectedState)
	{}

	virtual ~FSessionNullCheckSearchStep() = default;

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		if (!SessionNullIsNullSubsystem(OnlineSubsystem))
		{
			return EContinuance::Done;
		}

		CHECK(Search->SearchState == ExpectedState);

		return EContinuance::Done;
	}

protected:
	TSharedRef<FOnlineSessionSearch> Search;
	EOnlineAsyncTaskState::Type ExpectedState = EOnlineAsyncTaskState::Done;
};

/** Base for steps that make one call and wait for its completion delegate, then check it fired exactly once. */
struct FSessionNullSingleCallStep : public FTestPipeline::FStep
{
	virtual ~FSessionNullSingleCallStep() = default;

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		switch (State)
		{
			case EState::Call:
			{
				OnlineSessionPtr = OnlineSubsystem->GetSessionInterface();
				REQUIRE(OnlineSessionPtr != nullptr);

				MakeCall();
				State = EState::WaitForDelegate;
				break;
			}
			case EState::WaitForDelegate:
			{
				// Null fires these delegates before the call returns; wait one more tick to catch a second call.
				if (Record->NumCalls > 0)
				{
					State = EState::Verify;
				}
				break;
			}
			case EState::Verify:
			{
				CHECK(Record->NumCalls == 1);
				Verify();
				UnbindDelegate();
				return EContinuance::Done;
			}
		}

		return EContinuance::ContinueStepping;
	}

protected:
	virtual void MakeCall() = 0;
	virtual void Verify() = 0;
	virtual void UnbindDelegate() {}

	enum class EState { Call, WaitForDelegate, Verify } State = EState::Call;
	TSharedRef<FSessionNullDelegateRecord> Record = MakeShared<FSessionNullDelegateRecord>();
	IOnlineSessionPtr OnlineSessionPtr = nullptr;
};

/** Null only: CreateSession on a session name that already exists returns false and its delegate reports false. */
struct FSessionNullCreateSessionExpectFailStep : public FSessionNullSingleCallStep
{
	FSessionNullCreateSessionExpectFailStep(int32 InLocalUserNum, FName InSessionName, const FOnlineSessionSettings& InSessionSettings)
		: LocalUserNum(InLocalUserNum)
		, SessionName(InSessionName)
		, SessionSettings(InSessionSettings)
	{}

	virtual ~FSessionNullCreateSessionExpectFailStep()
	{
		UnbindDelegate();
	}

protected:
	virtual void MakeCall() override
	{
		DelegateHandle = OnlineSessionPtr->AddOnCreateSessionCompleteDelegate_Handle(FOnCreateSessionCompleteDelegate::CreateLambda([Record = Record](FName InSessionName, bool bWasSuccessful)
			{
				++Record->NumCalls;
				Record->LastSessionName = InSessionName;
				Record->bLastResult = bWasSuccessful;
			}));

		CHECK_FALSE(OnlineSessionPtr->CreateSession(LocalUserNum, SessionName, SessionSettings));
	}

	virtual void Verify() override
	{
		CHECK_FALSE(Record->bLastResult);
		CHECK(Record->LastSessionName.ToString() == SessionName.ToString());
	}

	virtual void UnbindDelegate() override
	{
		if (OnlineSessionPtr != nullptr && DelegateHandle.IsValid())
		{
			OnlineSessionPtr->ClearOnCreateSessionCompleteDelegate_Handle(DelegateHandle);
		}
	}

	int32 LocalUserNum = 0;
	FName SessionName = {};
	FOnlineSessionSettings SessionSettings = {};
	FDelegateHandle DelegateHandle;
};

/** Null only: StartSession on a session name that doesn't exist (or is already started) returns false and its delegate reports false. */
struct FSessionNullStartSessionExpectFailStep : public FSessionNullSingleCallStep
{
	FSessionNullStartSessionExpectFailStep(FName InSessionName)
		: SessionName(InSessionName)
	{}

	virtual ~FSessionNullStartSessionExpectFailStep()
	{
		UnbindDelegate();
	}

protected:
	virtual void MakeCall() override
	{
		DelegateHandle = OnlineSessionPtr->AddOnStartSessionCompleteDelegate_Handle(FOnStartSessionCompleteDelegate::CreateLambda([Record = Record](FName InSessionName, bool bWasSuccessful)
			{
				++Record->NumCalls;
				Record->LastSessionName = InSessionName;
				Record->bLastResult = bWasSuccessful;
			}));

		CHECK_FALSE(OnlineSessionPtr->StartSession(SessionName));
	}

	virtual void Verify() override
	{
		CHECK_FALSE(Record->bLastResult);
		CHECK(Record->LastSessionName.ToString() == SessionName.ToString());
	}

	virtual void UnbindDelegate() override
	{
		if (OnlineSessionPtr != nullptr && DelegateHandle.IsValid())
		{
			OnlineSessionPtr->ClearOnStartSessionCompleteDelegate_Handle(DelegateHandle);
		}
	}

	FName SessionName = {};
	FDelegateHandle DelegateHandle;
};

/** Null only: RegisterPlayer on a session name that doesn't exist returns false and its delegate reports false. */
struct FSessionNullRegisterPlayerExpectFailStep : public FSessionNullSingleCallStep
{
	FSessionNullRegisterPlayerExpectFailStep(FName InSessionName, FUniqueNetIdPtr* InPlayer)
		: SessionName(InSessionName)
		, Player(InPlayer)
	{}

	virtual ~FSessionNullRegisterPlayerExpectFailStep()
	{
		UnbindDelegate();
	}

protected:
	virtual void MakeCall() override
	{
		REQUIRE(Player->IsValid());

		TSharedRef<TArray<FUniqueNetIdRef>> ReportedPlayers = LastReportedPlayers;
		DelegateHandle = OnlineSessionPtr->AddOnRegisterPlayersCompleteDelegate_Handle(FOnRegisterPlayersCompleteDelegate::CreateLambda([Record = Record, ReportedPlayers](FName InSessionName, const TArray<FUniqueNetIdRef>& InPlayers, bool bWasSuccessful)
			{
				++Record->NumCalls;
				Record->LastSessionName = InSessionName;
				Record->bLastResult = bWasSuccessful;
				*ReportedPlayers = InPlayers;
			}));

		CHECK_FALSE(OnlineSessionPtr->RegisterPlayer(SessionName, *Player->Get(), false));
	}

	virtual void Verify() override
	{
		CHECK_FALSE(Record->bLastResult);
		CHECK(Record->LastSessionName.ToString() == SessionName.ToString());
		REQUIRE(LastReportedPlayers->Num() == 1);
		CHECK(*(*LastReportedPlayers)[0] == *Player->Get());
	}

	virtual void UnbindDelegate() override
	{
		if (OnlineSessionPtr != nullptr && DelegateHandle.IsValid())
		{
			OnlineSessionPtr->ClearOnRegisterPlayersCompleteDelegate_Handle(DelegateHandle);
		}
	}

	FName SessionName = {};
	FUniqueNetIdPtr* Player = nullptr;
	TSharedRef<TArray<FUniqueNetIdRef>> LastReportedPlayers = MakeShared<TArray<FUniqueNetIdRef>>();
	FDelegateHandle DelegateHandle;
};

/**
 * Null only: CancelFindSessions while no search is in progress returns false.
 * Pins current Null behaviour: FOnlineSessionNull::CancelFindSessions still fires its delegate with true; open question for the subsystem owner; UE-421737.
 */
struct FSessionNullCancelFindSessionsWithoutSearchStep : public FSessionNullSingleCallStep
{
	virtual ~FSessionNullCancelFindSessionsWithoutSearchStep()
	{
		UnbindDelegate();
	}

protected:
	virtual void MakeCall() override
	{
		DelegateHandle = OnlineSessionPtr->AddOnCancelFindSessionsCompleteDelegate_Handle(FOnCancelFindSessionsCompleteDelegate::CreateLambda([Record = Record](bool bWasSuccessful)
			{
				++Record->NumCalls;
				Record->bLastResult = bWasSuccessful;
			}));

		CHECK_FALSE(OnlineSessionPtr->CancelFindSessions());
	}

	virtual void Verify() override
	{
		CHECK(Record->bLastResult == true);
	}

	virtual void UnbindDelegate() override
	{
		if (OnlineSessionPtr != nullptr && DelegateHandle.IsValid())
		{
			OnlineSessionPtr->ClearOnCancelFindSessionsCompleteDelegate_Handle(DelegateHandle);
		}
	}

	FDelegateHandle DelegateHandle;
};

/**
 * Null only: FindSessions starts a search (InProgress), CancelFindSessions returns true, its delegate reports true, and
 * the search ends Failed without results or a find-complete delegate.
 */
struct FSessionNullFindThenCancelStep : public FSessionNullSingleCallStep
{
	FSessionNullFindThenCancelStep(int32 InLocalUserNum, const TSharedRef<FOnlineSessionSearch>& InSearch)
		: LocalUserNum(InLocalUserNum)
		, Search(InSearch)
	{}

	virtual ~FSessionNullFindThenCancelStep()
	{
		UnbindDelegate();
	}

protected:
	virtual void MakeCall() override
	{
		TSharedRef<int32> FindCalls = NumFindCompleteCalls;
		FindHandle = OnlineSessionPtr->AddOnFindSessionsCompleteDelegate_Handle(FOnFindSessionsCompleteDelegate::CreateLambda([FindCalls](bool) { ++(*FindCalls); }));
		CancelHandle = OnlineSessionPtr->AddOnCancelFindSessionsCompleteDelegate_Handle(FOnCancelFindSessionsCompleteDelegate::CreateLambda([Record = Record](bool bWasSuccessful)
			{
				++Record->NumCalls;
				Record->bLastResult = bWasSuccessful;
			}));

		REQUIRE(OnlineSessionPtr->FindSessions(LocalUserNum, Search));
		CHECK(Search->SearchState == EOnlineAsyncTaskState::InProgress);

		CHECK(OnlineSessionPtr->CancelFindSessions());
	}

	virtual void Verify() override
	{
		CHECK(Record->bLastResult);
		CHECK(Search->SearchState == EOnlineAsyncTaskState::Failed);
		CHECK(Search->SearchResults.IsEmpty());
		CHECK(*NumFindCompleteCalls == 0);
	}

	virtual void UnbindDelegate() override
	{
		if (OnlineSessionPtr != nullptr)
		{
			if (FindHandle.IsValid())
			{
				OnlineSessionPtr->ClearOnFindSessionsCompleteDelegate_Handle(FindHandle);
			}
			if (CancelHandle.IsValid())
			{
				OnlineSessionPtr->ClearOnCancelFindSessionsCompleteDelegate_Handle(CancelHandle);
			}
		}
	}

	int32 LocalUserNum = 0;
	TSharedRef<FOnlineSessionSearch> Search;
	TSharedRef<int32> NumFindCompleteCalls = MakeShared<int32>(0);
	FDelegateHandle FindHandle;
	FDelegateHandle CancelHandle;
};

/**
 * Null only: RegisterLocalPlayer on a session name that doesn't exist.
 * Pins current Null behaviour: FOnlineSessionNull::RegisterLocalPlayer reports Success for any session name and creates nothing; open question for the subsystem owner; UE-421737.
 */
struct FSessionNullRegisterLocalPlayerOnMissingSessionStep : public FSessionNullSingleCallStep
{
	FSessionNullRegisterLocalPlayerOnMissingSessionStep(FUniqueNetIdPtr* InPlayer, FName InSessionName)
		: Player(InPlayer)
		, SessionName(InSessionName)
	{}

	virtual ~FSessionNullRegisterLocalPlayerOnMissingSessionStep() = default;

protected:
	virtual void MakeCall() override
	{
		REQUIRE(Player->IsValid());

		TSharedRef<EOnJoinSessionCompleteResult::Type> Result = LastResult;
		TSharedRef<FUniqueNetIdPtr> ReportedPlayer = LastReportedPlayer;
		OnlineSessionPtr->RegisterLocalPlayer(*Player->Get(), SessionName, FOnRegisterLocalPlayerCompleteDelegate::CreateLambda([Record = Record, Result, ReportedPlayer](const FUniqueNetId& InPlayer, EOnJoinSessionCompleteResult::Type InResult)
			{
				++Record->NumCalls;
				*Result = InResult;
				*ReportedPlayer = InPlayer.AsShared();
			}));
	}

	virtual void Verify() override
	{
		CHECK(*LastResult == EOnJoinSessionCompleteResult::Success);
		REQUIRE(LastReportedPlayer->IsValid());
		CHECK(**LastReportedPlayer == *Player->Get());
		CHECK(OnlineSessionPtr->GetNamedSession(SessionName) == nullptr);
	}

	FUniqueNetIdPtr* Player = nullptr;
	FName SessionName = {};
	TSharedRef<EOnJoinSessionCompleteResult::Type> LastResult = MakeShared<EOnJoinSessionCompleteResult::Type>(EOnJoinSessionCompleteResult::UnknownError);
	TSharedRef<FUniqueNetIdPtr> LastReportedPlayer = MakeShared<FUniqueNetIdPtr>();
};
