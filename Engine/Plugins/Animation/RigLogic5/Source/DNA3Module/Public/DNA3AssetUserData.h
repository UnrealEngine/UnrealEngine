// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/AssetUserData.h"
#include "UObject/ObjectMacros.h"

#include "DNA3AssetUserData.generated.h"

class UDNA3Asset;

// Attaches a DNA3 asset to a skeletal mesh, beside the legacy DNA user data a mesh may also carry.
UCLASS(MinimalAPI, BlueprintType, meta = (DisplayName = "DNA3 Data"))
class UDNA3AssetUserData : public UAssetUserData
{
	GENERATED_BODY()

public:
	// The DNA3 asset a RigLogic5 node evaluates for the mesh.
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Asset", meta = (DisplayName = "DNA3"))
	TObjectPtr<UDNA3Asset> DNA3Asset;
};
