// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Materials/MaterialDefinitions.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionCollection.h"
#include "Materials/MaterialFunction.h"
#include "Misc/Optional.h"

#include "MaterialFunctionBuildData.generated.h"

#define UE_API ENGINE_API

class UMaterial;
class UMaterialExpression;
class UMaterialExpressionComment;
class UMaterialExpressionMaterialFunctionCall;
class UMaterialGraph;

#if WITH_EDITORONLY_DATA

/**
 * Editor-only graph, preview and editing data of UMaterialFunction. None of it is used in a cooked game.
 */
UPARTIAL(UMaterialFunction)
struct FMaterialFunctionBuildData
{
	GENERATED_BODY()

	FMaterialFunctionBuildData()
		: bPreviewShadingModelOverridden(false)
		, bAllExpressionsLoadedCorrectly(true)
	{
	}

	/** Returns the shading model the preview should use for every output, or unset to pick one from the previewed output type. */
	TOptional<EMaterialShadingModel> GetPreviewShadingModelOverride() const
	{
		return bPreviewShadingModelOverridden ? TOptional<EMaterialShadingModel>(PreviewShadingModel.GetValue()) : TOptional<EMaterialShadingModel>();
	}

	UE_API TConstArrayView<TObjectPtr<UMaterialExpressionComment>> GetEditorComments() const;
	UE_API const FMaterialExpressionCollection& GetExpressionCollection() const;
	UE_API FMaterialExpressionCollection& GetExpressionCollection();
	UE_API void AssignExpressionCollection(const FMaterialExpressionCollection& InCollection);

#if WITH_EDITOR
	UE_API void UpdateDependentFunctionCandidates();

	UE_API bool SetParameterValueEditorOnly(const FName& ParameterName, const FMaterialParameterMetadata& Meta);
#endif // WITH_EDITOR

	/** Used in the material editor, points to the function asset being edited, which this function is just a preview for. */
	UPROPERTY(transient)
	TObjectPtr<UMaterialFunction> ParentFunction;

	UPROPERTY(transient)
	TObjectPtr<UMaterial> PreviewMaterial;

	// The UMaterial which represents this function while the function itself is open in the material editor
	TObjectPtr<UMaterial> EditorMaterial;

	/** Determines the blend mode when previewing a material function. */
	UPROPERTY(EditAnywhere, Category = Preview, AssetRegistrySearchable)
	TEnumAsByte<enum EBlendMode> PreviewBlendMode = BLEND_Opaque;

	/** The domain to use when previewing a material function. */
	UPROPERTY(EditAnywhere, Category = Preview, AssetRegistrySearchable)
	TEnumAsByte<enum EMaterialDomain> PreviewMaterialDomain = MD_Surface;

	/** When true, PreviewShadingModel is used for every previewed output. */
	UPROPERTY(EditAnywhere, Category = Preview)
	uint8 bPreviewShadingModelOverridden : 1;

	/** The shading model to use when previewing a material function. Ignored for Substrate outputs. */
	UPROPERTY(EditAnywhere, Category = Preview, meta = (EditCondition = "bPreviewShadingModelOverridden", InvalidEnumValues = "MSM_FromMaterialExpression"))
	TEnumAsByte<enum EMaterialShadingModel> PreviewShadingModel = MSM_DefaultLit;

	/* Whether all expressions in the function loaded correctly. */
	uint8 bAllExpressionsLoadedCorrectly : 1;

	/** The function call expressions that may depend on this function. */
	UPROPERTY()
	TArray<TObjectPtr<UMaterialExpressionMaterialFunctionCall>> DependentFunctionExpressionCandidates;

	/** The graph of this function while it is open in the material editor. */
	UMaterialGraph* MaterialGraph = nullptr;

	/** Expressions saved before they moved to the editor-only data; PostLoad moves them there. */
	UPROPERTY()
	TArray<TObjectPtr<UMaterialExpression>> FunctionExpressions_DEPRECATED;

	/** Comments saved before they moved to the editor-only data; PostLoad moves them there. */
	UPROPERTY()
	TArray<TObjectPtr<UMaterialExpressionComment>> FunctionEditorComments_DEPRECATED;
};

#endif // WITH_EDITORONLY_DATA

#undef UE_API
