// Copyright Epic Games, Inc. All Rights Reserved.

#include "Matchers/BotContextMatcher_GameMode.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameStateBase.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotContextMatcher_GameMode)

bool UBotContextMatcher_GameMode::FindActiveContext_Implementation(UBotComponent* Bot, TSubclassOf<UObject> ContextClass, UObject*& OutContext) const
{
	OutContext = nullptr;
	const UWorld* World = GetWorld();
	if (!World || !ContextClass)
	{
		return false;
	}

	if (AGameModeBase* GameMode = World->GetAuthGameMode())
	{
		if (GameMode->IsA(ContextClass))
		{
			OutContext = GameMode;
			return true;
		}
		return false;
	}

	AGameStateBase* GameState = World->GetGameState();
	const bool bReplicatedModeMatches = GameState && GameState->GameModeClass && GameState->GameModeClass->IsChildOf(ContextClass);
	if (bReplicatedModeMatches)
	{
		OutContext = GameState;
	}
	return bReplicatedModeMatches;
}
