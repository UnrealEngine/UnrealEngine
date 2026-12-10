// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/AssetUserData.h"
#include "UObject/ObjectMacros.h"

#include "RL5PreviewUserData.generated.h"

class UAnimSequenceBase;

// The inputs of URL5AnimInstance: added to a skeletal mesh's Asset User Data beside its DNA3 data, it drives the rig of
// every component running URL5AnimInstance on that mesh.
UCLASS(MinimalAPI, BlueprintType, meta = (DisplayName = "RigLogic 5 Preview"))
class URL5PreviewUserData : public UAssetUserData
{
	GENERATED_BODY()

public:
	// Played in a loop for its curves alone: the rig reads its raw controls from them.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RigLogic 5")
	TObjectPtr<UAnimSequenceBase> Animation;

	// Curve values set over the animation's: "<object>_<attribute>" names the raw control
	// "<object>.<attribute>".
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "RigLogic 5")
	TMap<FName, float> Controls;
};
