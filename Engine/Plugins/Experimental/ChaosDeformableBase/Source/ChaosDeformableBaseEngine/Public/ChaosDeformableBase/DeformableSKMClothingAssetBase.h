// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ClothingAssetBase.h"
#include "Containers/ArrayView.h"
#include "PointWeightMap.h"
#include "ReferenceSkeleton.h"
#include "Templates/Tuple.h"
#include "Engine/SkeletalMesh.h"
#include "DeformableSKMClothingAssetBase.generated.h"

#define UE_API CHAOSDEFORMABLEBASEENGINE_API

class UChaosDeformableAssetBase;
class FSkeletalMeshLODModel;
struct FChaosDeformableSimulationModelBase;
struct FMeshToMeshVertData;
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
	UPROPERTY(EditAnywhere, Category = "Clothing", Meta = (DisplayName = "Simulation Model"))
	FString SimulationModelId;
#endif

	UPROPERTY()
	int32 SimulationModelIndex = INDEX_NONE;
};

/**
 * Base Clothing Data implementation for the deformable asset family.
 * Owns the model selection and the Skeletal Mesh binding algorithms, including the deformer mapping composition of several asset models;
 * derived classes supply the typed asset, the typed simulation model, and the per model data the mappings are built from (see the leaf hooks).
 */
UCLASS(Abstract, MinimalAPI)
class UDeformableSKMClothingAssetBase : public UClothingAssetBase
{
	GENERATED_BODY()
public:
	UE_API UDeformableSKMClothingAssetBase(const FObjectInitializer& ObjectInitializer);

	/** Return the number of asset models bound to this clothing data. */
	int32 GetNumAssetModels() const
	{
		return AssetModels.Num();
	}

	/** Return the asset used by the first asset model. Derived types hide this with a covariant typed accessor. */
	const UChaosDeformableAssetBase* GetAsset() const
	{
		return GetAssetModelAsset(0);
	}

	/**
	 * Return the asset used by the given asset model. Derived types override this with a covariant typed return.
	 * @param AssetModelIndex Index into the AssetModels array.
	 */
	virtual const UChaosDeformableAssetBase* GetAssetModelAsset(int32 AssetModelIndex) const
	{
		return AssetModels.IsValidIndex(AssetModelIndex) ? AssetModels[AssetModelIndex].Asset : nullptr;
	}

	/**
	 * Return the index of the simulation model used by the given asset model.
	 * @param AssetModelIndex Index into the AssetModels array.
	 */
	int32 GetSimulationModelIndex(int32 AssetModelIndex = 0) const
	{
		return AssetModels.IsValidIndex(AssetModelIndex) ? AssetModels[AssetModelIndex].SimulationModelIndex : INDEX_NONE;
	}

	/**
	 * Return the ids of the bindable simulation models in the given asset model's asset.
	 * @param AssetModelIndex Index into the AssetModels array.
	 */
	UE_API TArray<FString> GetAssetModelSimulationModelIds(int32 AssetModelIndex) const;

	/** Return whether any asset model binds the given asset. */
	UE_API bool UsesAsset(const UChaosDeformableAssetBase* InAsset) const;

	/**
	 * Return the given asset model's bone-remapped transient simulation model, if any.
	 * @param AssetModelIndex Index into the AssetModels array.
	 */
	UE_API TSharedPtr<const FChaosDeformableSimulationModelBase> GetAssetModelTransientSimulationModel(int32 AssetModelIndex) const;

	UE_API bool HasAnySimulationMeshData(const int32 LODIndex) const;

	/** Return whether any asset model resolves to a simulation model. */
	UE_API virtual bool IsValid() const override;

#if WITH_EDITOR
	/**
	 * Call this function whenever the asset has changed (e.g. once rebuilt in Dataflow).
	 * @param bReregisterComponents Whether to reregister the dependent components. When set to false, the registration must be carried outside of this function call.
	 * @param bForceInvalidate Rebind and invalidate even when the model selection looks unchanged, needed when the whole asset model was reset or pasted.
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
	/** Return the number of simulation models in the given asset. */
	UE_API virtual int32 GetNumSimulationModels(const UChaosDeformableAssetBase* Asset) const;

