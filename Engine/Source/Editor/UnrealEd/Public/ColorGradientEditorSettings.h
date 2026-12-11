// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Curves/LinearColorRamp.h"
#include "UObject/Object.h"

#include "ColorGradientEditorSettings.generated.h"

USTRUCT()
struct FColorGradientUserPreset
{
	GENERATED_BODY()

	UPROPERTY()
	FString Name;

	UPROPERTY()
	FLinearColorRamp Ramp;
};

UCLASS(MinimalAPI, config = EditorSettings)
class UColorGradientEditorSettings : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(config)
	TArray<FColorGradientUserPreset> UserPresets;

	UPROPERTY(config)
	bool bIncrementSnapEnabled = false;

	UPROPERTY(config)
	float IncrementSnapValue = 0.1f;
};
