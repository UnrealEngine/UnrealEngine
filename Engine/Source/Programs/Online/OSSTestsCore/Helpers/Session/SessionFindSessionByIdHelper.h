// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "CoreMinimal.h"
#include "TestDriver.h"
#include "TestHarness.h"

#include "Interfaces/OnlineSessionInterface.h"
#include "OnlineSubsystem.h"

struct FSessionFindSessionByIdStep : public FTestPipeline::FStep
{
	FSessionFindSessionByIdStep(FUniqueNetIdPtr* InSearchingUserId, FUniqueNetIdPtr* InFriendId, TSharedPtr<FNamedOnlineSession>* InNamedOnlineSession, TFunction<void(TSharedPtr<FOnlineSessionSearchResult>)>&& InStateSaver = [](TSharedPtr<FOnlineSessionSearchResult>) {})
		: SearchingUserId(InSearchingUserId)
		, FriendId(InFriendId)
		, NamedOnlineSession(InNamedOnlineSession)
		, StateSaver(InStateSaver)
	{}

	FSessionFindSessionByIdStep(FUniqueNetIdPtr* InSearchingUserId, FUniqueNetIdPtr* InFriendId, TSharedPtr<FNamedOnlineSession>* InNamedOnlineSession, const FString& InSessionKey, TFunction<void(TSharedPtr<FOnlineSessionSearchResult>)>&& InStateSaver = [](TSharedPtr<FOnlineSessionSearchResult>) {})
		: SearchingUserId(InSearchingUserId)
		, FriendId(InFriendId)
		, NamedOnlineSession(InNamedOnlineSession)
		, SessionKey(InSessionKey)
		, StateSaver(InStateSaver)
		, bUseOverload(true)
	{}

	virtual ~FSessionFindSessionByIdStep()
	{
		if (OnlineSessionPtr != nullptr)
		{
			if (OnlineSessionPtr->OnFindSessionsCompleteDelegates.IsBound())
			{
				OnlineSessionPtr->OnFindSessionsCompleteDelegates.Clear();
			}
			OnlineSessionPtr = nullptr;
		}
	};

	enum class EState { Init, FindSessionByIdCall, FindSessionByIdCalled, FindSessionByIdCompleted, ClearDelegates, Done } State = EState::Init;

	FOnSingleSessionResultCompleteDelegate FindSessionsByIdDelegate = FOnSingleSessionResultCompleteDelegate::CreateLambda([this](int32 InLocalUserNum, bool bWasSuccessful, const FOnlineSessionSearchResult& InSearchResult)
		{
			CHECK(State == EState::FindSessionByIdCalled);
			CHECK(LocalUserNum == InLocalUserNum);
			CHECK(bWasSuccessful);

			SearchResult = MakeShared<FOnlineSessionSearchResult>(InSearchResult);

			State = EState::FindSessionByIdCompleted;
		});

	virtual EContinuance Tick(IOnlineSubsystem* OnlineSubsystem) override
	{
		switch (State)
		{
		case EState::Init:
		{
			OnlineSessionPtr = OnlineSubsystem->GetSessionInterface();
			REQUIRE(OnlineSessionPtr != nullptr);

			State = EState::FindSessionByIdCall;
			break;
		}
		case EState::FindSessionByIdCall:
		{
			State = EState::FindSessionByIdCalled;
			REQUIRE(NamedOnlineSession != nullptr);
			REQUIRE(NamedOnlineSession->IsValid() == true);
			REQUIRE((*NamedOnlineSession)->SessionInfo.IsValid() == true);

			bool Result = false;
			if (bUseOverload)
			{
				Result = OnlineSessionPtr->FindSessionById(*SearchingUserId->Get(), (*NamedOnlineSession)->SessionInfo->GetSessionId(), *FriendId->Get(), SessionKey, FindSessionsByIdDelegate);
			}
			else
			{
				Result = OnlineSessionPtr->FindSessionById(*SearchingUserId->Get(), (*NamedOnlineSession)->SessionInfo->GetSessionId(), *FriendId->Get(), FindSessionsByIdDelegate);
			}
			REQUIRE(Result == true);
			break;
		}
		case EState::FindSessionByIdCalled:
		{
			break;
		}
		case EState::FindSessionByIdCompleted:
		{
			REQUIRE(SearchResult.IsValid() == true);
			REQUIRE(SearchResult->Session.SessionInfo.IsValid() == true);
			CHECK((*NamedOnlineSession)->SessionInfo->GetSessionId() == SearchResult->Session.SessionInfo->GetSessionId());
			StateSaver(MoveTemp(SearchResult));

			State = EState::ClearDelegates;
			break;
		}
		case EState::ClearDelegates:
		{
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
	int32 LocalUserNum = 0;
	FUniqueNetIdPtr* SearchingUserId = nullptr;
	FUniqueNetIdPtr* FriendId = nullptr;
	TSharedPtr<FNamedOnlineSession>* NamedOnlineSession = nullptr;
	FString SessionKey = TEXT("");
	TFunction<void(TSharedPtr<FOnlineSessionSearchResult>)> StateSaver;
	TSharedPtr<FOnlineSessionSearchResult> SearchResult = nullptr;
	bool bUseOverload = false;
	IOnlineSessionPtr OnlineSessionPtr = nullptr;
};