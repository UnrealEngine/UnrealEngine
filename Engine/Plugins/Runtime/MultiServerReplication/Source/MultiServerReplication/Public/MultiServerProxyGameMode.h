// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameFramework/GameModeBase.h"

#include "MultiServerProxyGameMode.generated.h"

/**
 * The game mode a proxy process runs instead of the project's own.
 *
 * A proxy is a cache that passes state between game clients and game servers, so it never simulates
 * gameplay and its game mode has almost nothing left to do.
 *
 * This class deliberately adds no behaviour to AGameModeBase beyond a startup log line. Everything
 * the proxy still needs from a game mode comes from the base class: a game state actor to occupy
 * UWorld::GameState until the backends' game states are relayed in, a game session for the
 * MaxPlayers check AGameModeBase::PreLogin still performs, and a class path for the NMT_Welcome
 * message. Projects select it with the net.proxy.GameModeClass console variable.
 */
UCLASS()
class MULTISERVERREPLICATION_API AMultiServerProxyGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:

	//~ Begin AGameModeBase interface
	virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;
	//~ End AGameModeBase interface
};
