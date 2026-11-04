// Copyright Epic Games, Inc. All Rights Reserved.

#include "BotInstancedObject.h"
#include "BotComponent.h"
#include "Subsystems/WorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotInstancedObject)

UWorld* UBotInstancedObject::GetWorld() const
{
	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		return nullptr;
	}
	if (const UBotComponent* OwningBot = GetTypedOuter<UBotComponent>())
	{
		return OwningBot->GetWorld();
	}
	if (const UWorldSubsystem* OwningSubsystem = GetTypedOuter<UWorldSubsystem>())
	{
		return OwningSubsystem->GetWorld();
	}
	return nullptr;
}
