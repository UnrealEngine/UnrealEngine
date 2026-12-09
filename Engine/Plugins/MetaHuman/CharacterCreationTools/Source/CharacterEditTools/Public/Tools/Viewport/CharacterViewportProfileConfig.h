// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/SceneCaptureComponent.h"
#include "Containers/Array.h"
#include "Engine/DataAsset.h"
#include "Engine/Scene.h"
#include "Internationalization/Text.h"
#include "Tools/Viewport/CharacterViewportDebugSettings.h"
#include "UObject/NameTypes.h"

#include "CharacterViewportProfileConfig.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

/** Named viewport rendering settings. */
USTRUCT(BlueprintType)
struct FCharacterEditViewportProfile
{
	GENERATED_BODY()

	/** Profile key saved on the character. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Viewport Profile")
	FName ProfileName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Viewport Profile")
	FText DisplayName;

	/** Overrides applied to the viewport's default show flags. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Viewport Profile")
	TArray<FEngineShowFlagsSetting> ShowFlagSettings;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Viewport Profile")
	FPostProcessSettings PostProcessSettings;

	/** Leave light transmission unchanged when disabled. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lighting", meta = (InlineEditConditionToggle))
	bool bOverrideTransmissionForAllLights = false;

	/** Controls preview lights, not show flags. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lighting", meta = (EditCondition = "bOverrideTransmissionForAllLights"))
	bool bTransmissionForAllLights = true;

	/** Use the viewport's default resolution when disabled. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Viewport Profile", meta = (InlineEditConditionToggle))
	bool bOverrideScreenPercentage = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Viewport Profile", meta = (EditCondition = "bOverrideScreenPercentage", ClampMin = "25", ClampMax = "200", UIMin = "25", UIMax = "200"))
	int32 ScreenPercentage = 100;
};

/** Default profiles and shared viewport options. */
UCLASS(BlueprintType, MinimalAPI)
class UCharacterViewportProfileConfig : public UDataAsset
{
	GENERATED_BODY()

public:
	/** Profiles in picker order. Keys must be nonempty and unique. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Viewport Profile", meta = (TitleProperty = "ProfileName"))
	TArray<FCharacterEditViewportProfile> Profiles;

	/** Must name a profile in Profiles. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Viewport Profile", meta = (GetOptions = "GetProfileNames"))
	FName DefaultProfileName;

	/**
	 * Default debug settings and labels, matched by name against the parts the host reports at runtime.
	 * Entries do not create menu targets; unmatched entries are ignored. Names must be unique and nonempty.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Viewport Debug", meta = (TitleProperty = "Name"))
	TArray<FCharacterViewportDebugPartDefinition> DebugParts;

	/** Shared streaming boost. Higher values request sharper textures. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Viewport", meta = (ClampMin = "1", ClampMax = "5"))
	int32 TextureStreamingBoost = 5;

	/** Find a profile by key, or return nullptr. */
	UE_API const FCharacterEditViewportProfile* FindProfileByName(FName InName) const;

private:
	UFUNCTION()
	TArray<FName> GetProfileNames() const;
};

#undef UE_API
