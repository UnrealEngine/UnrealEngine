// Copyright Epic Games, Inc. All Rights Reserved.

#include "BotNavigationUpdateTrigger.h"
#include "BotNavigationSubsystem.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotNavigationUpdateTrigger)

void UBotNavigationUpdateTrigger::StartListening_Implementation()
{
}

void UBotNavigationUpdateTrigger::StopListening_Implementation()
{
}

void UBotNavigationUpdateTrigger::RequestNavigationUpdate()
{
	if (UBotNavigationSubsystem* Navigation = UBotNavigationSubsystem::Get(this))
	{
		Navigation->RequestUpdateWindow(this);
	}
}

bool UBotNavigationUpdateTrigger::HasPendingNavigationChanges() const
{
	const UBotNavigationSubsystem* Navigation = UBotNavigationSubsystem::Get(this);
	return Navigation && Navigation->GetNumPendingChanges() > 0;
}

void UBotNavigationUpdateTrigger_LevelsChanged::StartListening_Implementation()
{
	LevelAddedHandle = FWorldDelegates::LevelAddedToWorld.AddUObject(this, &UBotNavigationUpdateTrigger_LevelsChanged::HandleLevelsChanged);
	LevelRemovedHandle = FWorldDelegates::LevelRemovedFromWorld.AddUObject(this, &UBotNavigationUpdateTrigger_LevelsChanged::HandleLevelsChanged);
}

void UBotNavigationUpdateTrigger_LevelsChanged::StopListening_Implementation()
{
	FWorldDelegates::LevelAddedToWorld.Remove(LevelAddedHandle);
	FWorldDelegates::LevelRemovedFromWorld.Remove(LevelRemovedHandle);
}

void UBotNavigationUpdateTrigger_LevelsChanged::HandleLevelsChanged(ULevel* Level, UWorld* World)
{
	if (World == GetWorld())
	{
		RequestNavigationUpdate();
	}
}

void UBotNavigationUpdateTrigger_Interval::StartListening_Implementation()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().SetTimer(IntervalTimer, FTimerDelegate::CreateUObject(this, &UBotNavigationUpdateTrigger_Interval::HandleInterval), IntervalSeconds, true);
	}
}

void UBotNavigationUpdateTrigger_Interval::StopListening_Implementation()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(IntervalTimer);
	}
}

void UBotNavigationUpdateTrigger_Interval::HandleInterval()
{
	if (HasPendingNavigationChanges())
	{
		RequestNavigationUpdate();
	}
}
