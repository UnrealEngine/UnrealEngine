// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ClothingAssetBase.h"
#include "ReferenceSkeleton.h"
#include "Engine/SkeletalMesh.h"
#include "DeformableSKMClothingAssetBase.generated.h"

#define UE_API CHAOSDEFORMABLEBASEENGINE_API

class UChaosDeformableAssetBase;
class FSkeletalMeshLODModel;
struct FSkelMeshSection;

/**
 * One asset and its selected simulation model, bound to a set of Skeletal Mesh render sections.
 */
USTRUCT()
struct FDeformableSKMClothingAssetModel
{
	GENERATED_BODY()

	/** Asset used in this clothing data. */
	UPROPERTY(EditAnywhere, Category = "Clothing", Meta = (GetAllowedClasses = "GetAssetAllowedClasses"))
	TObjectPtr<const UChaosDeformableAssetBase> Asset;

#if WITH_EDITORONLY_DATA
	/**
	 * The Simulation Model to use for this Clothing Data. Useful for assets that contain multiple models.
	 * The name is followed by the model GUID, since it is technically possible to have two models with the same name in an asset.
	 */
	UPROPERTY(EditAnywhere, Category = "Clothing", Meta = (DisplayName = "Simulation Model", GetOptions = "GetSimulationModelIds"))
	FString SimulationModelId;
#endif

	UPROPERTY()
	int32 SimulationModelIndex = INDEX_NONE;
};

/**
 * Base Clothing Data implementation for the deformable asset family.
 * Owns the model selection and the Skeletal Mesh binding algorithms; derived classes supply the typed asset, the typed simulation model, and the deformer mapping generation.
 */
UCLASS(Abstract, MinimalAPI)
class UDeformableSKMClothingAssetBase : public UClothingAssetBase
{
	GENERATED_BODY()
public:
	UE_API UDeformableSKMClothingAssetBase(const FObjectInitializer& ObjectInitializer);

	/** Return the underlying asset used in this clothing data. Derived types override this with a covariant typed return. */
	virtual const UChaosDeformableAssetBase* GetAsset() const
	{
		return AssetModels.IsValidIndex(0) ? AssetModels[0].Asset : nullptr;
	}

	/** Return the index of the simulation model used from the asset. */
	int32 GetSimulationModelIndex() const
	{
		return AssetModels.IsValidIndex(0) ? AssetModels[0].SimulationModelIndex : INDEX_NONE;
	}

	UE_API bool HasAnySimulationMeshData(const int32 LODIndex) const;

#if WITH_EDITOR
	/**
	 * Call this function whenever the asset has changed (e.g. once rebuilt in Dataflow).
	 * @param bReregisterComponents Whether to reregister the dependent components. When set to false, the registration must be carried outside of this function call.
	 * @param bForceInvalidate Rebind and invalidate even when the model selection looks unchanged, needed when the whole entry was reset or pasted.
	 */
	UE_API void OnAssetChanged(const bool bReregisterComponents = true, const bool bForceInvalidate = false);

	/**
	 * Assign the asset used by this clothing data.
	 * @note Only available WITH_EDITOR since the Skeletal Mesh may need rebuilding when the asset changes.
	 * @param InAsset The new asset. An asset of the wrong family is rejected and cleared.
	 */
	UE_API void SetAsset(const UChaosDeformableAssetBase* InAsset);
#endif

protected:
	//~ Begin leaf hooks
	/** Return the number of simulation models in the asset. */
	virtual int32 GetNumSimulationModels() const
	PURE_VIRTUAL(UDeformableSKMClothingAssetBase::GetNumSimulationModels, return 0;);

	/** Return the name of the given simulation model. */
	virtual FName GetSimulationModelNameForIndex(int32 ModelIndex) const
	PURE_VIRTUAL(UDeformableSKMClothingAssetBase::GetSimulationModelNameForIndex, return NAME_None;);

	/** Return the GUID of the given simulation model. */
	virtual FGuid GetSimulationModelGuidForIndex(int32 ModelIndex) const
	PURE_VIRTUAL(UDeformableSKMClothingAssetBase::GetSimulationModelGuidForIndex, return FGuid(););

	/** Return whether the model has bindable simulation data at the given LOD (INDEX_NONE checks any LOD). */
	virtual bool ModelHasBindableData(int32 ModelIndex, int32 LODIndex) const
	PURE_VIRTUAL(UDeformableSKMClothingAssetBase::ModelHasBindableData, return false;);

