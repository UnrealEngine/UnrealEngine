// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "CoreMinimal.h"
#include "TestDriver.h"
#include "TestHarness.h"

#include "Interfaces/OnlineSessionInterface.h"
#include "OnlineSubsystem.h"
#include "OnlineSessionSettings.h"

/**
 * Null-only session lifecycle step used by SessionNullLifecycleTests.cpp.
 * The shared Session helpers are left untouched so every other service keeps its current expectations.
 */

enum class ESessionNullLifecycleOp : uint8
{
	Create,
	Update,
	Start,
	End,
	Destroy,
	RegisterPlayer,
	UnregisterPlayer
};

/**
 * Calls one OSSv1 session operation and checks its return value and its completion delegate.
 * When a delegate is expected, the step waits until it fires, for at most MaxWaitTicks frames (Null completes these calls
 * synchronously), keeps ticking a few more frames to catch a duplicate, then checks it fired exactly once with the session
 * name and the expected result; if it has not fired within MaxWaitTicks, the step fails once with the op and session name,
 * even if the delegate fires later during the settle frames.
 * When no delegate is expected, the step ticks the same number of frames and checks that it never fired.
 * For Destroy, the per-call CompletionDelegate is checked the same way as OnDestroySessionComplete.
 * For RegisterPlayer / UnregisterPlayer, the delegate's player list must be exactly the one id passed in.
 * Delegates capture only shared state, never the step, so they are safe if they outlive it.
 */
struct FSessionNullLifecycleStep : public FTestPipeline::FStep
{
	/**
	 * InSettings is used by Create / Update. InPlayerId is used by RegisterPlayer / UnregisterPlayer and is read when the step runs,
	 * so an earlier step can fill it in.
	 */
	FSessionNullLifecycleStep(ESessionNullLifecycleOp InOp, FName InSessionName, bool bInExpectedReturn, bool bInExpectDelegate, bool bInExpectedSuccess,
		const FOnlineSessionSettings& InSettings = FOnlineSessionSettings(), FUniqueNetIdPtr* InPlayerId = nullptr)
		: Op(InOp)
		, SessionName(InSessionName)
		, bExpectedReturn(bInExpectedReturn)
		, bExpectDelegate(bInExpectDelegate)
		, bExpectedSuccess(bInExpectedSuccess)
		, Settings(InSettings)
		, PlayerId(InPlayerId)
	{}