	/** Return the name of the given simulation model in the given asset. */
	UE_API virtual FName GetSimulationModelNameForIndex(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const;

	/** Return the GUID of the given simulation model in the given asset. */
	UE_API virtual FGuid GetSimulationModelGuidForIndex(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const;

	/** Return the bones used by the given asset's model, to merge into the bound section's bone map. */
	UE_API virtual TArray<FName> GetModelUsedBoneNames(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const;

	//~ Begin leaf hooks
	/** Return whether the given asset's model has bindable simulation data at the given LOD (INDEX_NONE checks any LOD). */
	UE_API virtual bool ModelHasBindableData(const UChaosDeformableAssetBase* Asset, int32 ModelIndex, int32 LODIndex) const;

	/** Return the number of simulation vertices the given asset's model outputs at the given LOD, the vertices its deformer mapping indexes. */
	UE_API virtual int32 GetModelNumSimulationVertices(const UChaosDeformableAssetBase* Asset, int32 ModelIndex, int32 LODIndex) const;

#if WITH_EDITOR
	/** Return the given asset's model max distance map at the given LOD, gating the fixed vertex skinning fallback of a computed deformer mapping. Defaults to every vertex free to move. */
	UE_API virtual FPointWeightMap GetModelMaxDistances(const UChaosDeformableAssetBase* Asset, int32 ModelIndex, int32 LODIndex, int32 NumModelVertices) const;

	/** Append the given asset's model authored deformer mappings stored in its collection at the given LOD (e.g. Proxy Deformer render patterns), paired with their render positions. */
	virtual void GetModelCollectionDeformerMappings(const UChaosDeformableAssetBase* Asset, int32 ModelIndex, int32 LODIndex, TArray<TPair<TConstArrayView<FVector3f>, TArray<FMeshToMeshVertData>>>& OutMappings) const {}

	/**
	 * Return the surface mesh the given asset's model deformer mapping is computed against when it has no authored mapping aligned to the section.
	 * Its vertices are the model's simulation vertices. Defaults to the simulation model's mesh.
	 * @return false when the model has no surface mesh at this LOD.
	 */
	UE_API virtual bool GetModelSourceMesh(const UChaosDeformableAssetBase* Asset, int32 ModelIndex, int32 LODIndex, TConstArrayView<FVector3f>& OutPositions, TArray<uint32>& OutIndices) const;

	/**
	 * Build the section deformer mappings from every bound asset model, whose simulation meshes are concatenated in asset model order.
	 * Called when the mappings could not be copied from a single asset model's own render sections.
	 * @return false when the mappings can't be generated, in which case the section stays fully skinned.
	 */
	UE_API virtual bool GenerateDeformerMappings(USkeletalMesh& SkeletalMesh, FSkeletalMeshLODModel& SkeletalMeshLODModel, FSkelMeshSection& SkelMeshSection, int32 AssetLodIndex);
#endif

	/** Return a new copy of the given asset model's simulation model, of the family's simulation model type, or null when the asset model doesn't resolve to one. */
	virtual TSharedPtr<FChaosDeformableSimulationModelBase> CopyAssetModelSimulationModel(int32 AssetModelIndex) const
	PURE_VIRTUAL(UDeformableSKMClothingAssetBase::CopyAssetModelSimulationModel, return nullptr;);
	//~ End leaf hooks

	/** Drop every bone-remapped transient simulation model, whatever the current selection count. */
	virtual void ResetTransientSimulationModels()
	{
		TransientSimulationModels.Reset();
	}

	/** Rebuild the given asset model's bone-remapped transient simulation model against the given skeleton (see FChaosDeformableSimulationModelBase::BuildBoneRemapTables/ApplyBoneRemapTables). */
	UE_API virtual void RebuildTransientSimulationModel(const USkeletalMesh& SkeletalMesh, int32 AssetModelIndex);

#if WITH_EDITOR
	/** One asset model with bindable simulation data at a LOD, and its slot in the concatenated simulation mesh. */
	struct FBindableAssetModel
	{
		const UChaosDeformableAssetBase* Asset = nullptr;
		int32 SimulationModelIndex = INDEX_NONE;
		TSharedPtr<const FChaosDeformableSimulationModelBase> SimulationModel;
		int32 NumVertices = 0;  // Simulation vertices this model contributes at the LOD
		int32 VertexOffset = 0;  // Start of this model's vertices in the concatenated simulation mesh

		// Vertex count of the concatenated simulation mesh the gathered asset models form
		static int32 GetNumConcatenatedVertices(TConstArrayView<FBindableAssetModel> BindableAssetModels)
		{
			return BindableAssetModels.Num() ? BindableAssetModels.Last().VertexOffset + BindableAssetModels.Last().NumVertices : 0;
		}
	};

	/** Gather the asset models contributing at the given LOD, in bind order. This is the order the runtime recomposes the group's data in. */
	TArray<FBindableAssetModel> GatherBindableAssetModels(int32 LODIndex) const;
#endif

	//~ Begin UClothingAssetBase Interface
#if WITH_EDITOR
	UE_API virtual bool BindToSkeletalMesh(USkeletalMesh* SkeletalMesh, const int32 MeshLodIndex, const int32 SectionIndex, const int32 AssetLodIndex) override;
	UE_API virtual void UnbindFromSkeletalMesh(USkeletalMesh* SkeletalMesh, const int32 MeshLodIndex, const int32 SectionIndex) override;
	UE_API virtual void UpdateAllLODBiasMappings(USkeletalMesh* SkeletalMesh) override;
	UE_API virtual void GetSimulationMesh(const int32 InMeshLodIndex, TArray<FVector3f>& OutPositions, TArray<uint32>& OutIndices, TArray<float>& OutMaxDistances) const override;
	UE_API virtual TArray<TPair<FText, FText>> GetStats() const override;
	UE_API virtual void GetSkinnedAssetDependencies(TArray<USkinnedAsset*>& OutDependencies) const override;
#endif
	UE_API virtual void RefreshBoneMapping(USkeletalMesh* SkeletalMesh) override;
	virtual void PostUpdateAllAssets() override {}
	UE_API virtual FGuid GetRenderDataKeyGuid() const override;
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

	/** Update the given asset model's model index from its model id dropdown string. */
	UE_API void ResolveModelIndexFromId(int32 AssetModelIndex);

	/**
	 * Clear a wrong-family asset then re-resolve the given asset model's model index against its asset.
	 * @param bOutDiscardedMismatchedAsset Set to true when a wrong-family asset was cleared, so the caller can batch a single notification.
	 * @return Whether the asset model changed.
	 */
	bool ValidateAssetModel(int32 AssetModelIndex, bool& bOutDiscardedMismatchedAsset);

	UE_API FName GetSimulationModelName(int32 AssetModelIndex) const;
	UE_API FGuid GetSimulationModelGuid(int32 AssetModelIndex) const;
#endif

	UFUNCTION(CallInEditor, Meta = (DeprecatedFunction, DeprecationMessage = "Use GetAssetModelSimulationModelIds instead."))
	UE_DEPRECATED(6.0, "Use GetAssetModelSimulationModelIds instead.")
	UE_API TArray<FString> GetSimulationModelIds() const;

	/**
	 * Maximum number of asset models this clothing data supports.
	 * Defaults to one: only families whose runtime recomposes several asset models per section may raise it.
	 */
	virtual int32 GetMaxAssetModels() const
	{
		return 1;
	}

	/** Asset and simulation model pairs bound to this clothing data. */
	UPROPERTY(EditAnywhere, Category = "Clothing")
	TArray<FDeformableSKMClothingAssetModel> AssetModels;

private:
	/** One bone-remapped transient simulation model per asset model in AssetModels. */
	TArray<TSharedPtr<const FChaosDeformableSimulationModelBase>> TransientSimulationModels;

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
