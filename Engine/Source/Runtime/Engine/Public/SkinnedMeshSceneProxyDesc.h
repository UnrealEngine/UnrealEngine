// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PrimitiveSceneProxyDesc.h"
#include "ClothingSystemRuntimeTypes.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/SkinnedAsset.h"

#include "Components/ExternalMorphSet.h"

class USkinnedAsset;
class UPhysicsAsset;
class UMaterialInterface;
class FSkeletalMeshObject;
struct FSkelMeshComponentLODInfo;
class UMeshDeformerInstance;
struct FMeshDeformerInstanceSet;

struct ENGINE_API FSkinnedMeshSceneProxyDesc : public FPrimitiveSceneProxyDesc
{
	static FSkeletalMeshObject* CreateMeshObject(const FSkinnedMeshSceneProxyDesc& Desc);

	FSkinnedMeshSceneProxyDesc() = default;
	FSkinnedMeshSceneProxyDesc(const USkinnedMeshComponent* Component);
	void InitializeFrom(const USkinnedMeshComponent*);
	USkinnedAsset* GetSkinnedAsset() const;
	UPhysicsAsset* GetPhysicsAsset() const;
	bool ShouldDrawDebugSkeleton() const;
	const TOptional<FLinearColor>& GetDebugDrawColor() const;
	void GetPreSkinnedLocalBounds(FBoxSphereBounds& OutBounds) const;
	UMaterialInterface* GetMaterial(int32 MaterialIndex) const;
	int32 GetBoneIndex( FName BoneName ) const;

	FMaterialRelevance GetMaterialRelevance(ERHIFeatureLevel::Type InFeatureLevel) const;
	float GetOverlayMaterialMaxDrawDistance() const;
	UMaterialInterface* GetOverlayMaterial() const;

	virtual void GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials = false) const override;

	FORCEINLINE FVector GetComponentScale() const { return ComponentScale; }
	FORCEINLINE int32 GetPredictedLODLevel() const { return PredictedLODLevel; }
	FORCEINLINE float GetMaxDistanceFactor() const { return MaxDistanceFactor; }

	FORCEINLINE void SetLODInfo(TArrayView<const FSkelMeshComponentLODInfo> InLODInfo) { LODInfo = InLODInfo; }

	FORCEINLINE bool ShouldCPUSkin() const { return bCPUSkinning; }
	bool ShouldNaniteSkin() const;
	bool HasValidNaniteData() const;
	bool IsSkinCacheAllowed(int32 LodIdx) const;
	UMeshDeformerInstance* GetMeshDeformerInstance() const;

	UMeshDeformerInstance* GetMeshDeformerInstanceForLOD(int32 LODIndex) const;


	TOptional<FLinearColor> DebugDrawColor;
	FMaterialRelevance MaterialRelevance{};
	TArrayView<const FSkelMeshComponentLODInfo> LODInfo;
	
	FSkeletalMeshObject* MeshObject = nullptr;
	FSkeletalMeshObject* PreviousMeshObject = nullptr;
	
	USkinnedAsset* SkinnedAsset = nullptr;
	UPhysicsAsset* PhysicsAsset = nullptr;
	UMaterialInterface* OverlayMaterial = nullptr;
	const FMeshDeformerInstanceSet* MeshDeformerInstances = nullptr;
	TArrayView<const TObjectPtr<UMaterialInterface>> OverrideMaterials;
	TArrayView<const ESkinCacheUsage> SkinCacheUsage{};
	int32 PredictedLODLevel = 0;
	float MaxDistanceFactor = 1.0f;

	/* SkeletalMesh Archetype Data Begin */
	FVector ComponentScale = FVector::OneVector;
	float StreamingDistanceMultiplier = 1.0f;
	float CapsuleIndirectShadowMinVisibility = 0.0f;
	float OverlayMaterialMaxDrawDistance = 0.0f;

	uint8 bForceWireframe : 1 = false;
	uint8 bCanHighlightSelectedSections : 1 = false;
	uint8 bRenderStatic : 1 = false;
	uint8 bPerBoneMotionBlur : 1 = false;
	uint8 bCastCapsuleDirectShadow : 1 = false;
	uint8 bCastCapsuleIndirectShadow : 1 = false;
	uint8 bDrawDebugSkeleton : 1 = false;
	uint8 bCPUSkinning : 1 = false;
#if WITH_EDITORONLY_DATA
	uint8 bClothPainting : 1 = false;
#endif

	/* SkeletalMesh Archetype Data End */

#if WITH_EDITORONLY_DATA
	int32 GetSectionPreview() const { return SectionIndexPreview;  }
	int32 GetMaterialPreview() const { return MaterialIndexPreview; }
	int32 GetSelectedEditorSection() const { return SelectedEditorSection; }
	int32 GetSelectedEditorMaterial() const { return SelectedEditorMaterial; }
