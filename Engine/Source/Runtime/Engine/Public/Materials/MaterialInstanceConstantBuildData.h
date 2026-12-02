// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/Guid.h"

#include "MaterialInstanceConstantBuildData.generated.h"

#if WITH_EDITORONLY_DATA

/**
 * Editor-only parameter state tracking and description metadata for UMaterialInstanceConstant.
 */
UPARTIAL(UMaterialInstanceConstant)
struct FMaterialInstanceConstantBuildData
{
	GENERATED_BODY()

	/** Unique ID for this material instance's parameter set.
	 *  Updated on changes in the editor to allow those changes to be detected */
	UPROPERTY()
	FGuid ParameterStateId;

	UPROPERTY(EditAnywhere, Category = Material, AssetRegistrySearchable)
	FString Description;
};

#endif // WITH_EDITORONLY_DATA
