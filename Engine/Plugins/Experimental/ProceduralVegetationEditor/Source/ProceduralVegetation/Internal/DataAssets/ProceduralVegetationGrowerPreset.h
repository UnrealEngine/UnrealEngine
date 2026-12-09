// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataTypes/PVGrowerParams.h"
#include "Engine/DataAsset.h"
#include "ProceduralVegetationGrowerPreset.generated.h"

UCLASS(BlueprintType)
class PROCEDURALVEGETATION_API UProceduralVegetationGrowerPreset : public UDataAsset
{
	GENERATED_BODY()
public:
	virtual void PostLoad() override;

	UPROPERTY(EditAnywhere, Category = Settings, meta=( ShowOnlyInnerProperties))
	FPVGrowerParams GrowthParams;
};
