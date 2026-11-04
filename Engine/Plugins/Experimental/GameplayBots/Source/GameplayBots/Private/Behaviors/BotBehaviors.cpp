// Copyright Epic Games, Inc. All Rights Reserved.

#include "Behaviors/BotBehaviors.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotBehaviors)

void UBotBehavior_Wait::StartBehavior_Implementation(UBotComponent* Bot)
{
	Elapsed = 0.f;
}

EBotBehaviorStatus UBotBehavior_Wait::TickBehavior_Implementation(UBotComponent* Bot, float DeltaSeconds)
{
	Elapsed += DeltaSeconds;
	return Elapsed >= Seconds ? EBotBehaviorStatus::Succeeded : EBotBehaviorStatus::Running;
}
