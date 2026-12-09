// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Containers/UnrealString.h"
#include "Math/Color.h"

// CoreUObject
#include "UObject/NameTypes.h"

#include "CharacterLightingEnvironmentState.generated.h"

#define UE_API CHARACTEREDITSTATE_API

/** Persistent lighting-environment selection, light rotation and background; stored on the asset. */
USTRUCT()
struct FCharacterLightingEnvironmentState
{
	GENERATED_BODY()

	/** Active environment (set scenario or custom preset); NAME_None when none. */
	UPROPERTY(VisibleAnywhere, Category = "Lighting Environment")
	FName ActiveEnvironmentName;

	/** Light-rig rotation. */
	UPROPERTY(VisibleAnywhere, Category = "Lighting Environment")
	float LightRotation = 0.0f;

	/** Background colour. */
	UPROPERTY(VisibleAnywhere, Category = "Lighting Environment")
	FLinearColor BackgroundColor = FLinearColor::Gray;

	/** True if an environment is selected. */
	UE_API bool IsValid() const;

	/** One-line description for logging. */
	UE_API FString ToString() const;
};

#undef UE_API
