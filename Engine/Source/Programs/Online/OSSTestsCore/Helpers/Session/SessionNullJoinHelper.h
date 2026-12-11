// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "HAL/Platform.h"

// Desktop only until the cases are run on the console OSSTests lanes that also use the Null subsystem.
#if PLATFORM_DESKTOP

#include "CoreMinimal.h"
#include "TestDriver.h"
#include "TestHarness.h"

#include "Interfaces/OnlineSessionInterface.h"
#include "OnlineSubsystem.h"
#include "OnlineSessionSettings.h"

/**
 * Calls JoinSession(PlayerNum, SessionName, DesiredSession) and records what it produced:
 * the return value and every OnJoinSessionComplete call for any session name.
 * The step waits until the delegate has fired, ticks once more so a late second call would be counted,
 * then hands the results to the verifier. If the delegate has not fired after MaxWaitTicks ticks, the step
 * fails with the session name and the JoinSession return value and still runs the verifier, so its
 * NumDelegateCalls check reports the missing call. The delegate captures only a shared state object, never the step.
 */
struct FSessionNullJoinStep : public FTestPipeline::FStep
{
	struct FResult
	{
		bool bCallReturned = false;
		int32 NumDelegateCalls = 0;
		FName DelegateSessionName = NAME_None;
		EOnJoinSessionCompleteResult::Type DelegateResult = EOnJoinSessionCompleteResult::UnknownError;
	};

	using FVerifier = TFunction<void(const FResult&)>;

	FSessionNullJoinStep(int32 InPlayerNum, FName InSessionName, TSharedPtr<FOnlineSessionSearchResult>* InDesiredSession, FVerifier&& InVerifier)
		: PlayerNum(InPlayerNum)
		, SessionName(InSessionName)
		, DesiredSession(InDesiredSession)
		, Verifier(MoveTemp(InVerifier))
		, Result(MakeShared<FResult>())
	{}

	virtual ~FSessionNullJoinStep()
	{
		if (OnlineSessionPtr != nullptr && DelegateHandle.IsValid())
		{
			OnlineSessionPtr->ClearOnJoinSessionCompleteDelegate_Handle(DelegateHandle);
		}
	}

	enum class EState { Init, WaitForDelegate, Verify, Done } State = EState::Init;

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		switch (State)
		{
		case EState::Init:
		{
			OnlineSessionPtr = OnlineSubsystem->GetSessionInterface();
			REQUIRE(OnlineSessionPtr != nullptr);
			REQUIRE(DesiredSession != nullptr);
			REQUIRE(DesiredSession->IsValid());

			TSharedRef<FResult> SharedResult = Result;
			DelegateHandle = OnlineSessionPtr->AddOnJoinSessionCompleteDelegate_Handle(FOnJoinSessionCompleteDelegate::CreateLambda(
				[SharedResult](FName InSessionName, EOnJoinSessionCompleteResult::Type InResult)
				{
					++SharedResult->NumDelegateCalls;
					SharedResult->DelegateSessionName = InSessionName;
					SharedResult->DelegateResult = InResult;
				}));

			State = EState::WaitForDelegate;
			Result->bCallReturned = OnlineSessionPtr->JoinSession(PlayerNum, SessionName, *DesiredSession->Get());
			break;
		}
		case EState::WaitForDelegate:
		{
			if (Result->NumDelegateCalls > 0)
			{
				State = EState::Verify;
			}
			else if (++WaitTicks > MaxWaitTicks)
			{
				FAIL_CHECK(TCHAR_TO_UTF8(*FString::Printf(TEXT("OnJoinSessionComplete never fired for session %s (JoinSession returned %s)"),
					*SessionName.ToString(), Result->bCallReturned ? TEXT("true") : TEXT("false"))));
				State = EState::Verify;
			}
			break;
		}
		case EState::Verify:
		{
			OnlineSessionPtr->ClearOnJoinSessionCompleteDelegate_Handle(DelegateHandle);
			DelegateHandle.Reset();
			Verifier(*Result);
			State = EState::Done;
			break;
		}
		case EState::Done:
		{
			return EContinuance::Done;
		}
		}

		return EContinuance::ContinueStepping;
	}

protected:
	int32 PlayerNum = 0;
	FName SessionName;
	TSharedPtr<FOnlineSessionSearchResult>* DesiredSession = nullptr;
	FVerifier Verifier;
	TSharedRef<FResult> Result;
	IOnlineSessionPtr OnlineSessionPtr = nullptr;
	FDelegateHandle DelegateHandle;
	int32 WaitTicks = 0;
	static constexpr int32 MaxWaitTicks = 10;
};

#endif // PLATFORM_DESKTOP