private:
	int32 SectionIndexPreview = INDEX_NONE;
	int32 MaterialIndexPreview = INDEX_NONE;
	int32 SelectedEditorSection = INDEX_NONE;
	int32 SelectedEditorMaterial = INDEX_NONE;
#endif // WITH_EDITORONLY_DATA
};

using FExternalMorphSets = TMap<int32, TSharedPtr<FExternalMorphSet>>;

struct ENGINE_API FSkinnedMeshSceneProxyDynamicData
{
	FSkinnedMeshSceneProxyDynamicData(const USkinnedMeshComponent* SkinnedMeshComponent);
	FSkinnedMeshSceneProxyDynamicData(const USkinnedMeshComponent* SkinnedMeshComponent, const USkinnedMeshComponent* InLeaderPoseComponent);
	FSkinnedMeshSceneProxyDynamicData();
	const FExternalMorphSets& GetExternalMorphSets(uint32 InLODIndex) const;
	bool IsSkinCacheAllowed(int32 LodIdx, const USkinnedAsset* InSkinnedAsset) const;
	int32 GetMeshDeformerMaxLOD() const;
	UMeshDeformerInstance* GetMeshDeformerInstanceForLOD(int32 LODIndex) const;

	FORCEINLINE const FName& GetFName() const { return Name; }
	
	FORCEINLINE const IClothSimulationDataProvider* GetClothSimulationDataProvider() const { return ClothSimulDataProvider; }
	FORCEINLINE const TArrayView<const FTransform>& GetComponentSpaceTransforms() const { return ComponentSpaceTransforms; }
	FORCEINLINE const TArrayView<const FTransform>& GetPreviousComponentTransformsArray() const { return PreviousComponentSpaceTransforms; }
	FORCEINLINE const TArrayView<const uint8>& GetBoneVisibilityStates() const { return BoneVisibilityStates; }
	FORCEINLINE const TArrayView<const uint8>& GetPreviousBoneVisibilityStates() const { return PreviousBoneVisibilityStates; }
	
	FORCEINLINE FTransform GetComponentTransform() const { return ComponentWorldTransform; }
	FORCEINLINE const TSharedPtr<FSkelMeshRefPoseOverride>& GetRefPoseOverride() const { return RefPoseOverride; }
	FORCEINLINE const TArrayView<const int32>& GetLeaderBoneMap() const { return LeaderBoneMap; }
	
	FORCEINLINE uint32 GetBoneTransformRevisionNumber() const { return CurrentBoneTransformRevisionNumber; }
	FORCEINLINE uint32 GetPreviousBoneTransformRevisionNumber() const { return PreviousBoneTransformRevisionNumber; }
	FORCEINLINE uint32 GetCurrentBoneTransformFrame() const { return CurrentBoneTransformFrame; }
	FORCEINLINE int32 GetNumLODs() const { return static_cast<uint32>(NumLODs); }
	FORCEINLINE bool HasLeaderPoseComponent() const { return bHasLeaderPoseComponent; }
	FORCEINLINE bool HasMeshDeformerInstance() const { return bHasMeshDeformerInstance; }
	FORCEINLINE bool IsRenderStateRecreating() const { return bRenderStateRecreating; }

	FName Name = NAME_None;
	const IClothSimulationDataProvider* ClothSimulDataProvider = nullptr;
	const FMeshDeformerInstanceSet* MeshDeformerInstances = nullptr;
	TSharedPtr<FSkelMeshRefPoseOverride> RefPoseOverride = nullptr;
	TArrayView<const FExternalMorphSets> ExternalMorphSets{};
	TArrayView<const FTransform> ComponentSpaceTransforms{}; 
	TArrayView<const FTransform> PreviousComponentSpaceTransforms{}; 
	TArrayView<const uint8> BoneVisibilityStates{};
	TArrayView<const uint8> PreviousBoneVisibilityStates{};

	TArrayView<const int32> LeaderBoneMap{};
	TArrayView<const ESkinCacheUsage> SkinCacheUsage{};

	FTransform ComponentWorldTransform = FTransform::Identity;
	uint32 CurrentBoneTransformRevisionNumber = INDEX_NONE;
	uint32 PreviousBoneTransformRevisionNumber = INDEX_NONE;
	uint32 CurrentBoneTransformFrame = INDEX_NONE;
	uint16 NumLODs = INDEX_NONE;

	uint8 bHasLeaderPoseComponent : 1 = false;
	uint8 bHasMeshDeformerInstance : 1 = false;
	uint8 bRenderStateRecreating : 1 = false;
};