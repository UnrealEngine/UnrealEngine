// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Materials/Material.h"
#include "Math/Color.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Templates/Casts.h"
#include "Templates/Function.h"
#include "Templates/RefCounting.h"

#if WITH_EDITORONLY_DATA
#include "MaterialExpressionIO.h"
#include "Materials/MaterialEditorOnlyData.h"
#endif

#include "MaterialBuildData.generated.h"

enum class EMaterialStaticSwitchBranchOverride : uint8;
enum class EMaterialTranslateValidationFlags : uint32;
enum EMaterialShadingModel : int;
enum EShaderPlatform : uint16;
class FMaterialCompiler;
class FMaterialShaderMap;
class FMaterialShaderMapId;
class FShaderPipelineType;
class FShaderType;
class FVertexFactoryType;
class ITargetPlatform;
class UFont;
class UMaterialExpression;
class UMaterialExpressionComment;
class UMaterialExpressionCustomOutput;
class UMaterialExpressionFunctionOutput;
class UMaterialExpressionStaticBoolParameter;
class UMaterialFunctionInterface;
class UMaterialGraph;
class UMaterialInterface;
class URuntimeVirtualTexture;
class USparseVolumeTexture;
class UTexture;
class UTextureCollection;
class UToonProfile;
struct FMaterialExpressionCollection;
struct FMaterialInputDescription;
struct FMaterialParameterMetadata;
struct FODSCRequestPayload;
struct FStaticParameterSet;

namespace UE::MaterialBuild
{
	/** Go through every material, flush the specified types and re-initialize the material's shader maps. */
	ENGINE_API void UpdateMaterialShaders(TArray<const FShaderType*>& ShaderTypesToFlush, TArray<const FShaderPipelineType*>& ShaderPipelineTypesToFlush, TArray<const FVertexFactoryType*>& VFTypesToFlush, EShaderPlatform ShaderPlatform);

#if WITH_EDITOR
	/** Builds a map from UMaterialInterface name to the shader maps that are needed for rendering on the given platform. */
	ENGINE_API void CompileMaterialsForRemoteRecompile(
		const TArray<UMaterialInterface*>& MaterialsToCompile,
		EShaderPlatform ShaderPlatform,
		ITargetPlatform* TargetPlatform,
		TMap<FString, TArray<TRefCountPtr<FMaterialShaderMap>>>& OutShaderMaps);

	ENGINE_API void CompileODSCMaterialsForRemoteRecompile(
		TArray<FODSCRequestPayload> ShadersToRecompile,
		TMap<FString, TArray<TRefCountPtr<FMaterialShaderMap>>>& OutShaderMaps,
		TFunction<UMaterialInterface*(const FString&)> ODSCCustomLoadMaterial = {});

	/**
	 * Puts back the static switches RemoveForcedDynamicStaticSwitches removed from a shader map id. Call it on an id
	 * copied from a MIR translation before translating with the legacy translator, which reads every switch as static.
	 */
	ENGINE_API void RestoreForcedDynamicStaticSwitches(FMaterialShaderMapId& InOutId, const FStaticParameterSet& UnfilteredParameters);

	/**
	 * Connects the specified output of the expression to the passed material for previewing.
	 * @param ShadingModelOverride When set, it is used for every output type except Substrate material, whose BSDF defines the shading model.
	 *  When unset, scalar/vector outputs preview Unlit and Material Attributes outputs preview Default Lit.
	 */
	ENGINE_API void ConnectExpressionToPreviewMaterial(UMaterialExpression* Expression, UMaterial* InMaterial, int32 OutputIndex, TOptional<EMaterialShadingModel> ShadingModelOverride = {});

	/**
	 * Return whether the provided expression node is a parameter.
	 *
	 * @param	Expression	The expression node to inspect.
	 */
	ENGINE_API bool IsParameter(const UMaterialExpression* Expression);

	/**
	 * Return whether the provided expression node is a dynamic parameter.
	 *
	 * @param	Expression	The expression node to inspect.
	 */
	ENGINE_API bool IsDynamicParameter(const UMaterialExpression* Expression);
#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
	struct FLayersInterfaces
	{
		TConstArrayView<UMaterialFunctionInterface*> Layers;
		TConstArrayView<UMaterialFunctionInterface*> Blends;
	};

	ENGINE_API UMaterialFunctionInterface* GetExpressionFunctionPointer(const UMaterialExpression* Expression);
	ENGINE_API TOptional<FLayersInterfaces> GetExpressionLayers(const UMaterialExpression* Expression);

