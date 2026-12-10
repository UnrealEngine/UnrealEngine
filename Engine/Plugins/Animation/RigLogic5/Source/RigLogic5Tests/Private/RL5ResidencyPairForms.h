// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DNA3Asset.h"
#include "UObject/PerPlatformProperties.h"

#include "RL5ResidencyPairForms.generated.h"

// Property tags a DNA3 asset has no property for under their name and type: the residency pair as enum properties under
// the asset's names, the LOD limit under the names FinestLOD and CoarsestLOD.
USTRUCT()
struct FRL5UnreadAssetSettings
{
	GENERATED_BODY()

	UPROPERTY()
	FPerPlatformInt FinestLOD;

	UPROPERTY()
	FPerPlatformInt CoarsestLOD;

	UPROPERTY()
	EDNA3ResidencyPolicy ResidencyPolicy = EDNA3ResidencyPolicy::OnDemand;

	UPROPERTY()
	EDNA3EvictionPolicy EvictionPolicy = EDNA3EvictionPolicy::Never;
};
