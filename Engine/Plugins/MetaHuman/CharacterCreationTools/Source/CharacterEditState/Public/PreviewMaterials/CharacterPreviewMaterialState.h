// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"

#include "CharacterPreviewMaterialState.generated.h"

#define UE_API CHARACTEREDITSTATE_API

/** Persistent appearance selection (an appearance in the material-edit config set); stored on the asset. */
USTRUCT(BlueprintType)
struct FCharacterPreviewMaterialState
{
	GENERATED_BODY()

	/** Active appearance: a key into the material-edit config set's Appearances; NAME_None when none. */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category = "Preview Material")
	FName ActiveAppearanceName;

	/** True if an appearance is selected. */
	UE_API bool IsValid() const;

	/** One-line description for logging. */
	UE_API FString ToString() const;
};

#undef UE_API
