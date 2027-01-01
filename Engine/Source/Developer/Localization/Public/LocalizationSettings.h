// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreMinimal.h"
#include "LocalizationTargetTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include "LocalizationSettings.generated.h"

#define UE_API LOCALIZATION_API

class FString;
class ULocalizationTargetSet;
struct FPropertyChangedEvent;

// Class for loading/saving configuration settings and the details view objects needed for localization dashboard functionality.
UCLASS(MinimalAPI, Config=Editor, defaultconfig)
class ULocalizationSettings : public UObject
{
	GENERATED_BODY()

public:
	UE_API ULocalizationSettings(const FObjectInitializer& ObjectInitializer);

private:
	UPROPERTY()
	TObjectPtr<ULocalizationTargetSet> EngineTargetSet;

	UPROPERTY(config)
	TArray<FLocalizationTargetSettings> EngineTargetsSettings;

	UPROPERTY()
	TObjectPtr<ULocalizationTargetSet> GameTargetSet;

	UPROPERTY(config)
	TArray<FLocalizationTargetSettings> GameTargetsSettings;

public:
#if WITH_EDITOR
	UE_API virtual void PostInitProperties() override;
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

	static UE_API ULocalizationTargetSet* GetEngineTargetSet();
	static UE_API ULocalizationTargetSet* GetGameTargetSet();
};

#undef UE_API
