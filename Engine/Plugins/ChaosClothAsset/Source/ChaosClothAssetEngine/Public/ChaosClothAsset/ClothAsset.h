// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ChaosClothAsset/ClothAssetBase.h"
#include "ReferenceSkeleton.h"
#include "RenderCommandFence.h"
#include "PerQualityLevelProperties.h"
#include "ClothAsset.generated.h"

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_5_5
namespace Dataflow = UE::Dataflow;
#else
namespace UE_DEPRECATED(5.5, "Use UE::Dataflow instead.") Dataflow {}
#endif

class FSkeletalMeshModel;
struct FSkeletalMeshLODInfo;
struct FChaosClothAssetLodTransitionDataCache;
class UAnimationAsset;

UENUM()
enum class EClothAssetAsyncProperties : uint64
{
	None = 0,
	RenderData UE_DEPRECATED(5.6, "Use EChaosClothAssetBaseAsyncProperties::RenderData instead.") = 1 << 0,
	ThumbnailInfo = 1 << 1,
	ImportedModel = 1 << 2,
	ClothCollection = 1 << 3,
	RefSkeleton UE_DEPRECATED(5.6, "Use EChaosClothAssetBaseAsyncProperties::RefSkeleton instead.") = 1 << 4,
	All = MAX_uint32  // Max is uint32 as we need some space for the UChaosClothAssetBase ones
};
ENUM_CLASS_FLAGS(EClothAssetAsyncProperties);

/**
 * Cloth asset for pattern based simulation.
 */
UCLASS(hidecategories = Object, BlueprintType)
class CHAOSCLOTHASSETENGINE_API UChaosClothAsset : public UChaosClothAssetBase
{
	GENERATED_BODY()
public:
	UChaosClothAsset(const FObjectInitializer& ObjectInitializer);
	UChaosClothAsset(FVTableHelper& Helper);  // This is declared so we can use TUniquePtr<FClothSimulationModel> with just a forward declare of that class
	virtual ~UChaosClothAsset() override;

	//~ Begin UObject interface
	virtual void Serialize(FArchive& Ar) override;
	virtual void PostLoad() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;
	//~ End UObject interface

