// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"

#include "CharacterEditViewportProfileState.generated.h"

#define UE_API CHARACTEREDITSTATE_API

/** Viewport profile selection saved on the character. */
USTRUCT(BlueprintType)
struct FCharacterEditViewportProfileState
{
	GENERATED_BODY()

	/** Selected profile key, or NAME_None. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Viewport Profile")
	FName ActiveProfileName;

	/** Checks selection only, not config membership. */
	UE_API bool IsValid() const;

	UE_API FString ToString() const;
};

#undef UE_API
