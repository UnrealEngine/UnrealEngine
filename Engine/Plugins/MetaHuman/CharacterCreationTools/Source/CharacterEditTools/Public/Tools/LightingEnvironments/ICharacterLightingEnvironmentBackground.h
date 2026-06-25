// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// CoreUObject
#include "UObject/Interface.h"

#include "ICharacterLightingEnvironmentBackground.generated.h"

UINTERFACE(Blueprintable)
class CHARACTEREDITTOOLS_API UCharacterLightingEnvironmentBackground : public UInterface
{
	GENERATED_BODY()
};

/** Implemented by environment actors that provide a background. */
class CHARACTEREDITTOOLS_API ICharacterLightingEnvironmentBackground
{
	GENERATED_BODY()

public:

	/** Sets the background colour. */
	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category = "CharacterEdit|Background")
	void SetBackgroundColor(const FLinearColor& BackgroundColor);
};
