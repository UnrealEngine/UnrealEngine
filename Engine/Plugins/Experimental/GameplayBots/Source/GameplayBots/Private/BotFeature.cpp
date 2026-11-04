// Copyright Epic Games, Inc. All Rights Reserved.

#include "BotFeature.h"
#include "BotComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotFeature)

UBotComponent* UBotFeature::GetBot() const
{
	return GetTypedOuter<UBotComponent>();
}

void UBotFeature::InitializeFeature_Implementation(UBotComponent* Bot)
{
}

void UBotFeature::TickFeature_Implementation(UBotComponent* Bot, float DeltaSeconds)
{
}

void UBotFeature::ReleaseFeature_Implementation(UBotComponent* Bot)
{
}

void UBotFeature::ShutdownFeature_Implementation(UBotComponent* Bot)
{
}
