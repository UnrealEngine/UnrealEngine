// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Online/OnlineServicesEpicGame.h"

#include "IEOSSDKManager.h"
#include "Online/AchievementsEpicGame.h"
#include "Online/AuthEpicGame.h"
#include "Online/EpicProductUserIdResolverEpicGame.h"
#include "Online/LeaderboardsEpicGame.h"
#include "Online/LobbiesEpicGame.h"
#include "Online/OnlineIdEpicGame.h"
#include "Online/OnlineServicesLog.h"
#include "Online/PlayerReportsEpicGame.h"
#include "Online/PlayerSanctionsEpicGame.h"
#include "Online/SessionsEpicGame.h"
#include "Online/SessionsEpicGameTypes.h"
#include "Online/StatsEpicGame.h"
#include "Online/TitleFileEpicGame.h"
#include "Online/UserFileEpicGame.h"

#if defined(EOS_PLATFORM_BASE_FILE_NAME)
#include EOS_PLATFORM_BASE_FILE_NAME
#endif
#include "eos_sdk.h"

#if WITH_ENGINE
#include "InternetAddrEOS.h"
#include "SocketSubsystemEOS.h"
#include "SocketSubsystemEOSUtils_OnlineServicesEpicGame.h"
#endif

namespace UE::Online {

FOnlineServicesEpicGame::FOnlineServicesEpicGame(FName InInstanceName, FName InInstanceConfigName)
	: Super(GetServiceConfigNameStatic(), InInstanceName, InInstanceConfigName)
{
}

bool FOnlineServicesEpicGame::PreInit()
{
	if(!Super::PreInit())
	{
		return false;
	}

#if WITH_ENGINE
	SocketSubsystem = MakeShared<FSocketSubsystemEOS>(EOSPlatformHandle, MakeShared<FSocketSubsystemEOSUtils_OnlineServicesEpicGame>(*this));
	check(SocketSubsystem);

	FString ErrorStr;
	if (!SocketSubsystem->Init(ErrorStr))
	{
		UE_LOGF(LogOnlineServices, Warning, "[%s] Unable to initialize Socket Subsystem. Error=[%ls]", __FUNCTION__, *ErrorStr);
		return false;
	}
#endif

	return true;
}

void FOnlineServicesEpicGame::RegisterComponents()
{
	Components.Register<FAchievementsEpicGame>(*this);
	Components.Register<FAuthEpicGame>(*this);
	Components.Register<FEpicProductUserIdResolverEpicGame>(*this);
	Components.Register<FLeaderboardsEpicGame>(*this);
	Components.Register<FLobbiesEpicGame>(*this);
	Components.Register<FPlayerReportsEpicGame>(*this);
	Components.Register<FPlayerSanctionsEpicGame>(*this);
	Components.Register<FStatsEpicGame>(*this);
	Components.Register<FSessionsEpicGame>(*this);
	if (EOS_Platform_GetTitleStorageInterface(*GetEOSPlatformHandle()))
	{
		Components.Register<FTitleFileEpicGame>(*this);
	}
	else
	{
		WarnIfEncryptionKeyMissing(TEXT("TitleStorage"));
	}
	if (EOS_Platform_GetPlayerDataStorageInterface(*GetEOSPlatformHandle()))
	{
		Components.Register<FUserFileEpicGame>(*this);
	}
	else
	{
		WarnIfEncryptionKeyMissing(TEXT("PlayerDataStorage"));
	}

	Super::RegisterComponents();
}

void FOnlineServicesEpicGame::Destroy()
{
#if WITH_ENGINE
	if (SocketSubsystem)
	{
		SocketSubsystem->Shutdown();
		SocketSubsystem = nullptr;
	}
#endif

	Super::Destroy();
}

TOnlineResult<FGetResolvedConnectString> FOnlineServicesEpicGame::GetResolvedConnectString(FGetResolvedConnectString::Params&& Params)
{
	if (Params.LobbyId.IsValid())
	{
		ILobbiesPtr Lobbies = GetLobbiesInterface();
		check(Lobbies);

		TOnlineResult<FGetJoinedLobbies> JoinedLobbies = Lobbies->GetJoinedLobbies({ Params.LocalAccountId });
		if (JoinedLobbies.IsOk())
		{
			for (TSharedRef<const FLobby>& Lobby : JoinedLobbies.GetOkValue().Lobbies)
			{
				if (Lobby->LobbyId == Params.LobbyId)
				{
					if (!Lobby->OwnerAccountId.IsValid())
					{
						return TOnlineResult<FGetResolvedConnectString>(Errors::InvalidState());
					}
#if WITH_ENGINE
					//It should look like this: "[EOS:0002aeeb5b2d4388a3752dd6d31222ec]"
					FInternetAddrEOS TempAddr(GetProductUserIdChecked(Lobby->OwnerAccountId));
					return TOnlineResult<FGetResolvedConnectString>({ FString::Printf(TEXT("[%s]"), *TempAddr.ToString(true)) });
#else
					return TOnlineResult<FGetResolvedConnectString>(Errors::NotImplemented());
#endif
				}
			}

			// No matching lobby
			return TOnlineResult<FGetResolvedConnectString>(Errors::NotFound());
		}
		else
		{
			return TOnlineResult<FGetResolvedConnectString>(JoinedLobbies.GetErrorValue());
		}
	}
	else if (Params.SessionId.IsValid())
	{
		ISessionsPtr Sessions = GetSessionsInterface();
		check(Sessions);

		TOnlineResult<FGetSessionById> Result = Sessions->GetSessionById({ Params.SessionId });
		if (Result.IsOk())
		{
			TSharedRef<const ISession> Session = Result.GetOkValue().Session;

			if (Session->GetSessionInfo().bIsDedicatedServerSession)
			{
				if (const FCustomSessionSetting* HostAddressSetting = Session->GetSessionSettings().CustomSettings.Find(EPICGAME_HOST_ADDRESS_ATTRIBUTE_KEY))
				{
					const FString& HostAddress = HostAddressSetting->Data.GetString();
					if (!HostAddress.IsEmpty())
					{
						return TOnlineResult<FGetResolvedConnectString>({ HostAddress });
					}
				}
				return TOnlineResult<FGetResolvedConnectString>(Errors::InvalidState());
			}

			if (!Session->GetOwnerAccountId().IsValid())
			{
				return TOnlineResult<FGetResolvedConnectString>(Errors::InvalidState());
			}
#if WITH_ENGINE
			//It should look like this: "[EOS:0002aeeb5b2d4388a3752dd6d31222ec]"
			FInternetAddrEOS TempAddr(GetProductUserIdChecked(Session->GetOwnerAccountId()));
			return TOnlineResult<FGetResolvedConnectString>({ FString::Printf(TEXT("[%s]"), *TempAddr.ToString(true)) });
#else
			return TOnlineResult<FGetResolvedConnectString>(Errors::NotImplemented());
#endif
		}
		else
		{
			return TOnlineResult<FGetResolvedConnectString>(Result.GetErrorValue());
		}
	}

	// No valid lobby or session id set
	return TOnlineResult<FGetResolvedConnectString>(Errors::InvalidParams());
}

/* UE::Online */ }
