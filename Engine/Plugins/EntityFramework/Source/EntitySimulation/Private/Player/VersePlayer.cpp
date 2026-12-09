// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Player/VersePlayer.h"
#include "Containers/ArrayView.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"

#include "Simulation.player.gen.ipp"

DEFINE_LOG_CATEGORY_STATIC(LogVersePlayer, Log, All);

namespace verse
{

PLAYER_IMPL()

APlayerController* player::GetPlayerController() const
{
	return Cast<APlayerController>(GetController());
}

bool player::IsValidWeakMapKey() const
{
	return bActive;
}

TOptional<EVerseTrue> player::IsActive()
{
	return bActive ? TOptional{EVerseTrue::Value} : TOptional<EVerseTrue>{};
}

void player::SetActive(bool bArg)
{
	bActive = bArg;
}

player* player::GetPlayerForController(const UWorld* World, APlayerController* InPlayerController)
{
	return Cast<player>(GetAgentForController(World, InPlayerController));
}

player* player::GetPlayerForNetId(const UWorld* World, const FUniqueNetIdRepl& UniqueId)
{
	return Cast<player>(GetAgentForNetId(World, UniqueId));
}

TArray<player*, TInlineAllocator<4>> player::GetLocalPlayers(const UWorld* World)
{
	TArray<player*, TInlineAllocator<4>> LocalPlayers;

	if (World == nullptr)
	{
		UE_LOGFMT(LogVersePlayer, Warning, "player::GetLocalPlayers: null world; no local players resolved.");
		return LocalPlayers;
	}

	const UGameInstance* const GameInstance = World->GetGameInstance();
	if (GameInstance == nullptr)
	{
		UE_LOGF(LogVersePlayer, Warning, "player::GetLocalPlayers: world '%ls' has no game instance; no local players resolved.", *GetPathNameSafe(World));
		return LocalPlayers;
	}

	const TConstArrayView<ULocalPlayer*> EngineLocalPlayers = GameInstance->GetLocalPlayers();
	LocalPlayers.Reserve(EngineLocalPlayers.Num());

	for (const ULocalPlayer* const LocalPlayer : EngineLocalPlayers)
	{
		if (LocalPlayer == nullptr)
		{
			UE_LOGF(LogVersePlayer, Warning, "player::GetLocalPlayers: world '%ls' has a null local player entry; skipped.", *GetPathNameSafe(World));
			continue;
		}

		const APlayerController* const Controller = LocalPlayer->GetPlayerController(World);
		if (!IsValid(Controller))
		{
			UE_LOGF(LogVersePlayer, Verbose, "player::GetLocalPlayers: local player '%ls' has no controller yet.", *GetNameSafe(LocalPlayer));
			continue;
		}

		if (Controller->PlayerState == nullptr)
		{
			UE_LOGF(LogVersePlayer, Verbose, "player::GetLocalPlayers: controller '%ls' has no player state yet.", *GetNameSafe(Controller));
			continue;
		}

		const FUniqueNetIdRepl& UniqueId = Controller->PlayerState->GetUniqueId();
		// By net id: on a client this finds the replicated agent instead of creating one.
		player* const LocalVersePlayer = GetPlayerForNetId(World, UniqueId);
		if (LocalVersePlayer == nullptr)
		{
			UE_LOGF(LogVersePlayer, Warning, "player::GetLocalPlayers: no verse player for controller '%ls'; skipped.", *GetNameSafe(Controller));
			continue;
		}

		LocalPlayers.Add(LocalVersePlayer);
	}

	return LocalPlayers;
}

}
