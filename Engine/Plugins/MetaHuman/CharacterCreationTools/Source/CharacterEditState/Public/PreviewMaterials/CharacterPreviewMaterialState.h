// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Containers/UnrealString.h"

// CoreUObject
#include "UObject/NameTypes.h"

#include "CharacterPreviewMaterialState.generated.h"

#define UE_API CHARACTEREDITSTATE_API

/** Persistent appearance selection (a config in the preview-material config set); stored on the asset. */
USTRUCT()
struct FCharacterPreviewMaterialState
{
	GENERATED_BODY()

	/** Active appearance: a key into the preview-material config set; NAME_None when none. */
	UPROPERTY(VisibleAnywhere, Category = "Preview Material")
	FName ActiveAppearanceName;

	/** True if an appearance is selected. */
	UE_API bool IsValid() const;

	/** One-line description for logging. */
	UE_API FString ToString() const;
};

#undef UE_API
