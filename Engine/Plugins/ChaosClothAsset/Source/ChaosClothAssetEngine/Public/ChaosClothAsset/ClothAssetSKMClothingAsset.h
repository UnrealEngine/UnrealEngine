// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ChaosClothAsset/ClothAssetBase.h"
#include "ChaosDeformableBase/DeformableSKMClothingAssetBase.h"
#include "ClothAssetSKMClothingAsset.generated.h"

#define UE_API CHAOSCLOTHASSETENGINE_API

struct FManagedArrayCollection;
struct FChaosClothSimulationModel;

/**
 * Clothing Data implementation for the Cloth/Outfit Asset.
 */
UCLASS(BlueprintType, MinimalAPI)
class UChaosClothAssetSKMClothingAsset final : public UDeformableSKMClothingAssetBase
{
	GENERATED_BODY()
public:
	UE_API UChaosClothAssetSKMClothingAsset(const FObjectInitializer& ObjectInitializer);

#if WITH_EDITOR
	/**
	 * Assign a Cloth or an Outfit Asset to this clothing data's first asset model.
	 * @note This is only possible WITH_EDITOR since the Skeletal Mesh might need to be rebuild when the asset is changed.
	 * @param InAsset The new asset to set.
	 */
	UE_API void SetAsset(const UChaosClothAssetBase* InAsset);

	/**
	 * Call this function whenever the Cloth or Outfit Asset has changed (e.g. once rebuilt in Dataflow).
	 * @param bReregisterComponents Whether to reregister the dependent components. When set to false, the registration must be carried outside of this function call.
	 */
	UE_API void OnAssetChanged(const bool bReregisterComponents = true);
#endif

	/** Return the underlaying Cloth or Outfit Asset used by the first asset model. */
	const UChaosClothAssetBase* GetAsset() const
	{
		return GetAssetModelAsset(0);
	}

	/**
	 * Return the underlaying Cloth or Outfit Asset used by the given asset model.
	 * @param AssetModelIndex Index into the AssetModels array.
	 */
	virtual const UChaosClothAssetBase* GetAssetModelAsset(int32 AssetModelIndex) const override  // Use covariant override to return this class' type
	{
		return Cast<const UChaosClothAssetBase>(Super::GetAssetModelAsset(AssetModelIndex));
	}

	/** Return the index of the simulation model used by the first asset model's Cloth or Outfit Asset. */
	int32 GetClothSimulationModelIndex() const
	{
		return GetSimulationModelIndex(0);
	}

	/** Cloth recomposes several asset models per section, so it supports more than one. */
	virtual int32 GetMaxAssetModels() const override
	{
		return TNumericLimits<int32>::Max();
	}

	/** Return whether any asset model binds the given Cloth or Outfit Asset. */
	bool UsesAsset(const UChaosClothAssetBase* InAsset) const;

	/**
	 * Return the first asset model's bone-remapped transient simulation model, if any.
	 * The reference is invalidated by a transient cache rebuild; copy the shared pointer to keep the model alive.
	 */
	const TSharedPtr<const FChaosClothSimulationModel>& GetTransientSimulationModel() const
	{
		static const TSharedPtr<const FChaosClothSimulationModel> Empty;
		return TransientSimulationModels.IsValidIndex(0) ? TransientSimulationModels[0] : Empty;
	}

	/**
	 * Return the given asset model's bone-remapped transient simulation model, if any.
	 * @param AssetModelIndex Index into the AssetModels array.
	 */
	TSharedPtr<const FChaosClothSimulationModel> GetAssetModelTransientSimulationModel(int32 AssetModelIndex) const;

private:
	//~ Begin UDeformableSKMClothingAssetBase Interface
	virtual int32 GetNumSimulationModels(const UChaosDeformableAssetBase* Asset) const override;
	virtual FName GetSimulationModelNameForIndex(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const override;
	virtual FGuid GetSimulationModelGuidForIndex(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const override;
	virtual bool ModelHasBindableData(const UChaosDeformableAssetBase* Asset, int32 ModelIndex, int32 LODIndex) const override;
	virtual TArray<FName> GetModelUsedBoneNames(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const override;
#if WITH_EDITOR
	virtual bool GenerateDeformerMappings(USkeletalMesh& SkeletalMesh, FSkeletalMeshLODModel& SkeletalMeshLODModel, FSkelMeshSection& SkelMeshSection, int32 AssetLodIndex) override;
#endif
	virtual void ResetTransientSimulationModels() override
	{
		TransientSimulationModels.Reset();
	}
	virtual void RebuildTransientSimulationModel(const USkeletalMesh& SkeletalMesh, int32 AssetModelIndex) override;
	//~ End UDeformableSKMClothingAssetBase Interface

	//~ Begin UClothingAssetBase Interface
#if WITH_EDITOR
	virtual bool BindToSkeletalMesh(USkeletalMesh* SkeletalMesh, const int32 MeshLodIndex, const int32 SectionIndex, const int32 AssetLodIndex) override;
	virtual void GetSimulationMesh(const int32 InMeshLodIndex, TArray<FVector3f>& OutPositions, TArray<uint32>& OutIndices, TArray<float>& OutMaxDistances) const override;
	virtual TArray<TPair<FText, FText>> GetStats() const override;
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	virtual USkinnedAsset* GetSkinnedAssetDependency() const override;  // Legacy singular dependency, returns the first asset model's asset
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	virtual void GetSkinnedAssetDependencies(TArray<USkinnedAsset*>& OutDependencies) const override;
#endif  // #if WITH_EDITOR
	virtual FGuid GetRenderDataKeyGuid() const override;
	//~ End UClothingAssetBase Interface

	/** Filter the asset picker to Cloth and Outfit Assets. */
	UFUNCTION()
	TArray<UClass*> GetAssetAllowedClasses() const;

	/** Legacy reflected entry point listing the first asset model's simulation model ids. */
	UFUNCTION(CallInEditor, Meta = (DeprecatedFunction, DeprecationMessage = "Use GetAssetModelSimulationModelIds instead."))
	UE_DEPRECATED(6.0, "Use GetAssetModelSimulationModelIds instead.")
	TArray<FString> GetClothSimulationModelIds() const;

#if WITH_EDITOR
	struct FBindableAssetModel;  // One asset model with bindable simulation data at a LOD

	/** Gather the asset models contributing at the given LOD, in bind order. This is the order the runtime recomposes the group's data in. */
	TArray<FBindableAssetModel> GatherBindableAssetModels(int32 LODIndex) const;
#endif  // #if WITH_EDITOR

	/** One bone-remapped transient simulation model per asset model in AssetModels. */
	TArray<TSharedPtr<const FChaosClothSimulationModel>> TransientSimulationModels;
};

#undef UE_API
