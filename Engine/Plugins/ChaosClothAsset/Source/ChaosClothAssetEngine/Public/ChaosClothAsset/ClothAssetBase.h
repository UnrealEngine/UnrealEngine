// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/SkinnedAsset.h"
#include "Dataflow/DataflowContent.h"
#include "Dataflow/DataflowInstance.h"
#include "ClothAssetBase.generated.h"

class FSkeletalMeshRenderData;
class FSkinnedAssetCompilationContext;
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

	/** Return the collections for this asset model (one per LOD). */
	virtual const TArray<TSharedRef<const FManagedArrayCollection>>& GetCollections(int32 ModelIndex) const
	PURE_VIRTUAL(UChaosClothAssetBase::GetCollections, static const TArray<TSharedRef<const FManagedArrayCollection>> EmptyArray; return EmptyArray;);

	/** Return the physics asset used for the simulation by this asset model. */
	virtual const UPhysicsAsset* GetPhysicsAssetForModel(int32 ModelIndex) const
	PURE_VIRTUAL(UChaosClothAssetBase::GetPhysicsAssetForModel, return nullptr;);

	/** Return the asset GUID used to match the render sections for this asset model. */
	virtual FGuid GetAssetGuid(int32 ModelIndex) const
	PURE_VIRTUAL(UChaosClothAssetBase::GetAssetGuid, return FGuid(););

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
	virtual const FDataflowInstance& GetDataflowInstance() const override;
	virtual FDataflowInstance& GetDataflowInstance() override;
	//~ End IDataflowInstanceInterface interface

	//~ Begin UObject interface
	virtual void BeginDestroy() override;
	virtual bool IsReadyForFinishDestroy() override;
	virtual void Serialize(FArchive& Ar) override;
	virtual void PostLoad() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	//~ End UObject interface

	//~ Begin USkinnedAsset interface
	virtual FReferenceSkeleton& GetRefSkeleton() override;
	virtual const FReferenceSkeleton& GetRefSkeleton() const override;
	virtual FSkeletalMeshLODInfo* GetLODInfo(int32 Index);
	virtual const FSkeletalMeshLODInfo* GetLODInfo(int32 Index) const;
	UFUNCTION(BlueprintGetter)
	virtual class UPhysicsAsset* GetShadowPhysicsAsset() const override
	{
		return ShadowPhysicsAsset;
	}
	virtual FMatrix GetComposedRefPoseMatrix(FName BoneName) const override
	{
		return FMatrix::Identity;
	}
	virtual FMatrix GetComposedRefPoseMatrix(int32 BoneIndex) const override
	{
		return FMatrix::Identity;
	}
	virtual const FMeshUVChannelInfo* GetUVChannelData(int32 MaterialIndex) const override;
	virtual bool GetSupportRayTracing() const override
	{
		return bSupportRayTracing;
	}
	virtual int32 GetRayTracingMinLOD() const override
	{
		return RayTracingMinLOD;
	}
	virtual TArray<FMatrix44f>& GetRefBasesInvMatrix() override
	{
		return RefBasesInvMatrix;
	}
	virtual const TArray<FMatrix44f>& GetRefBasesInvMatrix() const override
	{
		return RefBasesInvMatrix;
	}
	virtual TArray<FSkeletalMeshLODInfo>& GetLODInfoArray() override
	{
		return LODInfo;
	}
	virtual const TArray<FSkeletalMeshLODInfo>& GetLODInfoArray() const override
	{
		return LODInfo;
	}
	virtual FSkeletalMeshRenderData* GetResourceForRendering() const override;
	virtual int32 GetDefaultMinLod() const
	{
		return 0;
	}
	virtual const FPerPlatformInt& GetMinLod() const override
	{
		return MinLod;
	}
	virtual TArray<FSkeletalMaterial>& GetMaterials() override
	{
		return Materials;
	}
	virtual const TArray<FSkeletalMaterial>& GetMaterials() const override
	{
		return Materials;
	}
	virtual bool IsMaterialUsed(int32 MaterialIndex) const override
	{
		return Materials.IsValidIndex(MaterialIndex);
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
	virtual UMeshDeformerCollection* GetTargetMeshDeformers() const override
	{
		return nullptr;
	}
	virtual bool HasHalfEdgeBuffer(int32 LODIndex) const override
	{
		return false;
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
	virtual const FPerPlatformBool& GetDisableBelowMinLodStripping() const override
	{
		return DisableBelowMinLodStripping;
	}
	virtual bool IsMinLodQualityLevelEnable() const override;

#if WITH_EDITOR
	virtual bool GetEnableLODStreaming(const class ITargetPlatform* TargetPlatform) const override
	{
		return false;
	}
	virtual int32 GetMaxNumStreamedLODs(const class ITargetPlatform* TargetPlatform) const override
	{
		return 0;
	}
	virtual int32 GetMaxNumOptionalLODs(const ITargetPlatform* TargetPlatform) const override
	{
		return 0;
	}
#endif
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
	void SetDataflow(UDataflow* InDataflow);

	/** Return the Dataflow graph asset associated to this asset if any. */
	UDataflow* GetDataflow();

	/** Return the Dataflow graph asset associated to this asset if any, const version. */
	const UDataflow* GetDataflow() const;

#if WITH_EDITORONLY_DATA
	void SetPreviewSceneSkeletalMesh(class USkeletalMesh* Mesh);
	class USkeletalMesh* GetPreviewSceneSkeletalMesh() const;

	void SetPreviewSceneAnimation(class UAnimationAsset* Animation);
	class UAnimationAsset* GetPreviewSceneAnimation() const;
#endif

	void SetHasVertexColors(bool InbHasVertexColors);

#if WITH_EDITOR
	/**
	 * Export the graphical representation of this asset to a SkeletalMesh asset.
	 * Includes skinning, but excludes all clothing simulation data since it isn't compatible with the Cloth Asset.
	 * @param SkeletalMesh The empty skeletal mesh asset to be written to.
	 * @return Whether the initialization of the skeletal mesh has succeeded or not.
	 */
	bool ExportToSkeletalMesh(USkeletalMesh& SkeletalMesh) const;
#endif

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

	/** Pre-calculate refpose-to-local transforms. */
	void CalculateInvRefMatrices();

	UE_DEPRECATED(5.6, "This property isn't deprecated, but the proper getter and setter should be used instead in oreder to preserve correct behavior.")
	UPROPERTY(EditAnywhere, Category = "Dataflow")
	FDataflowInstance DataflowInstance;

	/** List of materials for this cloth asset. Set by the Dataflow evaluation. */
	UPROPERTY(EditAnywhere, Category = Materials, Meta = (EditCondition = "!bHasDataflowAsset"))
	TArray<FSkeletalMaterial> Materials;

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

	/**
	 * Physics asset whose shapes will be used for shadowing when components have bCastCharacterCapsuleDirectShadow or bCastCharacterCapsuleIndirectShadow enabled.
	 * Only spheres and sphyl shapes in the physics asset can be supported.  The more shapes used, the higher the cost of the capsule shadows will be.
	 */
	UPROPERTY(EditAnywhere, AssetRegistrySearchable, BlueprintGetter = GetShadowPhysicsAsset, Category = Lighting)
	TObjectPtr<class UPhysicsAsset> ShadowPhysicsAsset;

	/** Default translucent material to blend on top of this mesh. Mesh will be rendered twice - once with a base material and once with overlay material */
	UE_DEPRECATED(5.6, "This must be protected for async build, always use the accessors even internally.")
	UPROPERTY(EditAnywhere, Category = Rendering)
	TObjectPtr<class UMaterialInterface> OverlayMaterial;

	/** Default max draw distance for overlay material. A distance of 0 indicates that overlay will be culled using primitive max distance. */
	UE_DEPRECATED(5.6, "This must be protected for async build, always use the accessors even internally.")
	UPROPERTY(EditAnywhere, Category = Rendering)
	float OverlayMaterialMaxDrawDistance;

	UE_DEPRECATED(5.6, "This must be protected for async build, always use the accessors even internally.")
	UPROPERTY()
	uint8 bHasVertexColors : 1 = false;

	/** Reference skeleton created from the provided skeleton asset. */
	UE_DEPRECATED(5.4, "This must be protected for async build, always use the accessors even internally.")
	FReferenceSkeleton RefSkeleton;

#if WITH_EDITORONLY_DATA
	/** Property used in various edit conditions to enable property changes when this asset has no Dataflow asset. */
	UPROPERTY(Transient)
	bool bHasDataflowAsset = false;
#endif

	/** Bounds for this asset. */
	UPROPERTY()
	FBoxSphereBounds Bounds;

	/** A fence which is used to keep track of the rendering thread releasing the static mesh resources. */
	FRenderCommandFence ReleaseResourcesFence;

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
	TSoftObjectPtr<class USkeletalMesh> PreviewSceneSkeletalMesh;

	/** Optional animation attached to PreviewSceneSkeletalMesh in the Preview Scene in the Cloth Editor */
	UPROPERTY(DuplicateTransient, AssetRegistrySearchable)
	TSoftObjectPtr<class UAnimationAsset> PreviewSceneAnimation;
#endif

	/** Rendering data. */
	TUniquePtr<FSkeletalMeshRenderData> SkeletalMeshRenderData;

	/** Reference skeleton precomputed bases. */
	TArray<FMatrix44f> RefBasesInvMatrix;

	/** Mesh-space ref pose, where parent matrices are applied to ref pose matrices. */
	TArray<FMatrix> CachedComposedRefPoseMatrices;
};
