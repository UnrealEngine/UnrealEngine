// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/SkinnedAsset.h"
#include "Dataflow/DataflowContent.h"
#include "Dataflow/DataflowInstance.h"
#include "ClothAssetBase.generated.h"

class FSkeletalMeshRenderData;
class FSkinnedAssetCompilationContext;
class USkeletalMesh;
class UDataflow;
struct FChaosClothSimulationModel;
struct FManagedArrayCollection;

/**
 * Base cloth asset class.
 */
UCLASS(ABSTRACT)
class CHAOSCLOTHASSETENGINE_API UChaosClothAssetBase
	: public USkinnedAsset
	, public IDataflowContentOwner
	, public IDataflowInstanceInterface
{
	GENERATED_BODY()

public:
	UChaosClothAssetBase(const FObjectInitializer& ObjectInitializer);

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

	/** Return the collections that use the property facade for this asset model (one per LOD). */
	virtual const TArray<TSharedRef<FManagedArrayCollection>>& GetCollections(int32 ModelIndex) const
	PURE_VIRTUAL(UChaosClothAssetBase::GetCollections, static const TArray<TSharedRef<FManagedArrayCollection>> EmptyArray; return EmptyArray;);

	/** Return the physics asset used for the simulation by this asset model. */
	virtual const UPhysicsAsset* GetPhysicsAssetForModel(int32 ModelIndex) const
	PURE_VIRTUAL(UChaosClothAssetBase::GetPhysicsAssetForModel, return nullptr;);

#if WITH_EDITOR
	/** Load the platform render data from the DDC if cached, otherwise generate the data and cache it. */
	virtual void CacheDerivedData(FSkinnedAssetCompilationContext* /*Context*/) {}
#endif

	/** Set the specified reference skeleton or a default reference skeleton with a simple root if ReferenceSkeleton is nullptr. */
	virtual void SetReferenceSkeleton(const FReferenceSkeleton* ReferenceSkeleton);
	//~ End UChaosClothAssetBase interface

	//~ Begin IDataflowContentOwner interface 
	virtual TObjectPtr<UDataflowBaseContent> CreateDataflowContent() override;
	virtual void WriteDataflowContent(const TObjectPtr<UDataflowBaseContent>& DataflowContent) const override;
	virtual void ReadDataflowContent(const TObjectPtr<UDataflowBaseContent>& DataflowContent) override;
	//~ End IDataflowContentOwner interface 

	//~ Begin IDataflowInstanceInterface interface
	virtual const FDataflowInstance& GetDataflowInstance() const { return DataflowInstance; };
	//~ End IDataflowInstanceInterface interface

	//~ Begin UObject interface
	virtual void BeginDestroy() override;
	virtual bool IsReadyForFinishDestroy() override;
	//~ End UObject interface

	//~ Begin USkinnedAsset interface
	virtual FSkeletalMeshLODInfo* GetLODInfo(int32 Index);
	virtual const FSkeletalMeshLODInfo* GetLODInfo(int32 Index) const;
	virtual FReferenceSkeleton& GetRefSkeleton() override;
	virtual const FReferenceSkeleton& GetRefSkeleton() const override;
	virtual FSkeletalMeshRenderData* GetResourceForRendering() const override;
	virtual TArray<FSkeletalMeshLODInfo>& GetLODInfoArray() override
	{
		return LODInfo;
	}
	virtual const TArray<FSkeletalMeshLODInfo>& GetLODInfoArray() const override
	{
		return LODInfo;
	}
	virtual int32 GetDefaultMinLod() const
	{
		return 0;
	}
	virtual const FPerPlatformInt& GetMinLod() const override
	{
		return MinLod;
	}
	virtual int32 GetLODNum() const override
	{
		return LODInfo.Num();
	}
	virtual FBoxSphereBounds GetBounds() const override
	{
		return Bounds;
	}
	virtual TArray<class USkeletalMeshSocket*> GetActiveSocketList() const override
	{
		return TArray<class USkeletalMeshSocket*>();
	}
	virtual USkeletalMeshSocket* FindSocket(FName InSocketName) const override
	{
		return nullptr;
	}
	virtual USkeletalMeshSocket* FindSocketInfo(FName InSocketName, FTransform& OutTransform, int32& OutBoneIndex, int32& OutIndex) const override
	{
		return nullptr;
	}
	virtual UMeshDeformer* GetDefaultMeshDeformer() const override
	{
		return nullptr;
	}
	/** Get the default overlay material used by this mesh */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Material")
	virtual class UMaterialInterface* GetOverlayMaterial() const override;
	/** Get the default overlay material max draw distance used by this mesh */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Material")
	virtual float GetOverlayMaterialMaxDrawDistance() const override;
	virtual bool IsValidLODIndex(int32 Index) const override
	{
		return LODInfo.IsValidIndex(Index);
	}
	virtual int32 GetMinLodIdx(bool bForceLowestLODIdx = false) const override;
	virtual bool NeedCPUData(int32 LODIndex) const override
	{
		return false;
	}
	virtual bool GetHasVertexColors() const override;
	virtual int32 GetPlatformMinLODIdx(const ITargetPlatform* TargetPlatform) const override;
	virtual const FPerPlatformBool& GetDisableBelowMinLodStripping() const override { return DisableBelowMinLodStripping; }
	virtual bool IsMinLodQualityLevelEnable() const override;
	//~ End USkinnedAsset interface

	const FPerQualityLevelInt& GetQualityLevelMinLod() const
	{
		return MinQualityLevelLOD;
	}
	void SetQualityLevelMinLod(FPerQualityLevelInt InMinLod)
	{
		MinQualityLevelLOD = MoveTemp(InMinLod);
	}

	/** Change the default overlay material used by this mesh */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Material")
	void SetOverlayMaterial(class UMaterialInterface* NewOverlayMaterial);
	/** Change the default overlay material max draw distance used by this mesh */
	UFUNCTION(BlueprintCallable, Category = "Rendering|Material")
	void SetOverlayMaterialMaxDrawDistance(float InMaxDrawDistance);

	/**
	 * Set the Dataflow graph asset for this asset.
	 * @param InDataflow The new dataflow asset.
	 */
	void SetDataflow(UDataflow* InDataflow)
	{
		DataflowInstance.SetDataflowAsset(InDataflow);
	}

	/** Return the Dataflow graph asset associated to this asset if any. */
	UDataflow* GetDataflow()
	{
		return DataflowInstance.GetDataflowAsset();
	}

	/** Return the Dataflow graph asset associated to this asset if any, const version. */
	const UDataflow* GetDataflow() const
	{
		return DataflowInstance.GetDataflowAsset();
	}

#if WITH_EDITORONLY_DATA
	void SetPreviewSceneSkeletalMesh(USkeletalMesh* Mesh);
	USkeletalMesh* GetPreviewSceneSkeletalMesh() const;

	void SetPreviewSceneAnimation(UAnimationAsset* Animation);
	UAnimationAsset* GetPreviewSceneAnimation() const;
#endif

	void SetHasVertexColors(bool InbHasVertexColors);

protected:
	/** Reregister all components using this asset to reset the simulation in case anything has changed. */
	void ReregisterComponents();

	/**
	 * Wait for the asset to finish compilation to protect internal skinned asset data from race conditions during async build.
	 * This should be called before accessing all async accessible properties.
	 */
	template <typename EnumType UE_REQUIRES(TIsEnum<EnumType>::Value)>
	void WaitUntilAsyncPropertyReleased(const EnumType AsyncProperties, ESkinnedAssetAsyncPropertyLockType LockType = ESkinnedAssetAsyncPropertyLockType::ReadWrite) const
	{
		checkf((uint64)AsyncProperties <= (uint64)TNumericLimits<uint32>::Max(), TEXT("Cannot have more than 32 async properties per derived class."));
		WaitUntilAsyncPropertyReleasedInternal((uint64)AsyncProperties << 32ull, LockType);
	}

	/** Set render data. */
	void SetResourceForRendering(TUniquePtr<FSkeletalMeshRenderData>&& InSkeletalMeshRenderData);

	/** Initialize all render resources. */
	void InitResources();

	/** Safely release the render data. */
	void ReleaseResources();

#if WITH_EDITOR
	/** Initial step for the building process - Can't be done in parallel. USkinnedAsset Interface. */
	virtual void BeginBuildInternal(FSkinnedAssetBuildContext& Context) override;

	/** Thread-safe part. USkinnedAsset Interface. */
	virtual void ExecuteBuildInternal(FSkinnedAssetBuildContext& Context) override;

	/** Complete the building process - Can't be done in parallel. USkinnedAsset Interface. */
	virtual void FinishBuildInternal(FSkinnedAssetBuildContext& Context) override;
#endif

	UE_DEPRECATED(5.6, "This must be protected for async build, always use the accessors even internally.")
	UPROPERTY()
	uint8 bHasVertexColors : 1 = false;

	UPROPERTY(EditAnywhere, Category = "Dataflow")
	FDataflowInstance DataflowInstance;

	/** Reference skeleton created from the provided skeleton asset. */
	UE_DEPRECATED(5.4, "This must be protected for async build, always use the accessors even internally.")
	FReferenceSkeleton RefSkeleton;

	/** Struct containing information for each LOD level, such as materials to use, and when use the LOD. Not currently editable or customizable through the Dataflow. */
	UPROPERTY(VisibleAnywhere, EditFixedSize, Category = LevelOfDetails)
	TArray<FSkeletalMeshLODInfo> LODInfo;

	/** Set the Minimum LOD by Quality Level. This property is used when "Use Cloth Asset Min LOD Per Quality Levels" is set at the Project level. Otherwise, the (per platform) Minimum LOD value is used.*/
	UPROPERTY(EditAnywhere, Category = LODSettings, meta = (DisplayName = "Quality Level Minimum LOD"))
	FPerQualityLevelInt MinQualityLevelLOD = 0;

	UPROPERTY(EditAnywhere, Category = LODSettings)
	FPerPlatformBool DisableBelowMinLodStripping;

	/** Set the Minimum LOD by platform. This property is overriden by "Quality Level Minimum LOD" when "Use Cloth Asset Min LOD Per Quality Levels" is set at the Project level.*/
	UPROPERTY(EditAnywhere, Category = LODSettings, Meta = (DisplayName = "Minimum LOD"))
	FPerPlatformInt MinLod = 0;

	/** Enable raytracing for this asset. */
	UPROPERTY(EditAnywhere, Category = RayTracing)
	uint8 bSupportRayTracing : 1;

	/** Minimum raytracing LOD for this asset. */
	UPROPERTY(EditAnywhere, Category = RayTracing)
	int32 RayTracingMinLOD;

	/** Default translucent material to blend on top of this mesh. Mesh will be rendered twice - once with a base material and once with overlay material */
	UE_DEPRECATED(5.6, "This must be protected for async build, always use the accessors even internally.")
	UPROPERTY(EditAnywhere, Category = Rendering)
	TObjectPtr<class UMaterialInterface> OverlayMaterial;

	/** Default max draw distance for overlay material. A distance of 0 indicates that overlay will be culled using primitive max distance. */
	UE_DEPRECATED(5.6, "This must be protected for async build, always use the accessors even internally.")
	UPROPERTY(EditAnywhere, Category = Rendering)
	float OverlayMaterialMaxDrawDistance;


	/** Bounds for this asset. */
	FBoxSphereBounds Bounds;

private:
	enum class EAsyncProperties : uint32;
	FRIEND_ENUM_CLASS_FLAGS(EAsyncProperties);

	/**
	 * Wait for the asset to finish compilation to protect internal skinned asset data from race conditions during async build.
	 * This should be called before accessing all async accessible properties.
	 */
	template <>
	void WaitUntilAsyncPropertyReleased<EAsyncProperties>(const EAsyncProperties AsyncProperties, ESkinnedAssetAsyncPropertyLockType LockType) const
	{
		WaitUntilAsyncPropertyReleasedInternal((uint64)AsyncProperties, LockType);
	}

#if WITH_EDITORONLY_DATA
	// The following PreviewScene properties are modeled after PreviewSkeletalMesh in USkeleton
	//	- they are inside WITH_EDITORONLY_DATA because they are not used at game runtime
	//	- TSoftObjectPtrs since that will make it possible to avoid loading these assets until the PreviewScene asks for them
	//	- DuplicateTransient so that if you copy a ClothAsset it won't copy these preview properties
	//	- AssetRegistrySearchable makes it so that if the user searches the name of a PreviewScene asset in the Asset Browser, it will return any ClothAssets that use it

	/** Optional Skeletal Mesh that the cloth asset is attached to in the Preview Scene in the Cloth Editor */
	UPROPERTY(DuplicateTransient, AssetRegistrySearchable)
	TSoftObjectPtr<USkeletalMesh> PreviewSceneSkeletalMesh;

	/** Optional animation attached to PreviewSceneSkeletalMesh in the Preview Scene in the Cloth Editor */
	UPROPERTY(DuplicateTransient, AssetRegistrySearchable)
	TSoftObjectPtr<UAnimationAsset> PreviewSceneAnimation;
#endif

	/** Rendering data. */
	TUniquePtr<FSkeletalMeshRenderData> SkeletalMeshRenderData;

	/** A fence which is used to keep track of the rendering thread releasing the static mesh resources. */
	FRenderCommandFence ReleaseResourcesFence;
};
