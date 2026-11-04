// Copyright Epic Games, Inc. All Rights Reserved.

#include "BotTargetSelector.h"
#include "BotsSubsystem.h"
#include "GameFramework/Actor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotTargetSelector)

AActor* UBotTargetSelector::SelectTarget_Implementation(UBotComponent* Bot) const
{
	return nullptr;
}

FVector UBotTargetSelector::GetGoalLocation_Implementation(UBotComponent* Bot, AActor* Target) const
{
	return Target ? Target->GetActorLocation() : FVector::ZeroVector;
}

bool UBotTargetSelector::IsTargetValid_Implementation(UBotComponent* Bot, AActor* Target) const
{
	return IsValid(Target);
}

bool UBotTargetSelector::IsTargetTaken(UBotComponent* Bot, AActor* Target) const
{
	const UBotsSubsystem* Bots = UBotsSubsystem::Get(this);
	return MaxBotsPerTarget > 0 && Bots && Bots->CountTargetClaims(Target, Bot) >= MaxBotsPerTarget;
}