	//~ Begin USkinnedAsset interface
	UFUNCTION(BlueprintGetter)
	virtual class UPhysicsAsset* GetShadowPhysicsAsset() const override			{ return ShadowPhysicsAsset; }
	virtual FMatrix GetComposedRefPoseMatrix(FName InBoneName) const override;
	virtual FMatrix GetComposedRefPoseMatrix(int32 InBoneIndex) const override	{ return CachedComposedRefPoseMatrices[InBoneIndex]; }
	virtual const FMeshUVChannelInfo* GetUVChannelData(int32 MaterialIndex) const override;
	virtual bool GetSupportRayTracing() const override							{ return bSupportRayTracing; }
	virtual int32 GetRayTracingMinLOD() const override							{ return RayTracingMinLOD; }
	virtual TArray<FMatrix44f>& GetRefBasesInvMatrix() override					{ return RefBasesInvMatrix; }
	virtual const TArray<FMatrix44f>& GetRefBasesInvMatrix() const override		{ return RefBasesInvMatrix; }
	virtual UPhysicsAsset* GetPhysicsAsset() const								{ return PhysicsAsset; }
	virtual TArray<FSkeletalMaterial>& GetMaterials() override					{ return Materials; }
	virtual const TArray<FSkeletalMaterial>& GetMaterials() const override		{ return Materials; }
	virtual bool IsMaterialUsed(int32 MaterialIndex) const override				{ return true; }
	virtual USkeleton* GetSkeleton() override									{ return Skeleton; }  // Note: The USkeleton isn't a reliable source of reference skeleton
	virtual const USkeleton* GetSkeleton() const override						{ return Skeleton; }
	virtual void SetSkeleton(USkeleton* InSkeleton) override					{ Skeleton = InSkeleton; }

#if WITH_EDITOR
	/* Build a LOD model for the targeted platform. */
	virtual void BuildLODModel(const ITargetPlatform* TargetPlatform, int32 LODIndex) override;
	virtual FString BuildDerivedDataKey(const ITargetPlatform* TargetPlatform) override;
	virtual bool IsInitialBuildDone() const override;
	virtual bool GetEnableLODStreaming(const class ITargetPlatform* TargetPlatform) const override	{ return false; }
	virtual int32 GetMaxNumStreamedLODs(const class ITargetPlatform* TargetPlatform) const override	{ return 0; }
	virtual int32 GetMaxNumOptionalLODs(const ITargetPlatform* TargetPlatform) const override { return 0; }
#endif
#if WITH_EDITORONLY_DATA
	virtual FSkeletalMeshModel* GetImportedModel() const override
	{
		WaitUntilAsyncPropertyReleased(EClothAssetAsyncProperties::ImportedModel);
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return MeshModel.Get();
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
#endif
	//~ End USkinnedAsset interface

	/** Return the enclosed Cloth Collection object. */
	TArray<TSharedRef<FManagedArrayCollection>>& GetClothCollections() 
	{
		WaitUntilAsyncPropertyReleased(EClothAssetAsyncProperties::ClothCollection);
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return ClothCollections;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	/** Return the enclosed Cloth Collection object, const version. */
	const TArray<TSharedRef<const FManagedArrayCollection>>& GetClothCollections() const 
	{
		WaitUntilAsyncPropertyReleased(EClothAssetAsyncProperties::ClothCollection, ESkinnedAssetAsyncPropertyLockType::ReadOnly);
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return reinterpret_cast<const TArray<TSharedRef<const FManagedArrayCollection>>&>(ClothCollections);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	/** Build this asset static render and simulation data. This needs to be done every time the asset has changed. */
	void Build(TArray<FChaosClothAssetLodTransitionDataCache>* InOutTransitionCache = nullptr);

	/**
	 * Copy the draped simulation mesh patterns into the render mesh data.
	 * This is useful to visualize the simulation mesh, or when the simulation mesh can be used for both simulation and rendering.
	 * @param Material The material used to render. If none is specified the default debug cloth material will be used.
	 */
	void CopySimMeshToRenderMesh(UMaterialInterface* Material = nullptr);

	/** Set the physics asset for this cloth. */
	void SetPhysicsAsset(UPhysicsAsset* InPhysicsAsset);

	/**
	 * Set the skeleton asset using the LOD0 reference skeleton of the skeletal mesh specified in the cloth collection, or set a default reference skeleton if there isn't any.
	 * @param bRebuildModels Whether to rebuild the simulation and rendering models (editor builds only).
	 */
	void UpdateSkeletonFromCollection(bool bRebuildModels);

	/**
	 * Set the specified reference skeleton for this cloth, and rebuild the models.
	 * Use nullptr to set to a default single bone root reference skeleton.
	 * @param bRebuildModels Whether to rebuild the mesh static models. This is always required, but could be skipped if done soon after.
	 * @param bRebindMeshes Bindings could be invalid after a change of reference skeleton, use this option to clear the existing binding and bind the sim and render meshes to the root bone.
	 */
	void SetReferenceSkeleton(const FReferenceSkeleton* ReferenceSkeleton, bool bRebuildModels, bool bRebindMeshes = true);

	UE_DEPRECATED(5.6, "No longer used.")
	static void OnLodStrippingQualityLevelChanged(IConsoleVariable* /*Variable*/) {}

	/**
	 * Set the name of the Dataflow terminal node for this cloth asset.
	 * @param InDataflowTerminal The new name of the Dataflow terminal node.
	 */
	UE_DEPRECATED(5.6, "Function will be removed as the DataflowTerminal shouldn't be set by name/string.")
	void SetDataflowTerminal(const FString& InDataflowTerminal) 
	{ 
		DataflowInstance.SetDataflowTerminal(FName(*InDataflowTerminal));
	}

	/** Return the Dataflow graph asset associated to this cloth asset if any. */
	UE_DEPRECATED(5.6, "Use GetDataflowInstance() instead")
	FString GetDataflowTerminal() const 
	{
		return DataflowInstance.GetDataflowTerminal().ToString();
	}

	//~ Begin UChaosClothAssetBase interface
	/** Return the cloth simulation ready LOD model data. */
	virtual TSharedPtr<const FChaosClothSimulationModel> GetClothSimulationModel(int32 /*ModelIndex*/ = 0) const override
	{
		return ClothSimulationModel;
	}
	virtual bool HasValidClothSimulationModels() const override;
	virtual int32 GetNumClothSimulationModels() const override
	{
		return 1;
	}
	virtual FName GetClothSimulationModelName(int32 /*ModelIndex*/) const override
	{
		return GetFName();
	}
	virtual const TArray<TSharedRef<FManagedArrayCollection>>& GetCollections(int32 /*ModelIndex*/) const override;
	virtual const UPhysicsAsset* GetPhysicsAssetForModel(int32 /*ModelIndex*/) const override
	{
		return PhysicsAsset;
	}
#if WITH_EDITOR
	/** Load render data from DDC if the data is cached, otherwise generate render data and save into DDC */
	virtual void CacheDerivedData(FSkinnedAssetCompilationContext* Context) override;
#endif

	virtual void SetReferenceSkeleton(const FReferenceSkeleton* ReferenceSkeleton) override
	{
		SetReferenceSkeleton(ReferenceSkeleton, true, true);
	}

	//~ End UChaosClothAssetBase interface

private:
#if WITH_EDITORONLY_DATA
	/** Dataflow asset. */
	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Dataflow Asset is now stored in DataflowInstance"))
	TObjectPtr<UDataflow> DataflowAsset_DEPRECATED;

	/** Dataflow Asset terminal node. */
	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Dataflow terminal name is now stored in DataflowInstance"))
	FString DataflowTerminal_DEPRECATED = "ClothAssetTerminal";
#endif  // WITH_EDITORONLY_DATA

	//~ Begin USkinnedAsset interface
	/** Initial step for the Post Load process - Can't be done in parallel. */
	virtual void BeginPostLoadInternal(FSkinnedAssetPostLoadContext& Context) override;
	/** Thread-safe part of the Post Load */
	virtual void ExecutePostLoadInternal(FSkinnedAssetPostLoadContext& Context) override;
	/** Complete the postload process - Can't be done in parallel. */
	virtual void FinishPostLoadInternal(FSkinnedAssetPostLoadContext& Context) override;
	/** Convert async property from enum value to string. */
	virtual FString GetAsyncPropertyName(uint64 Property) const override;
	//~ End USkinnedAsset interface

	/** Pre-calculate refpose-to-local transforms. */
	void CalculateInvRefMatrices();

	/** Re-calculate the bounds for this asset. */
	void CalculateBounds();

#if WITH_EDITOR
	/** Build the SkeletalMeshLODModel for this asset. */
	void BuildMeshModel();
#endif

	/** Build the clothing simulation meshes from the Cloth Collection. */
	void BuildClothSimulationModel(TArray<FChaosClothAssetLodTransitionDataCache>* InOutTransitionCache = nullptr);

	/** List of materials for this cloth asset. Set by the Dataflow evaluation. */
	UPROPERTY(EditAnywhere, Category = Materials, Meta = (EditCondition = "DataflowAsset == nullptr"))
	TArray<FSkeletalMaterial> Materials;

	/**
	 * Skeleton asset used at creation time.
	 * This is of limited use since this USkeleton's reference skeleton might not necessarily match the one created for this asset.
	 * Set by the Dataflow evaluation.
	 */
	UPROPERTY(EditAnywhere, Setter = SetSkeleton, Category = Skeleton, Meta = (EditCondition = "DataflowAsset == nullptr"))
	TObjectPtr<USkeleton> Skeleton;

	/** Physics asset used for collision. Set by the Dataflow evaluation. */
	UPROPERTY(EditAnywhere, Category = Collision, Meta = (EditCondition = "DataflowAsset == nullptr"))
	TObjectPtr<UPhysicsAsset> PhysicsAsset;

	/** Whether to blend positions between the skinned/simulated transitions of the cloth render mesh. Only used when not overriden in Dataflow by the ProxyDefomer node. */
	UE_DEPRECATED(5.4, "Superseded by the ProxyDefomer node.")
	UPROPERTY()
	bool bSmoothTransition_DEPRECATED = true;

	/** Whether to use multiple triangle influences on the proxy wrap deformer to help smoothe deformations. Only used when not overriden in Dataflow by the ProxyDefomer node. */
	UE_DEPRECATED(5.4, "Superseded by the ProxyDefomer node.")
	UPROPERTY()
	bool bUseMultipleInfluences_DEPRECATED = false;

	/** The radius from which to get the multiple triangle influences from the simulated proxy mesh. Only used when not overriden in Dataflow with the ProxyDefomer node. */
	UE_DEPRECATED(5.4, "Superseded by the ProxyDefomer node.")
	UPROPERTY()
	float SkinningKernelRadius_DEPRECATED = 30.f;

	/**
	 * Physics asset whose shapes will be used for shadowing when components have bCastCharacterCapsuleDirectShadow or bCastCharacterCapsuleIndirectShadow enabled.
	 * Only spheres and sphyl shapes in the physics asset can be supported.  The more shapes used, the higher the cost of the capsule shadows will be.
	 */
	UPROPERTY(EditAnywhere, AssetRegistrySearchable, BlueprintGetter = GetShadowPhysicsAsset, Category = Lighting)
	TObjectPtr<class UPhysicsAsset> ShadowPhysicsAsset;

	/** A unique identifier as used by the section rendering code. */
	UPROPERTY()
	FGuid AssetGuid;

	/** Mesh-space ref pose, where parent matrices are applied to ref pose matrices. */
	TArray<FMatrix> CachedComposedRefPoseMatrices;

	/** Cloth Collection containing this asset data. One per LOD. */
	UE_DEPRECATED(5.4, "This must be protected for async build, always use the accessors even internally.")
	TArray<TSharedRef<FManagedArrayCollection>> ClothCollections;

	/** Reference skeleton precomputed bases. */
	TArray<FMatrix44f> RefBasesInvMatrix;

#if WITH_EDITORONLY_DATA
	/** Source mesh geometry information (not used at runtime). */
	UE_DEPRECATED(5.4, "This must be protected for async build, always use the accessors even internally.")
	TSharedPtr<FSkeletalMeshModel> MeshModel;
#endif

	/** Simulation mesh Lods as fed to the solver for constraints creation. Ownership gets transferred to the proxy when it is changed during a simulation. */
	TSharedPtr<FChaosClothSimulationModel> ClothSimulationModel;

#if WITH_EDITOR
	struct FBuilder;
#endif
};
