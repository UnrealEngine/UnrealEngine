// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "AsyncTestStep.h"
#include "Helpers/Auth/AuthLogout.h"
#include "OnlineCatchHelper.h"
#include "TestDriver.h"
#include "TestHarness.h"
#include "Online/Auth.h"
#include "Online/AuthCommon.h"
#include "Online/OnlineAsyncOp.h"
#include "Online/OnlineServicesRegistry.h"

/** Logs in to the source services with the given credentials, then logs in to the services under test with the source's external auth token. */
struct FAuthLoginWithExternalAuthStep : public FAsyncTestStep
{
	FAuthLoginWithExternalAuthStep(UE::Online::EOnlineServices InSourceServicesType, UE::Online::FAuthLogin::Params&& InSourceLoginParams)
		: SourceServicesType(InSourceServicesType)
		, SourceLoginParams(MoveTemp(InSourceLoginParams))
	{
	}

	virtual ~FAuthLoginWithExternalAuthStep() = default;

	virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& Services) override
	{
		OnlineAuthPtr = Services->GetAuthInterface();
		REQUIRE(OnlineAuthPtr);

		IOnlineServicesPtr SourceServices = FOnlineServicesRegistry::Get().GetNamedServicesInstance(SourceServicesType, NAME_None, NAME_None);
		REQUIRE(SourceServices);
		SourceAuthPtr = SourceServices->GetAuthInterface();
		REQUIRE(SourceAuthPtr);

		const FPlatformUserId PlatformUserId = SourceLoginParams.PlatformUserId;

		TOnlineResult<FAuthGetLocalOnlineUserByPlatformUserId> LocalOnlineUserResult = OnlineAuthPtr->GetLocalOnlineUserByPlatformUserId({ PlatformUserId });
		if (LocalOnlineUserResult.IsOk() && LocalOnlineUserResult.GetOkValue().AccountInfo->LoginStatus == UE::Online::ELoginStatus::LoggedIn)
		{
			Promise->SetValue(true);
			return;
		}

		TOnlineResult<FAuthGetLocalOnlineUserByPlatformUserId> SourceOnlineUserResult = SourceAuthPtr->GetLocalOnlineUserByPlatformUserId({ PlatformUserId });
		if (SourceOnlineUserResult.IsOk() && SourceOnlineUserResult.GetOkValue().AccountInfo->LoginStatus == UE::Online::ELoginStatus::LoggedIn)
		{
			LoginWithExternalAuthToken(SourceOnlineUserResult.GetOkValue().AccountInfo->AccountId, MoveTemp(Promise));
			return;
		}

		SourceAuthPtr->Login(MoveTemp(SourceLoginParams))
			.OnComplete([this, Promise = MoveTemp(Promise)](const TOnlineResult<FAuthLogin>& Result) mutable
			{
				REQUIRE_OP(Result);
				LoginWithExternalAuthToken(Result.GetOkValue().AccountInfo->AccountId, MoveTemp(Promise));
			});
	}

protected:
	void LoginWithExternalAuthToken(UE::Online::FAccountId SourceAccountId, FAsyncStepResult&& Promise)
	{
		const FPlatformUserId PlatformUserId = SourceLoginParams.PlatformUserId;
		FAuthQueryExternalAuthToken::Params QueryParams;
		QueryParams.LocalAccountId = SourceAccountId;
		SourceAuthPtr->QueryExternalAuthToken(MoveTemp(QueryParams))
			.OnComplete([this, PlatformUserId, Promise = MoveTemp(Promise)](const TOnlineResult<FAuthQueryExternalAuthToken>& Result) mutable
			{
				REQUIRE_OP(Result);

				FAuthLogin::Params LoginParams;
				LoginParams.PlatformUserId = PlatformUserId;
				LoginParams.CredentialsType = LoginCredentialsType::ExternalAuth;
				LoginParams.CredentialsToken.Emplace<UE::Online::FExternalAuthToken>(Result.GetOkValue().ExternalAuthToken);

				OnlineAuthPtr->Login(MoveTemp(LoginParams))
					.OnComplete([this, Promise = MoveTemp(Promise)](const TOnlineResult<FAuthLogin>& LoginResult) mutable
					{
						CHECK_OP(LoginResult);
						if (LoginResult.IsOk())
						{
							CHECK_OP(OnlineAuthPtr->GetLocalOnlineUserByOnlineAccountId({ LoginResult.GetOkValue().AccountInfo->AccountId }));
						}
						Promise->SetValue(true);
					});
			});
	}

	UE::Online::EOnlineServices SourceServicesType;
	UE::Online::FAuthLogin::Params SourceLoginParams;
	UE::Online::IAuthPtr OnlineAuthPtr = nullptr;
	UE::Online::IAuthPtr SourceAuthPtr = nullptr;
};

/** Logs the user out of the source services that FAuthLoginWithExternalAuthStep logged in to. */
struct FAuthLogoutExternalAuthSourceStep : public FAuthLogoutStep
{
	FAuthLogoutExternalAuthSourceStep(UE::Online::EOnlineServices InSourceServicesType, FPlatformUserId InPlatformUserId)
		: FAuthLogoutStep(InPlatformUserId)
		, SourceServicesType(InSourceServicesType)
	{
	}

	virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& Services) override
	{
		IOnlineServicesPtr SourceServices = UE::Online::FOnlineServicesRegistry::Get().GetNamedServicesInstance(SourceServicesType, NAME_None, NAME_None);
		REQUIRE(SourceServices);
		FAuthLogoutStep::Run(MoveTemp(Promise), SourceServices);
	}

protected:
	UE::Online::EOnlineServices SourceServicesType;
};
