// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// CoreUObject
#include "UObject/SoftObjectPtr.h"

// Engine
#include "Engine/DataAsset.h"

#include "CharacterLightingEnvironmentConfig.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

class UTexture2D;
class UWorld;

/** A single named lighting scenario - a streamable preview level. */
USTRUCT(BlueprintType)
struct FCharacterLightingScenario
{
	GENERATED_BODY()

	/** Stable key used to select this scenario (e.g. as the set's DefaultScenario). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lighting")
	FName Name;

	/** Display name shown in the environment picker. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lighting")
	FText DisplayName;

	/** Level streamed into the preview world for this scenario. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lighting")
	TSoftObjectPtr<UWorld> Level;

	/** Optional thumbnail shown for this scenario in the environment picker. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lighting")
	TSoftObjectPtr<UTexture2D> Thumbnail;
};

/** A post-process base level plus named scenarios, authored as content for the lighting-environment preview. */
UCLASS(BlueprintType, MinimalAPI)
class UCharacterLightingEnvironmentConfig : public UDataAsset
{
	GENERATED_BODY()

public:
	/** Always-resident base level providing the post-process volume. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lighting")
	TSoftObjectPtr<UWorld> PostProcessBaseLevel;

	/** The selectable lighting scenarios (ordered; the order is preserved for pickers). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lighting", meta = (TitleProperty = "Name"))
	TArray<FCharacterLightingScenario> Scenarios;

	/** Key of the scenario shown by default (must match a scenario's Name). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lighting", meta = (GetOptions = "GetScenarioNames"))
	FName DefaultScenario;

	/** Returns the scenario whose Name matches InName, or nullptr if none. */
	UE_API const FCharacterLightingScenario* FindScenarioByName(FName InName) const;

private:
	/** Editor combo-box source for DefaultScenario (scenario Names, in order). */
	UFUNCTION()
	TArray<FName> GetScenarioNames() const;
};

#undef UE_API
