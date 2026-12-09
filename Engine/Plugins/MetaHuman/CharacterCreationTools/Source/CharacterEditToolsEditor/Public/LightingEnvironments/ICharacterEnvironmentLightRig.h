// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// CoreUObject
#include "UObject/Interface.h"

#include "ICharacterEnvironmentLightRig.generated.h"

UINTERFACE(Blueprintable, MinimalAPI)
class UCharacterEnvironmentLightRig : public UInterface
{
	GENERATED_BODY()
};

/** Implemented by environment actors that provide a light rig. */
class ICharacterEnvironmentLightRig
{
	GENERATED_BODY()

public:

	/** Sets the light-rig rotation. */
	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category = "CharacterEdit|Lighting")
	void SetRotation(float InRotation);
};