	/** Return the bones used by the given simulation model, to merge into the bound section's bone map. */
	virtual TArray<FName> GetModelUsedBoneNames(int32 ModelIndex) const
	PURE_VIRTUAL(UDeformableSKMClothingAssetBase::GetModelUsedBoneNames, return {};);

#if WITH_EDITOR
	/**
	 * Compute the deformer mappings for a section when they couldn't be copied from the asset's own render sections.
	 * @return false when the mappings can't be generated, in which case the section stays fully skinned.
	 */
	virtual bool GenerateDeformerMappings(USkeletalMesh& SkeletalMesh, FSkeletalMeshLODModel& SkeletalMeshLODModel, FSkelMeshSection& SkelMeshSection, int32 AssetLodIndex)
	PURE_VIRTUAL(UDeformableSKMClothingAssetBase::GenerateDeformerMappings, return false;);
#endif

	/** Drop the bone-remapped transient simulation model. */
	virtual void ResetTransientSimulationModel() {}

	/** Rebuild the bone-remapped transient simulation model against the given skeleton (see FChaosDeformableSimulationModelBase::BuildBoneRemapTables/ApplyBoneRemapTables). */
	virtual void RebuildTransientSimulationModel(const USkeletalMesh& SkeletalMesh) {}
	//~ End leaf hooks

	//~ Begin UClothingAssetBase Interface
#if WITH_EDITOR
	UE_API virtual bool BindToSkeletalMesh(USkeletalMesh* SkeletalMesh, const int32 MeshLodIndex, const int32 SectionIndex, const int32 AssetLodIndex) override;
	UE_API virtual void UnbindFromSkeletalMesh(USkeletalMesh* SkeletalMesh, const int32 MeshLodIndex, const int32 SectionIndex) override;
	UE_API virtual void UpdateAllLODBiasMappings(USkeletalMesh* SkeletalMesh) override;
#endif
	UE_API virtual void RefreshBoneMapping(USkeletalMesh* SkeletalMesh) override;
	virtual bool IsValid() const override
	{
		return GetSimulationModelIndex() != INDEX_NONE;
	}
	virtual void PostUpdateAllAssets() override {}
	//~ End UClothingAssetBase Interface

	//~ Begin UObject Interface
	UE_API virtual void Serialize(FArchive& Ar) override;
#if WITH_EDITOR
	UE_API virtual void PostLoad() override;
	UE_API virtual void BeginDestroy() override;
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	//~ End UObject Interface

#if WITH_EDITOR
	UE_API void OnModelChanged();
	UE_API void OnPostMeshCached(USkeletalMesh* SkeletalMesh);

	/** Update the first entry's model index from its model id dropdown string. */
	UE_API void ResolveModelIndexFromId();

	UE_API FName GetSimulationModelName() const;
	UE_API FGuid GetSimulationModelGuid() const;
#endif

	// Return the first model entry, collapsing any extra entries first.
	FDeformableSKMClothingAssetModel& EnsureSingleAssetModel()
	{
		if (AssetModels.Num() != 1)
		{
			AssetModels.SetNum(1);
		}
		return AssetModels[0];
	}

	UFUNCTION(CallInEditor)
	UE_API TArray<FString> GetSimulationModelIds() const;

	/** Asset and simulation model bound to this clothing data. Fixed at a single entry. */
	UPROPERTY(EditAnywhere, EditFixedSize, Category = "Clothing")
	TArray<FDeformableSKMClothingAssetModel> AssetModels;

private:
#if WITH_EDITOR
	/** Clear the stored asset when the typed accessor rejects it, e.g. a wrong-family asset from a paste or SetAsset. */
	void DiscardMismatchedAsset();
#endif

#if WITH_EDITORONLY_DATA
	UE_DEPRECATED(6.0, "Use AssetModels[0].SimulationModelIndex.")
	UPROPERTY()
	int32 SimulationModelIndex_DEPRECATED = INDEX_NONE;

	UE_DEPRECATED(6.0, "Use AssetModels[0].SimulationModelId.")
	UPROPERTY()
	FString SimulationModelId_DEPRECATED;

	UE_DEPRECATED(6.0, "Use GetAsset() or AssetModels[0].Asset.")
	UPROPERTY()
	TObjectPtr<const UChaosDeformableAssetBase> Asset_DEPRECATED;
#endif
};

#undef UE_API
