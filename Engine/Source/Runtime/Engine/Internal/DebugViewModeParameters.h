// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DebugViewModeHelpers.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "DebugViewModeParameters.generated.h"

/** Parameters of DVSM_MeshUVDensityAccuracy. */
USTRUCT(MinimalAPI)
struct FMeshUVDensityAccuracyParameters
{
	GENERATED_BODY()

	/** The UV channel to analyze, or INDEX_NONE for all of them. */
	UPROPERTY()
	int32 TexCoordIndex = INDEX_NONE;
};

/** Parameters of DVSM_MaterialTextureScaleAccuracy. */
USTRUCT(MinimalAPI)
struct FMaterialTextureScaleAccuracyParameters
{
	GENERATED_BODY()

	/** The material texture index to analyze, or INDEX_NONE for all of them. */
	UPROPERTY()
	int32 TextureIndex = INDEX_NONE;
};

/** Parameters of DVSM_RequiredTextureResolution. */
USTRUCT(MinimalAPI)
struct FRequiredTextureResolutionParameters
{
	GENERATED_BODY()

	/** The material texture index to analyze, when TextureName is none. INDEX_NONE analyzes none of them. */
	UPROPERTY()
	int32 TextureIndex = INDEX_NONE;

	/** The name of the texture to analyze, or none to use TextureIndex. */
	UPROPERTY()
	FName TextureName;
};

/** The parameters type of a debug view mode, see FSceneViewFamily::GetViewModeParameters, or null if the mode takes none. */
inline const UScriptStruct* GetDebugViewModeParametersType(EDebugViewShaderMode Mode)
{
	switch (Mode)
	{
	case DVSM_MeshUVDensityAccuracy:
		return FMeshUVDensityAccuracyParameters::StaticStruct();
	case DVSM_MaterialTextureScaleAccuracy:
		return FMaterialTextureScaleAccuracyParameters::StaticStruct();
	case DVSM_RequiredTextureResolution:
		return FRequiredTextureResolutionParameters::StaticStruct();
	default:
		return nullptr;
	}
}
