// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_ENGINE
#include "SocketSubsystemEOSUtils_OnlineServicesEpicGame.h"

#include "Online/Auth.h"
#include "Online/OnlineIdEpicGame.h"
#include "Online/Lobbies.h"
#include "Online/OnlineServicesEpicGame.h"
#include "Online/OnlineServicesLog.h"
#include "Online/OnlineUtils.h"

namespace UE::Online {

FSocketSubsystemEOSUtils_OnlineServicesEpicGame::FSocketSubsystemEOSUtils_OnlineServicesEpicGame(FOnlineServicesEpicGame& InServicesEpicGame)
	: ServicesEpicGame(InServicesEpicGame)
{
}

FSocketSubsystemEOSUtils_OnlineServicesEpicGame::~FSocketSubsystemEOSUtils_OnlineServicesEpicGame()
{
}

#if WITH_EOS_P2P
EOS_ProductUserId FSocketSubsystemEOSUtils_OnlineServicesEpicGame::GetLocalUserId()
{
	EOS_ProductUserId Result = nullptr;

	IAuthPtr AuthEOS = ServicesEpicGame.GetAuthInterface();
	check(AuthEOS);

	FAuthGetLocalOnlineUserByPlatformUserId::Params AuthParams;
	AuthParams.PlatformUserId = FPlatformMisc::GetPlatformUserForUserIndex(0);
	TOnlineResult<FAuthGetLocalOnlineUserByPlatformUserId> AuthResult = AuthEOS->GetLocalOnlineUserByPlatformUserId(MoveTemp(AuthParams));
	if (AuthResult.IsOk())
	{
		UE::Online::FAuthGetLocalOnlineUserByPlatformUserId::Result OkValue = AuthResult.GetOkValue();

		Result = GetProductUserId(OkValue.AccountInfo->AccountId);
	}
	else
	{
		UE_LOGF(LogOnlineServices, Verbose, "[%s] Unable to get account for platform user id [%ls]. Error=[%ls]", __FUNCTION__, *ToLogString(AuthParams.PlatformUserId), *AuthResult.GetErrorValue().GetLogString(true));
	}

	return Result;
}
#endif // WITH_EOS_P2P

bool FSocketSubsystemEOSUtils_OnlineServicesEpicGame::IsLoggedIn()
{
	IAuthPtr Auth = ServicesEpicGame.GetAuthInterface();
	check(Auth);

	return Auth->IsLoggedIn(FPlatformMisc::GetPlatformUserForUserIndex(0));
}

FString FSocketSubsystemEOSUtils_OnlineServicesEpicGame::GetSessionId()
{
	FString Result;

	IAuthPtr AuthEOS = ServicesEpicGame.GetAuthInterface();
	check(AuthEOS);

	FAuthGetLocalOnlineUserByPlatformUserId::Params AuthParams;
	AuthParams.PlatformUserId = FPlatformMisc::GetPlatformUserForUserIndex(0);
	TOnlineResult<FAuthGetLocalOnlineUserByPlatformUserId> AuthResult = AuthEOS->GetLocalOnlineUserByPlatformUserId(MoveTemp(AuthParams));
	if (AuthResult.IsOk())
	{
		FAuthGetLocalOnlineUserByPlatformUserId::Result* AuthOkValue = AuthResult.TryGetOkValue();

		ILobbiesPtr LobbiesEOS = ServicesEpicGame.GetLobbiesInterface();
		check(LobbiesEOS);

		FGetJoinedLobbies::Params LobbiesParams;
		LobbiesParams.LocalAccountId = AuthOkValue->AccountInfo->AccountId;
		TOnlineResult<FGetJoinedLobbies> LobbiesResult = LobbiesEOS->GetJoinedLobbies(MoveTemp(LobbiesParams));
		if (LobbiesResult.IsOk())
		{
			FGetJoinedLobbies::Result* LobbiesOkValue = LobbiesResult.TryGetOkValue();

			// TODO: Pending support in Lobbies interface
			/*for (TSharedRef<FLobby> Lobby : LobbiesOkValue->Lobbies)
			{
					if (Lobby->SessionName == NAME_GameSession)
					Result = LobbiesEOS->GetLobbyIdString(Lobby);
			}*/
		}
		else
		{
			UE_LOGF(LogOnlineServices, Verbose, "[%s] Unable to get joined lobbies for local user id [%ls]. Error=[%ls]", __FUNCTION__, *ToLogString(LobbiesParams.LocalAccountId), *AuthResult.GetErrorValue().GetLogString(true));
		}
	}
	else
	{
		UE_LOGF(LogOnlineServices, Verbose, "[%s] Unable to get account for platform user id [%ls]. Error=[%ls]", __FUNCTION__, *ToLogString(AuthParams.PlatformUserId), *AuthResult.GetErrorValue().GetLogString(true));
	}

	return Result;
}

FName FSocketSubsystemEOSUtils_OnlineServicesEpicGame::GetSubsystemInstanceName()
{
	return ServicesEpicGame.GetInstanceName();
}

/* UE::Online */}

#endif // WITH_ENGINE
