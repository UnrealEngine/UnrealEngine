// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Materials/Material.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialInstance.h"
#include "StaticParameterSet.h"
#include "MaterialFunctionInstance.generated.h"

/**
 * A material function instance defines parameter overrides for a parent material function.
 */
UCLASS(hidecategories=object, MinimalAPI)
class UMaterialFunctionInstance : public UMaterialFunctionInterface
{
	GENERATED_UCLASS_BODY()

	ENGINE_API void SetParent(UMaterialFunctionInterface* NewParent);

	virtual EMaterialFunctionUsage GetMaterialFunctionUsage() override;

	/** Parent function. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category=MaterialFunctionInstance, AssetRegistrySearchable)
	TObjectPtr<UMaterialFunctionInterface> Parent;

	/** Base function. */
	UPROPERTY(AssetRegistrySearchable)
	TObjectPtr<UMaterialFunctionInterface> Base;

	/** Scalar parameters. */
	UPROPERTY(EditAnywhere, Category=MaterialFunctionInstance)
	TArray<struct FScalarParameterValue> ScalarParameterValues;

	/** Vector parameters. */
	UPROPERTY(EditAnywhere, Category=MaterialFunctionInstance)
	TArray<struct FVectorParameterValue> VectorParameterValues;

	/** DoubleVector parameters. */
	UPROPERTY(EditAnywhere, Category = MaterialFunctionInstance)
	TArray<struct FDoubleVectorParameterValue> DoubleVectorParameterValues;

	/** Texture parameters. */
	UPROPERTY(EditAnywhere, Category=MaterialFunctionInstance)
	TArray<struct FTextureParameterValue> TextureParameterValues;

	/** Texture Collection parameters. */
	UPROPERTY(EditAnywhere, Category=MaterialFunctionInstance)
	TArray<struct FTextureCollectionParameterValue> TextureCollectionParameterValues;

	/** Parameter Collection parameters. */
	UPROPERTY(EditAnywhere, Category=MaterialFunctionInstance)
	TArray<struct FParameterCollectionParameterValue> ParameterCollectionParameterValues;

	/** Font parameters. */
	UPROPERTY(EditAnywhere, Category=MaterialFunctionInstance)
	TArray<struct FFontParameterValue> FontParameterValues;

	/** Static switch parameters. */
	UPROPERTY(EditAnywhere, Category=MaterialFunctionInstance)
	TArray<struct FStaticSwitchParameter> StaticSwitchParameterValues;

	/** Static component mask parameters. */
	UPROPERTY(EditAnywhere, Category=MaterialFunctionInstance)
	TArray<struct FStaticComponentMaskParameter> StaticComponentMaskParameterValues;

	/** Runtime virtual texture parameters. */
	UPROPERTY(EditAnywhere, Category = MaterialFunctionInstance)
	TArray<struct FRuntimeVirtualTextureParameterValue> RuntimeVirtualTextureParameterValues;

	/** Sparse volume texture parameters. */
	UPROPERTY(EditAnywhere, Category = MaterialFunctionInstance)
	TArray<struct FSparseVolumeTextureParameterValue> SparseVolumeTextureParameterValues;

	/** Toon profile parameters. */
	UPROPERTY(EditAnywhere, Category = MaterialFunctionInstance)
	TArray<struct FToonProfileParameterValue> ToonProfileParameterValues;

	/** Material cache field parameters. Assigned by the system that owns the geometry, not authored. */
	UPROPERTY()
	TArray<struct FMaterialCacheFieldParameterValue> MaterialCacheFieldParameterValues;

	/** Final instances only let their descendants change values that do not change shader code. */
	UPROPERTY(EditAnywhere, Category=Material)
	uint8 bFinal : 1;

	/** Returns true if this instance has a static switch or static component mask entry with bOverride set. */
	ENGINE_API bool HasStaticPermutationOverrides() const;

#if WITH_EDITOR
	ENGINE_API void UpdateParameterSet();
	ENGINE_API void OverrideMaterialInstanceParameterValues(class UMaterialInstance* Instance);

