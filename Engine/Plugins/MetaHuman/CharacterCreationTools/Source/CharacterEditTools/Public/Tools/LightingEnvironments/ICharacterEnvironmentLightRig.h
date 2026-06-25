// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// CoreUObject
#include "UObject/Interface.h"

#include "ICharacterEnvironmentLightRig.generated.h"

UINTERFACE(Blueprintable)
class CHARACTEREDITTOOLS_API UCharacterEnvironmentLightRig : public UInterface
{
	GENERATED_BODY()
};

/** Implemented by environment actors that provide a light rig. */
class CHARACTEREDITTOOLS_API ICharacterEnvironmentLightRig
{
	GENERATED_BODY()

public:

	/** Sets the light-rig rotation. */
	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category = "CharacterEdit|Lighting")
	void SetRotation(float InRotation);
};
