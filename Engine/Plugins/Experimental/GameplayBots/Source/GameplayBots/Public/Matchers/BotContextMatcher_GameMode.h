// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BotContextMatcher.h"
#include "BotContextMatcher_GameMode.generated.h"

/** Active when the current game mode is a ContextClass. Clients have no game mode, so they read GameState->GameModeClass. */
UCLASS(meta = (DisplayName = "Game Mode"))
class GAMEPLAYBOTS_API UBotContextMatcher_GameMode : public UBotContextMatcher
{
	GENERATED_BODY()

public:
	virtual bool FindActiveContext_Implementation(UBotComponent* Bot, TSubclassOf<UObject> ContextClass, UObject*& OutContext) const override;
};
