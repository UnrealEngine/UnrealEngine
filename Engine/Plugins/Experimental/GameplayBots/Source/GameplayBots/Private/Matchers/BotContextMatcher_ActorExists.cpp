// Copyright Epic Games, Inc. All Rights Reserved.

#include "Matchers/BotContextMatcher_ActorExists.h"
#include "BotComponent.h"
#include "BotQueries.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotContextMatcher_ActorExists)

bool UBotContextMatcher_ActorExists::FindActiveContext_Implementation(UBotComponent* Bot, TSubclassOf<UObject> ContextClass, UObject*& OutContext) const
{
	OutContext = nullptr;
	if (!ContextClass || !ContextClass->IsChildOf(AActor::StaticClass()))
	{
		return false;
	}

	const APawn* Pawn = Bot ? Bot->GetPawn() : nullptr;
	OutContext = GameplayBots::FindNearestActor(GetWorld(), TSubclassOf<AActor>(*ContextClass), Pawn, MaxDistance);
	return OutContext != nullptr;
}
