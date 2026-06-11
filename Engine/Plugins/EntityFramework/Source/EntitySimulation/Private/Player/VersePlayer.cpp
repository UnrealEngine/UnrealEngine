// Copyright Epic Games, Inc. All Rights Reserved.

#include "Player/VersePlayer.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"

#include "Simulation.player.gen.ipp"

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

}
