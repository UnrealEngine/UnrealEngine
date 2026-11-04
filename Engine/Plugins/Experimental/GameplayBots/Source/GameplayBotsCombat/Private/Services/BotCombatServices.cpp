// Copyright Epic Games, Inc. All Rights Reserved.

#include "Services/BotCombatServices.h"
#include "BotCombatFeature.h"
#include "BotComponent.h"
#include "BotQueries.h"
#include "GameFramework/Pawn.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotCombatServices)

UBotService_FightWhileRunning::UBotService_FightWhileRunning()
{
	IntervalSeconds = 0.25f;
	RequiredFeatures.Add(UBotCombatFeature::StaticClass());
}

void UBotService_FightWhileRunning::StartService_Implementation(UBotComponent* Bot)
{
	bFighting = false;
}

void UBotService_FightWhileRunning::TickService_Implementation(UBotComponent* Bot, float DeltaSeconds)
{
	UBotCombatFeature* Combat = UBotCombatFeature::Get(Bot);
	if (!Combat || Range <= 0.f)
	{
		return;
	}

	AActor* Enemy = GameplayBots::FindNearestActor(GetWorld(), APawn::StaticClass(), Bot->GetPawn(), Range, [Combat](const AActor& Candidate)
	{
		return Combat->IsVisibleEnemy(const_cast<APawn*>(Cast<APawn>(&Candidate)));
	});

	if (Enemy)
	{
		if (Combat->GetAimTarget() != Enemy)
		{
			Combat->SetAimTarget(Enemy);
		}
		Combat->StartFiring();
		bFighting = true;
	}
	else if (bFighting)
	{
		Combat->StopFiring();
		Combat->ClearAimTarget();
		bFighting = false;
	}
}

void UBotService_FightWhileRunning::StopService_Implementation(UBotComponent* Bot)
{
	UBotCombatFeature* Combat = UBotCombatFeature::Get(Bot);
	if (bFighting && Combat)
	{
		Combat->StopFiring();
		Combat->ClearAimTarget();
	}
	bFighting = false;
}
