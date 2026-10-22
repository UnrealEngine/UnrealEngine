// Copyright Epic Games, Inc. All Rights Reserved.

#include "CharacterEditToolProvider.h"

// CharacterEditTools
#include "Tools/CharacterEditToolRegistry.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterEditToolProvider)

void UCharacterEditToolProvider::ReleaseTools(UObject* InAsset, TNotNull<UCharacterEditToolRegistry*> InTools)
{
	InTools->ShutdownAll();
}
