// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "CoreTypes.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "CharacterViewportDebugSettings.generated.h"

USTRUCT(BlueprintType, MinimalAPI)
struct FCharacterViewportDebugPartSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Debug")
	bool bShowBones = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Debug", meta = (ClampMin = "0.01", ClampMax = "5.0"))
	float BoneSize = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Debug")
	bool bUseMultiColoredBones = false;

	/** Used when multicolor drawing is disabled; retained while it is enabled. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Debug", meta = (HideAlphaChannel))
	FLinearColor BoneColor = FLinearColor::White;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Debug")
	bool bShowLocalAxes = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Debug", meta = (ClampMin = "0.0", ClampMax = "20.0"))
	float AxesLength = 2.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Debug", meta = (ClampMin = "0.0", ClampMax = "2.0"))
	float AxesThickness = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Debug")
	bool bShowNormals = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Debug")
	bool bShowTangents = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Debug")
	bool bShowBinormals = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Debug")
	bool bShowVertices = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Debug", meta = (ClampMin = "1.0", ClampMax = "10.0"))
	float VertexSize = 2.0f;
};

/** Host-defined debug target. Names identify targets independently of their menu labels or ordering. */
USTRUCT(BlueprintType, MinimalAPI)
struct FCharacterViewportDebugPartDefinition
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Debug")
	FName Name;

	/** An empty label uses Name. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Debug")
	FText DisplayName;

	/** Initial values and the destination of Reset Debug Settings. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Debug")
	FCharacterViewportDebugPartSettings DefaultSettings;
};

/** A debug target currently provided by the host. Defaults come from the config entry with the same Name, if any. */
USTRUCT(BlueprintType, MinimalAPI)
struct FCharacterViewportDebugPart
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Debug")
	FName Name;

	/** Used when the matching config entry has no display name. An empty label uses Name. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Debug")
	FText FallbackDisplayName;
};

USTRUCT(BlueprintType, MinimalAPI)
struct FCharacterViewportDebugSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "CharacterEdit|Viewport Debug")
	TMap<FName, FCharacterViewportDebugPartSettings> Parts;
};
