// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selectors/BotTargetSelectors.h"
#include "BotComponent.h"
#include "BotQueries.h"
#include "GameFramework/Pawn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotTargetSelectors)

bool UBotTargetSelector_NearestActorOfClass::IsCandidate_Implementation(UBotComponent* Bot, AActor* Candidate) const
{
	return true;
}

AActor* UBotTargetSelector_NearestActorOfClass::SelectTarget_Implementation(UBotComponent* Bot) const
{
	return GameplayBots::FindNearestActor(GetWorld(), ActorClass, Bot ? Bot->GetPawn() : nullptr, MaxDistance, [this, Bot](const AActor& Candidate)
	{
		AActor* CandidateActor = const_cast<AActor*>(&Candidate);
		return IsCandidate(Bot, CandidateActor) && !IsTargetTaken(Bot, CandidateActor);
	});
}

bool UBotTargetSelector_NearestActorOfClass::IsTargetValid_Implementation(UBotComponent* Bot, AActor* Target) const
{
	return IsValid(Target) && IsCandidate(Bot, Target);
}

AActor* UBotTargetSelector_Context::SelectTarget_Implementation(UBotComponent* Bot) const
{
	return Bot ? Cast<AActor>(Bot->GetContext()) : nullptr;
}
