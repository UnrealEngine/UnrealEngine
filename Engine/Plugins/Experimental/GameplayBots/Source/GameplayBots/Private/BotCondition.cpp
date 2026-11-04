// Copyright Epic Games, Inc. All Rights Reserved.

#include "BotCondition.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotCondition)

bool UBotCondition::Passes(UBotComponent* Bot) const
{
	return IsMet(Bot) != bInvert;
}

bool UBotCondition::IsMet_Implementation(UBotComponent* Bot) const
{
	return true;
}
