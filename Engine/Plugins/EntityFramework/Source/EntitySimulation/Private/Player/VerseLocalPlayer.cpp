// Copyright Epic Games, Inc. All Rights Reserved.

#include "Player/VersePlayer.h"

#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"

#include "EntitySimulation.Simulation.gen.h"
#include "EntitySimulation.Simulation.gen.ipp"

namespace verse
{

// (Player:player).IsLocal[]: the machine Player plays on.
TOptional<EVerseTrue> Simulation::operator_U_2eIsLocal_U(TNonNullPtr<player> Player)
{
	// The controller of a player is known on the server for every player and on a client for that client's own players only.
	if (const APlayerController* Controller = Player->GetPlayerController())
	{
		return Controller->IsLocalController() ? TOptional<EVerseTrue>{ EVerseTrue::Value } : NullOpt;
	}

	// A client learns the controller of its own player from the replicated id, once the player state of that id has arrived
	// (agent::OnWorldOrNetIdChanged). Until then the id alone answers: it is the id of one of this machine's players, or not.
	const UWorld* World = Player->GetWorld();
	const FUniqueNetIdRepl& NetId = Player->GetNetId();
	if (World == nullptr || !World->IsNetMode(NM_Client) || !NetId.IsValid())
	{
		return NullOpt;
	}
	if (const UGameInstance* GameInstance = World->GetGameInstance())
	{
		for (const ULocalPlayer* LocalPlayer : GameInstance->GetLocalPlayers())
		{
			if (LocalPlayer == nullptr)
			{
				continue;
			}
			if (LocalPlayer->GetPreferredUniqueNetId() == NetId)
			{
				return EVerseTrue::Value;
			}
			const APlayerController* Controller = LocalPlayer->GetPlayerController(World);
			const APlayerState* PlayerState = Controller ? Controller->PlayerState.Get() : nullptr;
			if (PlayerState != nullptr && PlayerState->GetUniqueId() == NetId)
			{
				return EVerseTrue::Value;
			}
		}
	}
	return NullOpt;
}

} // namespace verse