	/**
	 * Flip the X coordinates of a material's expressions and space them out more
	 *
	 * @param Expressions   Array of material expressions
	 * @param Comments      Array of material expression comments
	 * @param bScaleCoords  Whether to scale the coordinates to space out nodes
	 * @param Material      The Material to flip its home coords (optional)
	 */
	ENGINE_API void FlipExpressionPositions(TConstArrayView<TObjectPtr<UMaterialExpression>> Expressions, TConstArrayView<TObjectPtr<UMaterialExpressionComment>> Comments, bool bScaleCoords, UMaterial* Material = nullptr);

	/**
	 * Shifts the positions of comments so that they are aligned correctly with other expressions
	 *
	 * @param Comments  Array of comments to fix
	 */
	ENGINE_API void FixCommentPositions(TConstArrayView<TObjectPtr<UMaterialExpressionComment>> Comments);

	/** Fixup feature level nodes that haven't set the SM6 pin. Returns true if a fixup was needed. */
	ENGINE_API bool FixFeatureLevelNodesForSM6(TArray<UMaterialExpression*> const& InExpressions);
#endif // WITH_EDITORONLY_DATA
}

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

	/** Return true if the material supports shading model override. */
	ENGINE_API bool SupportsShadingModelOverride() const;

	/** Builds a map with Guids as keys and Expressions as values. */
	ENGINE_API void BuildExpressionParametersGuidsMap(TMap<FGuid, TObjectPtr<UMaterialExpression>>& OutExpressionMap);

	/** Try to get an existing sorting group with the given name. Nullptr if none is found. */
	ENGINE_API const FParameterGroupData* GetSortingGroup(const FString& InGroupName);

	/** Checks whether a Material is arranged in the old style, with inputs flowing from right to left. */
	bool HasFlippedCoordinates();

	ENGINE_API TConstArrayView<TObjectPtr<UMaterialExpression>> GetExpressions() const;

	/** Includes subgraphs expressions. */
	ENGINE_API TArray<TObjectPtr<UMaterialExpression>> GetAllExpressions() const;

	/**
	 * Attempt to find a expression by its GUID.
	 */
	template<typename ExpressionType>
	ExpressionType* FindExpressionByGUID(const FGuid& InGUID)
	{
		if (InGUID.IsValid())
		{
			return Cast<ExpressionType>(FindExpressionByGUIDInternal(InGUID, ExpressionType::StaticClass()));
		}
		return nullptr;
	}

	/* Get all expressions of the requested type */
	template<typename ExpressionType>
	void GetAllExpressionsOfType(TArray<const ExpressionType*>& OutExpressions) const
	{
		for (UMaterialExpression* Expression : GetExpressions())
		{
			ExpressionType* ExpressionPtr = Cast<ExpressionType>(Expression);
			if (ExpressionPtr)
			{
				OutExpressions.Add(ExpressionPtr);
			}
		}
	}

	/** Visits all expressions in this material and recursively in any referenced material functions/layers. Stops early if Predicate returns false. */
	ENGINE_API bool ForEachExpressionInMaterialAndFunctions(TFunctionRef<bool(UMaterialExpression*)> Predicate) const;

	/** Get all expressions of the requested type, recursing through any function expressions in the material */
	template<typename ExpressionType>
	void GetAllExpressionsInMaterialAndFunctionsOfType(TArray<ExpressionType*>& OutExpressions) const
	{
		ForEachExpressionInMaterialAndFunctions([&OutExpressions](UMaterialExpression* Expression)
		{
			if (ExpressionType* ExpressionOfType = Cast<ExpressionType>(Expression))
			{
				OutExpressions.Add(ExpressionOfType);
			}
			return true;
		});
	}

	/** Checks if the material contains an expression of the requested type, recursing through any function expressions in the material */
	template<typename ExpressionType>
	bool HasAnyExpressionsInMaterialAndFunctionsOfType() const
	{
		bool bFound = false;
		ForEachExpressionInMaterialAndFunctions([&bFound](UMaterialExpression* Expression)
		{
			if (Cast<ExpressionType>(Expression) != nullptr)
			{
				bFound = true;
				return false;
			}
			return true;
		});
		return bFound;
	}

	/* Returns any UMaterialExpressionFunctionOutput expressions */
	ENGINE_API void GetAllFunctionOutputExpressions(TArray<class UMaterialExpressionFunctionOutput*>& OutFunctionOutputs) const;
	/* Returns any UMaterialExpressionCustomOutput expressions */
	ENGINE_API void GetAllCustomOutputExpressions(TArray<class UMaterialExpressionCustomOutput*>& OutCustomOutputs) const;
	ENGINE_API void GetAllExpressionsForCustomInterpolators(TArray<class UMaterialExpression*>& OutExpressions) const;

