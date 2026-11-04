// Copyright Epic Games, Inc. All Rights Reserved.

#include "Behaviors/BotCombatBehaviors.h"
#include "BotCombatFeature.h"
#include "BotComponent.h"
#include "BotGameAdapter.h"
#include "BotMovementFeature.h"
#include "BotQueries.h"
#include "BotTargetSelector.h"
#include "GameFramework/Pawn.h"
#include "Selectors/BotCombatSelectors.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotCombatBehaviors)

UBotBehavior_Engage::UBotBehavior_Engage()
{
	Priority = 50.f;
	TimeoutSeconds = 20.f;
	Target = CreateDefaultSubobject<UBotTargetSelector_NearestHostile>(TEXT("Target"));
	RequiredFeatures.Add(UBotCombatFeature::StaticClass());
}

bool UBotBehavior_Engage::CanStart_Implementation(UBotComponent* Bot)
{
	return UBotCombatFeature::Get(Bot) && Target && Target->SelectTarget(Bot) != nullptr;
}

void UBotBehavior_Engage::StartBehavior_Implementation(UBotComponent* Bot)
{
	Enemy = Target ? Target->SelectTarget(Bot) : nullptr;
	SecondsWithoutSight = 0.f;
	bClosingIn = false;
	if (UBotCombatFeature* Combat = UBotCombatFeature::Get(Bot))
	{
		Combat->SetAimTarget(Enemy);
	}
}

EBotBehaviorStatus UBotBehavior_Engage::TickBehavior_Implementation(UBotComponent* Bot, float DeltaSeconds)
{
	UBotCombatFeature* Combat = UBotCombatFeature::Get(Bot);
	if (!Combat)
	{
		return EBotBehaviorStatus::Failed;
	}

	APawn* EnemyPawn = Cast<APawn>(Enemy);
	const UBotGameAdapter* Adapter = Bot->GetGameAdapter();
	const bool bEnemyAlive = EnemyPawn ? (Adapter && Adapter->IsAlive(EnemyPawn)) : IsValid(Enemy);
	if (!bEnemyAlive)
	{
		return EBotBehaviorStatus::Succeeded;
	}

	APawn* Self = Bot->GetPawn();
	if (!GameplayBots::HasLineOfSight(Self, Enemy))
	{
		Combat->StopFiring();
		SecondsWithoutSight += DeltaSeconds;
		return SecondsWithoutSight >= LoseSightSeconds ? EBotBehaviorStatus::Failed : EBotBehaviorStatus::Running;
	}

	SecondsWithoutSight = 0.f;
	Combat->StartFiring();

	// Without a movement feature the bot fights from where it stands
	UBotMovementFeature* Movement = UBotMovementFeature::Get(Bot);
	const bool bTooFar = !(Self && FVector::Dist(Self->GetActorLocation(), Enemy->GetActorLocation()) <= PreferredRange);
	if (Movement && bTooFar && !Movement->IsMoving())
	{
		bClosingIn = Movement->MoveToActor(Enemy, PreferredRange * 0.5f);
	}
	else if (Movement && !bTooFar && bClosingIn)
	{
		Movement->StopMovement();
		bClosingIn = false;
	}
	return EBotBehaviorStatus::Running;
}
