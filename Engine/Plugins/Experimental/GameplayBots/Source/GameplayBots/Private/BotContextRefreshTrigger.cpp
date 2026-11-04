// Copyright Epic Games, Inc. All Rights Reserved.

#include "BotContextRefreshTrigger.h"
#include "BotsSubsystem.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotContextRefreshTrigger)

void UBotContextRefreshTrigger::StartListening_Implementation()
{
}

void UBotContextRefreshTrigger::StopListening_Implementation()
{
}

void UBotContextRefreshTrigger::RequestContextRefresh()
{
	if (UBotsSubsystem* Bots = UBotsSubsystem::Get(this))
	{
		Bots->RefreshAllContexts();
	}
}

void UBotContextRefreshTrigger_LevelsChanged::StartListening_Implementation()
{
	LevelAddedHandle = FWorldDelegates::LevelAddedToWorld.AddUObject(this, &UBotContextRefreshTrigger_LevelsChanged::HandleLevelsChanged);
	LevelRemovedHandle = FWorldDelegates::LevelRemovedFromWorld.AddUObject(this, &UBotContextRefreshTrigger_LevelsChanged::HandleLevelsChanged);
}

void UBotContextRefreshTrigger_LevelsChanged::StopListening_Implementation()
{
	FWorldDelegates::LevelAddedToWorld.Remove(LevelAddedHandle);
	FWorldDelegates::LevelRemovedFromWorld.Remove(LevelRemovedHandle);
}

void UBotContextRefreshTrigger_LevelsChanged::HandleLevelsChanged(ULevel* Level, UWorld* World)
{
	if (World == GetWorld())
	{
		RequestContextRefresh();
	}
}
