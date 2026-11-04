// Copyright Epic Games, Inc. All Rights Reserved.

#include "BotService.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotService)

void UBotService::Start(UBotComponent* Bot)
{
	SecondsSinceTick = 0.f;
	bTickedOnce = false;
	StartService(Bot);
}

void UBotService::Tick(UBotComponent* Bot, float DeltaSeconds)
{
	// The first tick runs right away, then once per interval
	SecondsSinceTick += DeltaSeconds;
	if (bTickedOnce && SecondsSinceTick < IntervalSeconds)
	{
		return;
	}
	TickService(Bot, SecondsSinceTick);
	SecondsSinceTick = 0.f;
	bTickedOnce = true;
}

void UBotService::Stop(UBotComponent* Bot)
{
	StopService(Bot);
}

void UBotService::StartService_Implementation(UBotComponent* Bot)
{
}

void UBotService::TickService_Implementation(UBotComponent* Bot, float DeltaSeconds)
{
}

void UBotService::StopService_Implementation(UBotComponent* Bot)
{
}