	virtual ~FSessionNullLifecycleStep()
	{
		ClearHandle();
	}

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		switch (State)
		{
			case EState::Init:
			{
				SessionPtr = OnlineSubsystem->GetSessionInterface();
				REQUIRE(SessionPtr != nullptr);
				INFO("Op: " << static_cast<int32>(Op) << " Session: " << TCHAR_TO_UTF8(*SessionName.ToString()));

				TSharedRef<FSharedState> Captured = Shared;
				auto PlayersLambda = [Captured](FName InSessionName, const TArray<FUniqueNetIdRef>& Players, bool bWasSuccessful)
					{
						Captured->Record(InSessionName, bWasSuccessful);
						Captured->Players = Players;
					};

				bool bReturn = false;
				switch (Op)
				{
					case ESessionNullLifecycleOp::Create:
						Handle = SessionPtr->AddOnCreateSessionCompleteDelegate_Handle(FOnCreateSessionCompleteDelegate::CreateLambda([Captured](FName InSessionName, bool bWasSuccessful) { Captured->Record(InSessionName, bWasSuccessful); }));
						bReturn = SessionPtr->CreateSession(0, SessionName, Settings);
						break;
					case ESessionNullLifecycleOp::Update:
						Handle = SessionPtr->AddOnUpdateSessionCompleteDelegate_Handle(FOnUpdateSessionCompleteDelegate::CreateLambda([Captured](FName InSessionName, bool bWasSuccessful) { Captured->Record(InSessionName, bWasSuccessful); }));
						bReturn = SessionPtr->UpdateSession(SessionName, Settings, false);
						break;
					case ESessionNullLifecycleOp::Start:
						Handle = SessionPtr->AddOnStartSessionCompleteDelegate_Handle(FOnStartSessionCompleteDelegate::CreateLambda([Captured](FName InSessionName, bool bWasSuccessful) { Captured->Record(InSessionName, bWasSuccessful); }));
						bReturn = SessionPtr->StartSession(SessionName);
						break;
					case ESessionNullLifecycleOp::End:
						Handle = SessionPtr->AddOnEndSessionCompleteDelegate_Handle(FOnEndSessionCompleteDelegate::CreateLambda([Captured](FName InSessionName, bool bWasSuccessful) { Captured->Record(InSessionName, bWasSuccessful); }));
						bReturn = SessionPtr->EndSession(SessionName);
						break;
					case ESessionNullLifecycleOp::Destroy:
						Handle = SessionPtr->AddOnDestroySessionCompleteDelegate_Handle(FOnDestroySessionCompleteDelegate::CreateLambda([Captured](FName InSessionName, bool bWasSuccessful) { Captured->Record(InSessionName, bWasSuccessful); }));
						bReturn = SessionPtr->DestroySession(SessionName, FOnDestroySessionCompleteDelegate::CreateLambda([Captured](FName InSessionName, bool bWasSuccessful)
							{
								++Captured->NumCallCompletions;
								Captured->bCallSuccess = bWasSuccessful;
								Captured->CallSessionName = InSessionName;
							}));
						break;
					case ESessionNullLifecycleOp::RegisterPlayer:
						REQUIRE(PlayerId != nullptr);
						REQUIRE(PlayerId->IsValid());
						Handle = SessionPtr->AddOnRegisterPlayersCompleteDelegate_Handle(FOnRegisterPlayersCompleteDelegate::CreateLambda(PlayersLambda));
						bReturn = SessionPtr->RegisterPlayer(SessionName, *PlayerId->Get(), false);
						break;
					case ESessionNullLifecycleOp::UnregisterPlayer:
						REQUIRE(PlayerId != nullptr);
						REQUIRE(PlayerId->IsValid());
						Handle = SessionPtr->AddOnUnregisterPlayersCompleteDelegate_Handle(FOnUnregisterPlayersCompleteDelegate::CreateLambda(PlayersLambda));
						bReturn = SessionPtr->UnregisterPlayer(SessionName, *PlayerId->Get());
						break;
				}
				CHECK(bReturn == bExpectedReturn);

				State = EState::Waiting;
				break;
			}
			case EState::Waiting:
			{
				// Null completes these calls synchronously, so the wait is bounded; past MaxWaitTicks the step fails once and falls
				// through to the settle ticks and the checks below instead of waiting for the pipeline timeout, so a completion that
				// arrives late still fails the step.
				if (bExpectDelegate && Shared->NumCompletions == 0)
				{
					if (++WaitTicks <= MaxWaitTicks)
					{
						break;
					}

					if (!bReportedWaitCapExceeded)
					{
						bReportedWaitCapExceeded = true;
						FAIL_CHECK("Op: " << static_cast<int32>(Op) << " Session: " << TCHAR_TO_UTF8(*SessionName.ToString()) << ": delegate did not fire within MaxWaitTicks (" << MaxWaitTicks << ")");
					}
				}

				// Extra frames so a duplicate or late completion would be seen before the count is checked.
				if (++SettleTicks < NumSettleTicks)
				{
					break;
				}

				ClearHandle();
				INFO("Op: " << static_cast<int32>(Op) << " Session: " << TCHAR_TO_UTF8(*SessionName.ToString()));

				if (!bExpectDelegate)
				{
					CHECK(Shared->NumCompletions == 0);
					CHECK(Shared->NumCallCompletions == 0);
				}
				else
				{
					CHECK(Shared->NumCompletions == 1);
					CHECK(Shared->bSuccess == bExpectedSuccess);
					CHECK(Shared->CompletedSessionName == SessionName);

					if (Op == ESessionNullLifecycleOp::Destroy)
					{
						CHECK(Shared->NumCallCompletions == 1);
						CHECK(Shared->bCallSuccess == bExpectedSuccess);
						CHECK(Shared->CallSessionName == SessionName);
					}

					if (Op == ESessionNullLifecycleOp::RegisterPlayer || Op == ESessionNullLifecycleOp::UnregisterPlayer)
					{
						REQUIRE(Shared->Players.Num() == 1);
						CHECK(*Shared->Players[0] == *PlayerId->Get());
					}
				}

				State = EState::Done;
				return EContinuance::Done;
			}
			case EState::Done:
			{
				return EContinuance::Done;
			}
		}

