// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Agent/VerseAgent.h"
#include "Containers/Array.h"
#include "GameFramework/OnlineReplStructs.h"

#include "Simulation.player.gen.h"

#define UE_API ENTITYSIMULATION_API

class APlayerController;
class UWorld;

namespace verse {

class player : public agent
{
	PLAYER_DEF()

public:
	UE_API APlayerController* GetPlayerController() const;

	UE_API virtual bool IsValidWeakMapKey() const override;

	UE_API TOptional<EVerseTrue> IsActive();

	UE_API void SetActive(bool);

	static UE_API player* GetPlayerForController(const UWorld* World, APlayerController* InPlayerController);

	static UE_API player* GetPlayerForNetId(const UWorld* World, const FUniqueNetIdRepl& UniqueId);

	/**
	 * The players at this machine: more than one under split screen, none on a dedicated server.
	 * A player whose controller or player state has not arrived yet is left out, and appears once it has.
	 * Empty when World is null or has no game instance.
	 */
	static UE_API TArray<player*, TInlineAllocator<4>> GetLocalPlayers(const UWorld* World);

private:

	// `true` if the `player` is between `OnGameModePostLoginEvent` and
	// `OnGameModeLogoutEvent` events.  Initialized to `true` under the
	// assumption `player`s are only initially created that map to a logged-in
	// `AController`.
	// TODO
	// If a player rejoins, currently they will receive a new `player` value,
	// and so a later `OnGameModePostLoginEvent` will not update the existing
	// `player` (leaving them invalid).  This has appropriate semantics, but
	// better would be to use the same `player` on rejoin.
	bool bActive = true;
};

}

#undef UE_API