	/** Returns this instance if it is final, else its nearest final function instance ancestor, else null. */
	ENGINE_API UMaterialFunctionInstance const* FindFinalInstance() const;

	/** Returns true if this instance or any function instance in its parent chain is final. */
	ENGINE_API bool IsFinalOrHasFinalAncestor() const;

	/** Returns the nearest final function instance strictly above this instance, else null. The outermost final ancestor supplies the static state. */
	ENGINE_API UMaterialFunctionInstance const* FindFinalAncestor() const;

	/** Returns false when a function instance in the parent chain is final, so this instance may not override static parameters. */
	ENGINE_API bool IsStaticPermutationAllowed() const;

	/** Returns true if a final ancestor is making this instance ignore static switch or component mask overrides it has authored. */
	ENGINE_API bool HasIgnoredStaticPermutationOverrides() const;

	/**
	 * Clears the static switch and component mask overrides a final ancestor makes this instance ignore. Returns false if there
	 * was nothing to clear. Materials using it compile the same code, these overrides were already ignored.
	 */
	ENGINE_API bool ClearIgnoredStaticPermutationOverrides();
#endif // WITH_EDITOR

	//~ Begin UMaterialFunctionInterface interface
#if WITH_EDITOR
	virtual void UpdateFromFunctionResource() override;
	virtual void GetInputsAndOutputs(TArray<struct FFunctionExpressionInput>& OutInputs, TArray<struct FFunctionExpressionOutput>& OutOutputs) const override;
#endif
	virtual bool ValidateFunctionUsage(class FMaterialCompiler* Compiler, const FFunctionExpressionOutput& Output) override;

	virtual void PostLoad() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostTransacted(const FTransactionObjectEvent& TransactionEvent) override;
	virtual void GetAssetRegistryTags(FAssetRegistryTagsContext Context) const override;
	virtual EDataValidationResult IsDataValid(class FDataValidationContext& Context) const override;
	virtual int32 Compile(class FMaterialCompiler* Compiler, const struct FFunctionExpressionOutput& Output) override;
	virtual void LinkIntoCaller(const TArray<FFunctionExpressionInput>& CallerInputs) override;
	virtual void UnlinkFromCaller() override;
#endif

#if WITH_EDITORONLY_DATA
	virtual void Serialize(FArchive& Ar) override;
	virtual bool IsDependent(UMaterialFunctionInterface* OtherFunction) override;
	ENGINE_API virtual bool IterateDependentFunctions(TFunctionRef<bool(UMaterialFunctionInterface*)> Predicate) const override;
	ENGINE_API virtual void GetDependentFunctions(TArray<UMaterialFunctionInterface*>& DependentFunctions) const override;
#endif

#if WITH_EDITOR
	virtual UMaterialInterface* GetPreviewMaterial() override;
	virtual void UpdateInputOutputTypes() override;
	virtual bool HasFlippedCoordinates() const override;
#endif

	virtual UMaterialFunction* GetBaseFunction(FMFRecursionGuard RecursionGuard = FMFRecursionGuard()) override;
	virtual const UMaterialFunction* GetBaseFunction(FMFRecursionGuard RecursionGuard = FMFRecursionGuard()) const override;

#if WITH_EDITOR
	virtual bool GetParameterOverrideValue(EMaterialParameterType Type, const FName& ParameterName, FMaterialParameterMetadata& OutValue, FMFRecursionGuard RecursionGuard = FMFRecursionGuard()) const override;
#endif // WITH_EDITOR
	//~ End UMaterialFunctionInterface interface

protected:
#if WITH_EDITORONLY_DATA
	UPROPERTY(transient)
	TObjectPtr<class UMaterialInstanceConstant> PreviewMaterial;
#endif // WITH_EDITORONLY_DATA
};