		return EContinuance::ContinueStepping;
	}

protected:
	struct FSharedState
	{
		void Record(FName InSessionName, bool bWasSuccessful)
		{
			++NumCompletions;
			bSuccess = bWasSuccessful;
			CompletedSessionName = InSessionName;
		}

		int32 NumCompletions = 0;
		bool bSuccess = false;
		FName CompletedSessionName;
		TArray<FUniqueNetIdRef> Players;

		int32 NumCallCompletions = 0;
		bool bCallSuccess = false;
		FName CallSessionName;
	};

	void ClearHandle()
	{
		if (!SessionPtr.IsValid() || !Handle.IsValid())
		{
			return;
		}

		switch (Op)
		{
			case ESessionNullLifecycleOp::Create: SessionPtr->ClearOnCreateSessionCompleteDelegate_Handle(Handle); break;
			case ESessionNullLifecycleOp::Update: SessionPtr->ClearOnUpdateSessionCompleteDelegate_Handle(Handle); break;
			case ESessionNullLifecycleOp::Start: SessionPtr->ClearOnStartSessionCompleteDelegate_Handle(Handle); break;
			case ESessionNullLifecycleOp::End: SessionPtr->ClearOnEndSessionCompleteDelegate_Handle(Handle); break;
			case ESessionNullLifecycleOp::Destroy: SessionPtr->ClearOnDestroySessionCompleteDelegate_Handle(Handle); break;
			case ESessionNullLifecycleOp::RegisterPlayer: SessionPtr->ClearOnRegisterPlayersCompleteDelegate_Handle(Handle); break;
			case ESessionNullLifecycleOp::UnregisterPlayer: SessionPtr->ClearOnUnregisterPlayersCompleteDelegate_Handle(Handle); break;
		}
		Handle.Reset();
	}

	enum class EState { Init, Waiting, Done } State = EState::Init;
	static constexpr int32 NumSettleTicks = 5;
	static constexpr int32 MaxWaitTicks = 10;

	ESessionNullLifecycleOp Op;
	FName SessionName;
	bool bExpectedReturn = true;
	bool bExpectDelegate = true;
	bool bExpectedSuccess = true;
	FOnlineSessionSettings Settings;
	FUniqueNetIdPtr* PlayerId = nullptr;
	int32 SettleTicks = 0;
	int32 WaitTicks = 0;
	bool bReportedWaitCapExceeded = false;

	IOnlineSessionPtr SessionPtr = nullptr;
	FDelegateHandle Handle;
	TSharedRef<FSharedState> Shared = MakeShared<FSharedState>();
};

namespace SessionNullLifecycle
{
	/**
	 * Scope-exit cleanup for a case: if a failed REQUIRE or a timeout skipped the case's own Destroy step, or an op on an unknown
	 * name created that session, destroys the named session so it does not stay in the process-wide session interface and affect
	 * later cases. Does nothing when the session is not there.
	 */
	inline void DestroyIfPresent(IOnlineSubsystem* OnlineSubsystem, FName SessionName)
	{
		if (OnlineSubsystem == nullptr)
		{
			return;
		}

		IOnlineSessionPtr SessionPtr = OnlineSubsystem->GetSessionInterface();
		if (!SessionPtr.IsValid() || SessionPtr->GetNamedSession(SessionName) == nullptr)
		{
			return;
		}

		UE_LOG_OSSTESTS(Warning, TEXT("Cleaning up leaked session %s"), *SessionName.ToString());
		SessionPtr->DestroySession(SessionName);
	}
}
