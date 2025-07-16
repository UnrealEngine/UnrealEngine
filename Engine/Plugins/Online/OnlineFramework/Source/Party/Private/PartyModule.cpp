// Copyright Epic Games, Inc. All Rights Reserved.

#include "PartyModule.h"

#include "HAL/IConsoleManager.h"

IMPLEMENT_MODULE(FPartyModule, Party);

DEFINE_LOG_CATEGORY(LogParty);

#if STATS
DEFINE_STAT(STAT_PartyStat1);
#endif

void FPartyModule::StartupModule()
{	
}

void FPartyModule::ShutdownModule()
{
}

#if !UE_BUILD_SHIPPING
	/**
		* CVar to enable usage of Online Services Presence
		*/
	static TAutoConsoleVariable<int32> CVar_OnlineFramework_Party_IsOnlineServicesPresenceEnabled(
		TEXT("onlineframework.party.isonlineservicespresenceenabled"),
		0,
		TEXT("Whether relevant systems should use OnlineServices for Presence operations"));
#endif