#if WITH_EDITOR
	ENGINE_API TConstArrayView<TObjectPtr<UMaterialExpressionComment>> GetEditorComments() const;
	ENGINE_API const FMaterialExpressionCollection& GetExpressionCollection() const;
	ENGINE_API FMaterialExpressionCollection& GetExpressionCollection();
	ENGINE_API void AssignExpressionCollection(const FMaterialExpressionCollection& InCollection);

	/**
	 * Checks that no pre-compilation errors have been detected and if so it reports them using specified compiler.
	 * @return whether no errors occurred.
	 */
	ENGINE_API bool CheckInValidStateForCompilation(class FMaterialCompiler* Compiler) const;

	/** Collect all material expressions fomr this material and all its functions and figure out which possible shading models exist in this material */
	ENGINE_API void RebuildShadingModelField();

	/**
	*	Get the expression input for the given property
	*
	*	@param	InProperty				The material property chain to inspect, such as MP_BaseColor.
	*
	*	@return	FExpressionInput*		A pointer to the expression input of the property specified, 
	*									or NULL if an invalid property was requested (some properties have been removed from UI, those return NULL).
	*/
	ENGINE_API FExpressionInput* GetExpressionInputForProperty(EMaterialProperty InProperty);

	ENGINE_API bool GetExpressionInputDescription(EMaterialProperty InProperty, FMaterialInputDescription& OutDescription);

	/**
	 *	Get all referenced expressions (returns the chains for all properties).
	 *
	 *	@param	OutExpressions						The array to fill in all of the expressions.
	 *	@param	InStaticParameterSet				Optional static parameter set - if supplied only walk the StaticSwitch branches according to it.
	 *	@Param	InFeatureLevel						Optional feature level - if supplied, only walk FeatureLevelSwitch branches according to it.
	 *	@Param	InQuality							Optional quality switch - if supplied, only walk QualitySwitch branches according to it.
	 *	@Param	InShadingPath						Optional shading path switch - if supplied, only walk ShadingPathSwitch branches according to it.
	 *  @Param	bInRecurseIntoMaterialFunctions		Optional enable recursion into Material Functions - if true, will also return expressions from inside of MaterialFunctions.
	 *  @Param	InMobileCustomOutputExpressionTypesToQuery	Optional a list of material expression custom output types to include in the query on mobile devices.  On non-mobile devices, all custom output types are queried.
	 *
	 *	@return	bool					true if successful, false if not.
	 */
	ENGINE_API bool GetAllReferencedExpressions(TArray<UMaterialExpression*>& OutExpressions, struct FStaticParameterSet* InStaticParameterSet,
		ERHIFeatureLevel::Type InFeatureLevel = ERHIFeatureLevel::Num, EMaterialQualityLevel::Type InQuality = EMaterialQualityLevel::Num, ERHIShadingPath::Type InShadingPath = ERHIShadingPath::Num, const bool bInRecurseIntoMaterialFunctions = false, TSet<UClass*>* InMobileCustomOutputExpressionTypesToQuery = nullptr);

	/**
	 *	Get the expression chain for the given property (ie fill in the given array with all expressions in the chain).
	 *
	 *	@param	InProperty							The material property chain to inspect, such as MP_BaseColor.
	 *	@param	OutExpressions						The array to fill in all of the expressions.
	 *	@param	InStaticParameterSet				Optional static parameter set - if supplied only walk the StaticSwitch branches according to it.
	 *	@Param	InFeatureLevel						Optional feature level - if supplied, only walk FeatureLevelSwitch branches according to it.
	 *	@Param	InQuality							Optional quality switch - if supplied, only walk QualitySwitch branches according to it.
	 *	@Param	InShadingPath						Optional shading path switch - if supplied, only walk ShadingPathSwitch branches according to it.
	 *  @Param	bInRecurseIntoMaterialFunctions		Optional enable recursion into Material Functions - if true, will also return expressions from inside of MaterialFunctions.
	 *
	 *	@return	bool					true if successful, false if not.
	 */
	ENGINE_API bool GetExpressionsInPropertyChain(EMaterialProperty InProperty,
		TArray<UMaterialExpression*>& OutExpressions, struct FStaticParameterSet* InStaticParameterSet,
		ERHIFeatureLevel::Type InFeatureLevel = ERHIFeatureLevel::Num, EMaterialQualityLevel::Type InQuality = EMaterialQualityLevel::Num, ERHIShadingPath::Type InShadingPath = ERHIShadingPath::Num, const bool bInRecurseIntoMaterialFunctions = false);

	/**
	 *	Recursively retrieve the expressions contained in the chain of the given expression.
	 *
	 *	@param	InExpression						The expression to start at.
	 *	@param	InOutProcessedInputs				A set of processed expression inputs. (To avoid circular loops causing infinite recursion)
	 *	@param	OutExpressions						The set to fill in all of the expressions.
	 *	@param	InStaticParameterSet				Optional static parameter set - if supplied only walk the StaticSwitch branches according to it.
	 *	@Param	InFeatureLevel						Optional feature level - if supplied, only walk FeatureLevelSwitch branches according to it.
	 *	@Param	InQuality							Optional quality switch - if supplied, only walk QualitySwitch branches according to it.
	 *	@Param	InShadingPath						Optional shading path switch - if supplied, only walk ShadingPathSwitch branches according to it.
	 *	@Param	InShaderFrequency					Optional shader frequency - if supplied, only walk ShaderFrequencySwitch branches according to it.
	 *  @Param	bInRecurseIntoMaterialFunctions		Optional enable recursion into Material Functions - if true, will also return expressions from inside of MaterialFunctions.
	 *
	 *	@return	bool					true if successful, false if not.
	 */
	ENGINE_API bool RecursiveGetExpressionChain(UMaterialExpression* InExpression, TSet<FExpressionInput*>& InOutProcessedInputs,
		TSet<UMaterialExpression*>& OutExpressions, struct FStaticParameterSet* InStaticParameterSet,
		ERHIFeatureLevel::Type InFeatureLevel = ERHIFeatureLevel::Num,
		EMaterialQualityLevel::Type InQuality = EMaterialQualityLevel::Num,
		ERHIShadingPath::Type InShadingPath = ERHIShadingPath::Num,
		EShaderFrequency InShaderFrequency = SF_NumFrequencies,
		EMaterialProperty InProperty = MP_MAX,
		const bool bInRecurseIntoMaterialFunctions = false);

	/** Get collection of shader tags from this material's expressions. */
	ENGINE_API void GetShaderTags(TArray<FName>& OutShaderTags) const;

	/** Get user flags on the material that influence translation validation errors. */
	ENGINE_API EMaterialTranslateValidationFlags GetMaterialTranslateValidationFlags() const;

	ENGINE_API bool UserRequestsConvertMaterialToSubstrateMaterial();

	/**
	 * Like IsPropertyActive(), but should be used in context of editor.
	 * For example, there is an optimization that transforms masked materials into opaque materials in certain situations. If this optimization is active,
	 * the opacity mask input will no longer be active normally (since blend mode will be reported as opaque),
	 * but we still want to be able to connect this input from within the material editor.
	 */
	ENGINE_API bool IsPropertyActiveInEditor(EMaterialProperty InProperty) const;

	/** Returns true if this material recompiles on edits to InTexture, and the state of its textures may have changed since its shaders were last cached for rendering. */
	ENGINE_API bool NeedsRecompileForTextureEdit(UTexture const* InTexture) const;

	/** Recompute the ddc cache key and reload the material in case the key is not the same. It will also make sure lightmass texture reference are up to date. */
	ENGINE_API void UpdateMaterialShaderCacheAndTextureReferences();

	/**
	 * Returns the override that UMaterialStaticSwitchBranchOverrideRegistry applies to a static bool expression of this
	 * material on a shader platform name, or Inherit when none does.
	 */
	ENGINE_API EMaterialStaticSwitchBranchOverride GetStaticSwitchBranchOverride(const UMaterialExpressionStaticBoolParameter* Expression, FName ShaderPlatform) const;

	/** Returns true if the override registry forces a static switch parameter of this material dynamic on a shader platform. Safe on any thread. */
	ENGINE_API bool IsStaticSwitchForcedDynamic(FName ParameterName, EShaderPlatform ShaderPlatform) const;

	/**
	 * Removes the static switch parameters the override registry forces dynamic for this material on a shader platform.
	 * Applied only to static parameters that build the shader map id of a MIR translation; MIR translates a switch in the
	 * static parameter set but absent from that id as a dynamic branch.
	 */
	ENGINE_API void RemoveForcedDynamicStaticSwitches(FStaticParameterSet& InOutParameters, EShaderPlatform ShaderPlatform) const;

	/**
	 * Sets or clears the override registry's entry for a static bool expression of this material on a shader platform
	 * name, creating the registry asset when needed, and dirties the registry package. The change takes effect the next
	 * time the material caches shaders; call ForceRecompileForRendering inside an FMaterialUpdateContext to apply it right
	 * away. Returns false if nothing changed or no registry is configured.
	 */
	ENGINE_API bool SetStaticSwitchBranchOverride(UMaterialExpressionStaticBoolParameter* Expression, FName ShaderPlatform, EMaterialStaticSwitchBranchOverride Override);

	ENGINE_API bool SetParameterValueEditorOnly(const FName& ParameterName, const FMaterialParameterMetadata& Meta);
	ENGINE_API bool SetVectorParameterValueEditorOnly(FName ParameterName, FLinearColor InValue);
	ENGINE_API bool SetScalarParameterValueEditorOnly(FName ParameterName, float InValue);
	ENGINE_API bool SetTextureParameterValueEditorOnly(FName ParameterName, UTexture* InValue);
	ENGINE_API bool SetTextureCollectionParameterValueEditorOnly(FName ParameterName, UTextureCollection* InValue);
	ENGINE_API bool SetRuntimeVirtualTextureParameterValueEditorOnly(FName ParameterName, URuntimeVirtualTexture* InValue);
	ENGINE_API bool SetSparseVolumeTextureParameterValueEditorOnly(FName ParameterName, USparseVolumeTexture* InValue);
	ENGINE_API bool SetToonProfileParameterValueEditorOnly(FName ParameterName, UToonProfile* InValue);
	ENGINE_API bool SetFontParameterValueEditorOnly(FName ParameterName, UFont* InFontValue, int32 InFontPage);
	ENGINE_API bool SetStaticComponentMaskParameterValueEditorOnly(FName ParameterName, bool R, bool G, bool B, bool A, FGuid OutExpressionGuid);
	ENGINE_API bool SetStaticSwitchParameterValueEditorOnly(FName ParameterName, bool OutValue, FGuid OutExpressionGuid);

	/**
	 * Add an expression node that represents a parameter to the list of material parameters.
	 * @param	Expression	Pointer to the node that is going to be inserted if it's a parameter type.
	 */
	ENGINE_API bool AddExpressionParameter(UMaterialExpression* Expression);

	/**
	 * Removes an expression node that represents a parameter from the list of material parameters.
	 * @param	Expression	Pointer to the node that is going to be removed if it's a parameter type.
	 */
	ENGINE_API bool RemoveExpressionParameter(UMaterialExpression* Expression);

	/**
	 * A parameter with duplicates has to update its peers so that they all have the same value. If this step isn't performed then
	 * the expression nodes will not accurately display the final compiled material.
	 * @param	Parameter	Pointer to the expression node whose state needs to be propagated.
	 */
	ENGINE_API void PropagateExpressionParameterChanges(const UMaterialExpression* Parameter);

	/**
	 * A parameter with duplicates has to update its peers so that they all have the same value. If this step isn't performed then
	 * the expression nodes will not accurately display the final compiled material.
	 * @param	ParameterName	Name of the parameter to update
	 * @param	Meta			New value of the parameter
	 */
	ENGINE_API void PropagateExpressionParameterChanges(const FName& ParameterName, const FMaterialParameterMetadata& Meta);

	/**
	 * Remove the expression from the editor parameters list (if it exists) and then re-adds it.
	 * @param	Expression	The expression node that represents a parameter that needs updating.
	 */
	ENGINE_API void UpdateExpressionParameterName(UMaterialExpression* Expression);

	/**
	 * Iterate through all of the expression nodes in the material and finds any parameters to put in EditorParameters.
	 */
	ENGINE_API void BuildEditorParameterList();

	/**
	 * Return whether the provided expression parameter has duplicates.
	 * @param	Expression	The expression parameter to check for duplicates.
	 */
	ENGINE_API bool HasDuplicateParameters(const UMaterialExpression* Expression);

	/**
	 * Return whether the provided expression dynamic parameter has duplicates.
	 * @param	Expression	The expression dynamic parameter to check for duplicates.
	 */
	ENGINE_API bool HasDuplicateDynamicParameters(const UMaterialExpression* Expression);

	/**
	 * Iterate through all of the expression nodes and fix up changed properties on
	 * matching dynamic parameters when a change occurs.
	 *
	 * @param	Expression	The expression dynamic parameter.
	 */
	ENGINE_API void UpdateExpressionDynamicParameters(const UMaterialExpression* Expression);
#endif // WITH_EDITOR

	/** Used to detect duplicate parameters. Does not contain parameters in referenced functions! */
	TMap<FName, TArray<UMaterialExpression*>> EditorParameters;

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

private:
	/** Helper function to find an expression by GUID taking into account UMaterialExpressionMaterialFunctionCall. */
	ENGINE_API UMaterialExpression* FindExpressionByGUIDInternal(const FGuid& InGUID, const UClass* ExpectedClass = nullptr);
};

#endif // WITH_EDITORONLY_DATA
