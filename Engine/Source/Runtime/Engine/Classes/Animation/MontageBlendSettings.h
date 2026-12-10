// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AlphaBlend.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "MontageBlendSettings.generated.h"

class UBlendProfile;

UENUM()
enum class EMontageBlendMode : uint8
{
	//Uses standard weight based blend
	Standard,
	//Uses inertialization. Requires an inertialization node somewhere in the graph after any slot node used by this montage.
	Inertialization,
};

/**
* Montage blend settings. Can be used to overwrite default Montage settings on Play/Stop
*/
USTRUCT(BlueprintType)
struct FMontageBlendSettings
{
	GENERATED_BODY()

	ENGINE_API FMontageBlendSettings();
	ENGINE_API FMontageBlendSettings(float BlendTime);
	ENGINE_API FMontageBlendSettings(const FAlphaBlendArgs& BlendArgs);

	/** Blend Profile to use for this blend */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blend", meta = (DisplayAfter = "Blend"))
	TObjectPtr<UBlendProfile> BlendProfile;

	/** AlphaBlend options (time, curve, etc.) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blend", meta = (DisplayAfter = "BlendMode"))
	FAlphaBlendArgs Blend;

	/** Type of blend mode (Standard vs Inertial) */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Blend")
	EMontageBlendMode BlendMode;
};
