// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selectors/BotCombatSelectors.h"
#include "BotCombatFeature.h"
#include "BotComponent.h"
#include "BotGameAdapter.h"
#include "BotQueries.h"
#include "GameFramework/Pawn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotCombatSelectors)

AActor* UBotTargetSelector_NearestHostile::SelectTarget_Implementation(UBotComponent* Bot) const
{
	APawn* Self = Bot ? Bot->GetPawn() : nullptr;
	const UBotGameAdapter* Adapter = Bot ? Bot->GetGameAdapter() : nullptr;
	const UBotCombatFeature* Combat = UBotCombatFeature::Get(Bot);
	if (!Self || !Adapter || !Combat)
	{
		return nullptr;
	}

	return GameplayBots::FindNearestActor(GetWorld(), APawn::StaticClass(), Self, MaxDistance, [this, Self, Adapter, Combat](const AActor& Candidate)
	{
		APawn* CandidatePawn = const_cast<APawn*>(Cast<APawn>(&Candidate));
		return Adapter->IsAlive(CandidatePawn)
			&& Combat->AreHostile(Self, CandidatePawn)
			&& (!bRequireLineOfSight || GameplayBots::HasLineOfSight(Self, CandidatePawn));
	});
}
