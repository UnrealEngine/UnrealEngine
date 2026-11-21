// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ChaosDeformableBase/DeformableAssetBase.h"
#include "Containers/ArrayView.h"
#include "Templates/SharedPointer.h"
#include "ClothAssetBase.generated.h"

#define UE_API CHAOSCLOTHASSETENGINE_API

class UActorComponent;
class UMaterialInterface;
struct FChaosClothSimulationModel;
struct FManagedArrayCollection;

using EChaosClothAssetBaseAsyncProperties UE_DEPRECATED(6.0, "Renamed to EChaosDeformableAssetBaseAsyncProperties.") = EChaosDeformableAssetBaseAsyncProperties;

/**
 * Base cloth asset class.
 * Any object slot based on this type can be either a Cloth Asset or an Outfit Asset.
 */
UCLASS(MinimalAPI, Abstract, BlueprintType)
class UChaosClothAssetBase : public UChaosDeformableAssetBase
{
	GENERATED_BODY()

public:
	UE_API UChaosClothAssetBase(const FObjectInitializer& ObjectInitializer);

	//~ Begin UChaosClothAssetBase interface
	/** Return the cloth typed simulation model; cloth family assets only hold cloth simulation models. */
	UE_API virtual TSharedPtr<const FChaosClothSimulationModel> GetClothSimulationModel(int32 ModelIndex = 0) const;

	UE_DEPRECATED(6.0, "Use HasValidSimulationModels instead, and override it instead of this function.")
	virtual bool HasValidClothSimulationModels() const
	{
		return HasValidSimulationModels();
	}

	UE_DEPRECATED(6.0, "Use GetNumSimulationModels instead, and override it instead of this function.")
	virtual int32 GetNumClothSimulationModels() const
	{
		return GetNumSimulationModels();
	}

	UE_DEPRECATED(6.0, "Use GetSimulationModelName instead, and override it instead of this function.")
	virtual FName GetClothSimulationModelName(int32 ModelIndex) const
	{
		return GetSimulationModelName(ModelIndex);
	}

	/**
	 * Return the per-LOD collections holding data that spans two of this asset's cloths (e.g. springs between outfit pieces).
	 * Cloths are identified by their asset GUIDs, and vertex indices are local to each cloth's LOD collection.
	 */
	virtual TConstArrayView<TSharedRef<const FManagedArrayCollection>> GetCrossClothCollections() const
	{
		return TConstArrayView<TSharedRef<const FManagedArrayCollection>>();
	}

#if WITH_EDITOR
	// Covariant override so cloth callers keep a UChaosClothAssetBase* return.
	virtual UChaosClothAssetBase* CreatePreviewAssetCopy(UObject* Outer, EObjectFlags Flags) const override { return nullptr; }

	/**
	 * Create a transient asset with render data built from the source asset's simulation models.
	 * Used for preview rendering when an asset has no render data, or for rendering the
	 * sim model specifically (e.g. Cloth3DSimView).
	 * @param SourceAsset Asset to read simulation models from.
	 * @param Outer The outer object for the preview asset.
	 * @param Flags Object flags for the preview asset.
	 * @param Material Material to apply. Use FClothEngineTools::GetSimPreviewMaterial() for the default.
	 * @return A transient asset, or nullptr if the source has no valid simulation models.
	 */
	static UE_API UChaosClothAssetBase* CreateSimModelPreviewAsset(
		const UChaosClothAssetBase& SourceAsset,
		UObject* Outer,
		EObjectFlags Flags,
		UMaterialInterface* Material);
#endif
	//~ End UChaosClothAssetBase interface

	//~ Begin UChaosDeformableAssetBase interface
	// Default to the deprecated cloth accessors, so subclasses still overriding them keep working
	UE_API virtual bool HasValidSimulationModels() const override;
	UE_API virtual int32 GetNumSimulationModels() const override;
	UE_API virtual FName GetSimulationModelName(int32 ModelIndex) const override;
	UE_API virtual TSharedPtr<const FChaosDeformableSimulationModelBase> GetSimulationModel(int32 ModelIndex) const override;
	//~ End UChaosDeformableAssetBase interface

	//~ Begin IDataflowContentOwner interface
	UE_API virtual TObjectPtr<UDataflowBaseContent> CreateDataflowContent() override;
	//~ End IDataflowContentOwner interface

	//~ Begin UObject interface
	UE_API virtual void PostLoad() override;
	UE_API virtual void GetAssetRegistryTags(FAssetRegistryTagsContext Context) const override;
	//~ End UObject interface

	//~ Begin USkinnedAsset interface
	UE_API virtual bool IsMinLodQualityLevelEnable() const override;
	//~ End USkinnedAsset interface

#if WITH_EDITORONLY_DATA
	class UAssetImportData* GetAssetImportData() const
	{
		return AssetImportData;
	}

	void SetAssetImportData(class UAssetImportData* InAssetImportData)
	{
		AssetImportData = InAssetImportData;
	}

	static FName GetAssetImportDataMemberName()
	{
		return GET_MEMBER_NAME_CHECKED(UChaosClothAssetBase, AssetImportData);
	}

	UE_API void SetPreviewSceneSkeletalMesh(class USkeletalMesh* Mesh);
	UE_API class USkeletalMesh* GetPreviewSceneSkeletalMesh() const;

	UE_API void SetPreviewSceneAnimation(class UAnimationAsset* Animation);
	UE_API class UAnimationAsset* GetPreviewSceneAnimation() const;
#endif

#if WITH_EDITOR
	/**
	 * Export the graphical representation of this asset to a SkeletalMesh asset.
	 * Includes skinning, but excludes all clothing simulation data since it isn't compatible with the Cloth Asset.
	 * @param SkeletalMesh The empty skeletal mesh asset to be written to.
	 * @return Whether the initialization of the skeletal mesh has succeeded or not.
	 */
	UE_API bool ExportToSkeletalMesh(USkeletalMesh& SkeletalMesh) const;
#endif

protected:
	//~ Begin UChaosDeformableAssetBase component-update interface
	UE_API virtual void OnPropertyChanged(const bool bReregisterComponents = false) const override;
	//~ End UChaosDeformableAssetBase component-update interface

	//~ Begin UChaosDeformableAssetBase interface
	UE_API virtual int32 GetMinLodQualityLevel() const override;
	//~ End UChaosDeformableAssetBase interface

#if WITH_EDITORONLY_DATA
	UE_DEPRECATED(5.8, "Use HasDataflow instead.")
	UPROPERTY()
	bool bHasDataflowAsset = false;
#endif

private:
	/** Update simulation actor/components from the asset data */
	void UpdateSimulationActor(TObjectPtr<AActor>& SimulationActor) const;

#if WITH_EDITORONLY_DATA
	// Deprecated Cloth Editor preview assets, moved to the Dataflow preview Blueprint variables on load
	UPROPERTY(DuplicateTransient)
	TSoftObjectPtr<class USkeletalMesh> PreviewSceneSkeletalMesh_DEPRECATED;

	UPROPERTY(DuplicateTransient)
	TSoftObjectPtr<class UAnimationAsset> PreviewSceneAnimation_DEPRECATED;

	/** Asset data to be used when re-importing */
	UPROPERTY(VisibleAnywhere, Instanced, Category = ImportSettings)
	TObjectPtr<class UAssetImportData> AssetImportData;
#endif
};

#undef UE_API
