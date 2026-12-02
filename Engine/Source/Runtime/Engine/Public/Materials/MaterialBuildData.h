// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "MaterialExpressionIO.h"
#include "Materials/Material.h"
#include "Math/Color.h"
#include "Misc/Guid.h"

#include "MaterialBuildData.generated.h"

class UMaterialExpression;
class UMaterialExpressionComment;
class UMaterialGraph;

#if WITH_EDITORONLY_DATA

/**
 * Editor-only graph, UI layout, tracking, and deprecated legacy input data for UMaterial.
 */
UPARTIAL(UMaterial)
struct FMaterialBuildData
{
	GENERATED_BODY()

	FMaterialBuildData()
		: EditorX(0)
		, EditorY(0)
		, EditorPitch(0)
		, EditorYaw(0)
		, bCanMaskedBeAssumedOpaqueWasSet(false)
		, MaterialGraph(nullptr)
		, bSavedCachedExpressionData_DEPRECATED(false)
	{
		DiffuseColor_DEPRECATED.Constant = FColor(128, 128, 128);
		SpecularColor_DEPRECATED.Constant = FColor(128, 128, 128);
	}

	UPROPERTY(EditAnywhere, Category = Material, AssetRegistrySearchable)
	FString Description;

	/** These are the shading models present in this material. Note that all these shading models might not be used in all feature levels and quality levels. */
	UPROPERTY(VisibleAnywhere, Transient, Category=Material)
	FString UsedShadingModels;

	UPROPERTY()
	int32 EditorX;

	UPROPERTY()
	int32 EditorY;

	UPROPERTY()
	int32 EditorPitch;

	UPROPERTY()
	int32 EditorYaw;

	/** Whether bCanMaskedBeAssumedOpaque was set when this material was loaded. Drives details panel visibility of that flag only. */
	UPROPERTY(transient)
	uint8 bCanMaskedBeAssumedOpaqueWasSet : 1;

	/** EdGraph based representation of the Material */
	TObjectPtr<class UMaterialGraph> MaterialGraph;

	UPROPERTY()
	bool bSavedCachedExpressionData_DEPRECATED;

	UPROPERTY()
	TArray<FGuid> ReferencedTextureGuids;

	UPROPERTY()
	TArray<TObjectPtr<class UMaterialExpressionComment>> EditorComments_DEPRECATED;

	UPROPERTY()
	TArray<TObjectPtr<class UMaterialExpression>> Expressions_DEPRECATED;

	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "GetEditorOnlyData().ParameterGroupData"))
	TArray<FParameterGroupData> ParameterGroupData_DEPRECATED;

	UPROPERTY()
	FColorMaterialInput DiffuseColor_DEPRECATED;

	UPROPERTY()
	FColorMaterialInput SpecularColor_DEPRECATED;

	UPROPERTY()
	FColorMaterialInput BaseColor_DEPRECATED;

	UPROPERTY()
	FScalarMaterialInput Metallic_DEPRECATED;

	UPROPERTY()
	FScalarMaterialInput Specular_DEPRECATED;

	UPROPERTY()
	FScalarMaterialInput Roughness_DEPRECATED;

	UPROPERTY()
	FScalarMaterialInput Anisotropy_DEPRECATED;

	UPROPERTY()
	FVectorMaterialInput Normal_DEPRECATED;

	UPROPERTY()
	FVectorMaterialInput Tangent_DEPRECATED;

	UPROPERTY()
	FColorMaterialInput EmissiveColor_DEPRECATED;

	UPROPERTY()
	FScalarMaterialInput Opacity_DEPRECATED;

	UPROPERTY()
	FScalarMaterialInput OpacityMask_DEPRECATED;

	UPROPERTY()
	FVectorMaterialInput WorldPositionOffset_DEPRECATED;

	UPROPERTY()
	FColorMaterialInput SubsurfaceColor_DEPRECATED;

	UPROPERTY()
	FScalarMaterialInput ClearCoat_DEPRECATED;

	UPROPERTY()
	FScalarMaterialInput ClearCoatRoughness_DEPRECATED;

	UPROPERTY()
	FScalarMaterialInput AmbientOcclusion_DEPRECATED;

	UPROPERTY()
	FScalarMaterialInput Refraction_DEPRECATED;

	UPROPERTY()
	FVector2MaterialInput CustomizedUVs_DEPRECATED[8];

	UPROPERTY()
	FMaterialAttributesInput MaterialAttributes_DEPRECATED;

	UPROPERTY()
	FScalarMaterialInput PixelDepthOffset_DEPRECATED;

	UPROPERTY()
	FShadingModelMaterialInput ShadingModelFromMaterialExpression_DEPRECATED;

	UPROPERTY()
	FSubstrateMaterialInput FrontMaterial_DEPRECATED;
};

#endif // WITH_EDITORONLY_DATA
