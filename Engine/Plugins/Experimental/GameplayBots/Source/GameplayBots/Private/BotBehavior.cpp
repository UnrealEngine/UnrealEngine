// Copyright Epic Games, Inc. All Rights Reserved.

#include "BotBehavior.h"
#include "Algo/AllOf.h"
#include "BotComponent.h"
#include "BotCondition.h"
#include "BotFeature.h"
#include "BotService.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotBehavior)

bool UBotBehavior::AreConditionsMet(UBotComponent* Bot) const
{
	return Algo::AllOf(Conditions, [Bot](const UBotCondition* Condition) { return !Condition || Condition->Passes(Bot); });
}

bool UBotBehavior::HasRequiredFeatures(const UBotComponent* Bot) const
{
	return Algo::AllOf(RequiredFeatures, [Bot](const TSubclassOf<UBotFeature>& Required) { return !Required || Bot->GetFeature(Required); });
}

void UBotBehavior::StartServices(UBotComponent* Bot)
{
	for (UBotService* Service : Services)
	{
		if (Service)
		{
			Service->Start(Bot);
		}
	}
}

void UBotBehavior::TickServices(UBotComponent* Bot, float DeltaSeconds)
{
	for (UBotService* Service : Services)
	{
		if (Service)
		{
			Service->Tick(Bot, DeltaSeconds);
		}
	}
}

void UBotBehavior::StopServices(UBotComponent* Bot)
{
	for (UBotService* Service : Services)
	{
		if (Service)
		{
			Service->Stop(Bot);
		}
	}
}

bool UBotBehavior::CanStart_Implementation(UBotComponent* Bot)
{
	return true;
}

void UBotBehavior::StartBehavior_Implementation(UBotComponent* Bot)
{
}

EBotBehaviorStatus UBotBehavior::TickBehavior_Implementation(UBotComponent* Bot, float DeltaSeconds)
{
	return EBotBehaviorStatus::Succeeded;
}

void UBotBehavior::EndBehavior_Implementation(UBotComponent* Bot, EBotBehaviorStatus Status)
{
}

FString UBotBehavior::GetDisplayName_Implementation() const
{
	return GetClass()->GetName();
}
