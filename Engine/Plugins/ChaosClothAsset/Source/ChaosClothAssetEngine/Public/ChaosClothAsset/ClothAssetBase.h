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
	/** Return whether the asset has any valid cloth simulation models and is simulation enabled. */
	virtual bool HasValidClothSimulationModels() const
	PURE_VIRTUAL(UChaosClothAssetBase::HasValidClothSimulationModels, return false;);

	/** Return the number of cloth simulation models in this asset. */
	virtual int32 GetNumClothSimulationModels() const
	PURE_VIRTUAL(UChaosClothAssetBase::GetNumClothSimulationModels, return 0;);

	/** Return the simulation model physical data. */
	virtual TSharedPtr<const FChaosClothSimulationModel> GetClothSimulationModel(int32 ModelIndex) const
	PURE_VIRTUAL(UChaosClothAssetBase::GetClothSimulationModel, return nullptr;);

	/** Return the name of the specified cloth simulation models in this asset. */
	virtual FName GetClothSimulationModelName(int32 ModelIndex) const
	PURE_VIRTUAL(UChaosClothAssetBase::GetClothSimulationModelName, return NAME_None;);

	/** Return the collections for this asset model (one per LOD). */
	virtual const TArray<TSharedRef<const FManagedArrayCollection>>& GetCollections(int32 ModelIndex) const
	PURE_VIRTUAL(UChaosClothAssetBase::GetCollections, static const TArray<TSharedRef<const FManagedArrayCollection>> EmptyArray; return EmptyArray;);

	/** Return the physics asset used for the simulation by this asset model. */
	virtual const UPhysicsAsset* GetPhysicsAssetForModel(int32 ModelIndex) const
	PURE_VIRTUAL(UChaosClothAssetBase::GetPhysicsAssetForModel, return nullptr;);

	/** Return the asset GUID used to match the render sections for this asset model. */
	virtual FGuid GetAssetGuid(int32 ModelIndex) const
	PURE_VIRTUAL(UChaosClothAssetBase::GetAssetGuid, return FGuid(););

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

	// Re-export shims so consumers of ChaosClothAssetEngine resolve these here and need not link ChaosDeformableBaseEngine.
	UE_API void SetDataflow(UDataflow* InDataflow);
	UE_API UDataflow* GetDataflow();
	UE_API const UDataflow* GetDataflow() const;
	UE_API virtual FDataflowInstance& GetDataflowInstance() override;
	UE_API virtual const FDataflowInstance& GetDataflowInstance() const override;
	UE_API virtual FSkeletalMeshRenderData* GetResourceForRendering() const override;
	UE_API void SetOverlayMaterial(UMaterialInterface* NewOverlayMaterial);
	UE_API void SetOverlayMaterialMaxDrawDistance(float InMaxDrawDistance);
	UE_API void SetHasVertexColors(bool InbHasVertexColors);

	//~ Begin IDataflowContentOwner interface
	UE_API virtual TObjectPtr<UDataflowBaseContent> CreateDataflowContent() override;
	//~ End IDataflowContentOwner interface

	//~ Begin UObject interface
	UE_API virtual void PostLoad() override;
	UE_API virtual void GetAssetRegistryTags(FAssetRegistryTagsContext Context) const override;
#if WITH_EDITOR
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	UE_API virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;
	//~ End UObject interface

	//~ Begin USkinnedAsset interface
	UE_API virtual int32 GetMinLodIdx(bool bForceLowestLODIdx = false) const override;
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
	UE_API virtual void OnAssetChanged(const bool bReregisterComponents = true) const override;
	UE_API virtual TArray<UActorComponent*> GetDependentComponents() const override;
	//~ End UChaosDeformableAssetBase component-update interface

	// Re-export shims (protected, reachable by licensee subclasses) so they resolve here and need not link ChaosDeformableBaseEngine.
	UE_API void SetResourceForRendering(TUniquePtr<FSkeletalMeshRenderData>&& InSkeletalMeshRenderData);
	UE_API void InitResources();
	UE_API void ReleaseResources();
	UE_API void CalculateInvRefMatrices();
	UE_API void CalculateBounds();
	UE_DEPRECATED(5.7, "Use OnAssetChanged instead.")
	UE_API void ReregisterComponents() const;
#if WITH_EDITOR
	UE_API void AppendBuildSettingsToDDCKey(FString& InOutKeySuffix, const ITargetPlatform* TargetPlatform);
	UE_API void StoreDerivedData();
	UE_API void EstablishCookedHeadKey();
	UE_API FSkeletalMeshRenderData* GetSerializeRenderData(FArchive& Ar);
#endif

#if WITH_EDITORONLY_DATA
	UE_DEPRECATED(5.8, "Use HasDataflow instead.")
	UPROPERTY()
	bool bHasDataflowAsset = false;
#endif

private:
	/** Update simulation actor/components from the asset data */
	void UpdateSimulationActor(TObjectPtr<AActor>& SimulationActor) const;

#if WITH_EDITORONLY_DATA
	/** Helper function to move deprecated Cloth Editor preview assets to the new BP variable system. */
	template<typename T>
	void SyncBPPreviewAsset(TSoftObjectPtr<T>& PreviewAsset, const TCHAR* const VarName);

	// The following PreviewScene properties are modeled after PreviewSkeletalMesh in USkeleton
	//	- they are inside WITH_EDITORONLY_DATA because they are not used at game runtime
	//	- TSoftObjectPtrs since that will make it possible to avoid loading these assets until the PreviewScene asks for them
	//	- DuplicateTransient so that if you copy a ClothAsset it won't copy these preview properties
	//	- AssetRegistrySearchable makes it so that if the user searches the name of a PreviewScene asset in the Asset Browser, it will return any ClothAssets that use it

	/** Optional Skeletal Mesh that the cloth asset is attached to in the Preview Scene in the Cloth Editor */
	UPROPERTY(DuplicateTransient, AssetRegistrySearchable)
	TSoftObjectPtr<class USkeletalMesh> PreviewSceneSkeletalMesh;

	/** Optional animation attached to PreviewSceneSkeletalMesh in the Preview Scene in the Cloth Editor */
	UPROPERTY(DuplicateTransient, AssetRegistrySearchable)
	TSoftObjectPtr<class UAnimationAsset> PreviewSceneAnimation;

	/** Asset data to be used when re-importing */
	UPROPERTY(VisibleAnywhere, Instanced, Category = ImportSettings)
	TObjectPtr<class UAssetImportData> AssetImportData;
#endif
};

#undef UE_API
