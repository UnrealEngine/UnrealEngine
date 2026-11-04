// Copyright Epic Games, Inc. All Rights Reserved.

#include "BotContextMatcher.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotContextMatcher)

bool UBotContextMatcher::FindActiveContext_Implementation(UBotComponent* Bot, TSubclassOf<UObject> ContextClass, UObject*& OutContext) const
{
	OutContext = nullptr;
	return false;
}
