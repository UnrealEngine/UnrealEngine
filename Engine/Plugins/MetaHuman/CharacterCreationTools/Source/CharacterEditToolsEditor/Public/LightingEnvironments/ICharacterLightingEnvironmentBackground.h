// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Math/Color.h"

// CoreUObject
#include "UObject/Interface.h"

#include "ICharacterLightingEnvironmentBackground.generated.h"

UINTERFACE(Blueprintable, MinimalAPI)
class UCharacterLightingEnvironmentBackground : public UInterface
{
	GENERATED_BODY()
};

/** Implemented by environment actors that provide a background. */
class ICharacterLightingEnvironmentBackground
{
	GENERATED_BODY()

public:

	/** Sets the background colour. */
	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category = "CharacterEdit|Background")
	void SetBackgroundColor(const FLinearColor& BackgroundColor);
};
