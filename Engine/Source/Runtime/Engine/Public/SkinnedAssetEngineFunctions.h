// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BoneIndices.h"
#include "Containers/Array.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAsset.h"
#include "Math/MathFwd.h"
#include "PSOPrecacheFwd.h"
#include "RHIFeatureLevel.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "SkinnedAssetEngineFunctions.generated.h"

#define UE_API ENGINE_API

class ITargetPlatform;
class UMeshDeformer;
class UMeshDeformerCollection;
class UPhysicsAsset;
class USkeletalMeshSocket;
class USkeleton;
class USkinnedMeshComponent;
struct FSkinnedAssetBuildSettings;

/**
 * The Engine objects of a skinned asset, for code that has a USkinnedAsset and not its type: the skeleton, the physics assets, the sockets
 * and the mesh deformers. An asset type that has them overrides these functions in a partial of its class that derives from this one,
 * which is constructed in place of this one. The functions here are for the types that have none.
 *
 * Code that has a USkeletalMesh uses FSkeletalMeshEngineData for these, which has the data and needs no virtual call.
 *
 * The functions that aren't virtual work for every asset type: the pose of its bones and sockets, and the PSO precaching of its materials.
 */
UPARTIAL(USkinnedAsset)
struct FSkinnedAssetEngineFunctions
{
	GENERATED_BODY()

	UE_API virtual ~FSkinnedAssetEngineFunctions();

	UE_API virtual USkeleton* GetSkeleton();
	UE_API virtual const USkeleton* GetSkeleton() const;
	UE_API virtual void SetSkeleton(USkeleton* InSkeleton);

	/** The physics asset for collision, ragdoll and bounds. */
	UE_API virtual UPhysicsAsset* GetPhysicsAsset() const;

	/** The physics asset whose shapes capsule shadows use. */
	UE_API virtual UPhysicsAsset* GetShadowPhysicsAsset() const;

	/** The sockets of the asset, and those of its skeleton that it doesn't have a socket of the same name for. */
	UE_API virtual TArray<USkeletalMeshSocket*> GetActiveSocketList() const;

	/** The first socket with the name, of the asset or else of its skeleton. Null for NAME_None. */
	UFUNCTION(BlueprintCallable, Category = "Animation")
	UE_API virtual USkeletalMeshSocket* FindSocket(FName InSocketName) const;

	/**
	 * FindSocket that also returns the socket's local transform, the index of its bone in the asset's reference skeleton and its index
	 * among the sockets of the asset followed by those of the skeleton. They are the identity and INDEX_NONE without a socket.
	 */
	UFUNCTION(BlueprintCallable, Category = "Animation")
	UE_API virtual USkeletalMeshSocket* FindSocketInfo(FName InSocketName, FTransform& OutTransform, int32& OutBoneIndex, int32& OutIndex) const;

	/** The deformer that components use unless they have their own. */
	UE_API virtual UMeshDeformer* GetDefaultMeshDeformer() const;

	/** More deformers that components may use at runtime, so that the cook adds the data they need. */
	UE_API virtual UMeshDeformerCollection* GetTargetMeshDeformers() const;

	/** Precaches the PSOs of the asset's materials. Derived partials inherit it, one with a PostLoad of its own has to call this one. */
	UE_API void PostLoad();

	/** The reference pose of a bone or else of a socket, in component space. The identity if the asset has neither. */
	UE_API FMatrix GetComposedRefPoseMatrix(FName InBoneName) const;

	/**
	 * Computes the component space transforms of the required bones from the transforms relative to their parents.
	 * The required bones are sorted, so that each one comes after its parent, and the first is the root.
	 */
	UE_API void FillComponentSpaceTransforms(const TArray<FTransform>& InBoneSpaceTransforms, const TArray<FBoneIndexType>& InFillComponentSpaceTransformsRequiredBones, TArray<FTransform>& OutComponentSpaceTransforms) const;

	/**
	 * Adds the vertex factories that each material of the LODs from MinLODIndex on can be drawn with, for PSO precaching.
	 * The component is the one that draws the asset, or null if it isn't known. The asset must have render data.
	 */
	UE_API void GetVertexFactoryTypesPerMaterialIndex(FPSOPrecacheVertexFactoryDataPerMaterialIndexList& OutList, USkinnedMeshComponent* SkinnedMeshComponent, int32 MinLODIndex, bool bCPUSkin, ERHIFeatureLevel::Type FeatureLevel);

#if WITH_EDITOR
	/** The settings for the derived data key of every skinned asset on a platform, from the renderer settings and the skin cache. */
	UE_API static FSkinnedAssetBuildSettings MakeBuildSettings(const ITargetPlatform& TargetPlatform);
#endif
};

/** Gives skeletal meshes the functions above, from their FSkeletalMeshEngineData. */
UPARTIAL(USkeletalMesh)
struct FSkeletalMeshEngineFunctions : public FSkinnedAssetEngineFunctions
{
	GENERATED_BODY()

	virtual USkeleton* GetSkeleton() override;
	virtual const USkeleton* GetSkeleton() const override;
	virtual void SetSkeleton(USkeleton* InSkeleton) override;
	virtual UPhysicsAsset* GetPhysicsAsset() const override;
	virtual UPhysicsAsset* GetShadowPhysicsAsset() const override;
	virtual TArray<USkeletalMeshSocket*> GetActiveSocketList() const override;
	virtual USkeletalMeshSocket* FindSocket(FName InSocketName) const override;
	virtual USkeletalMeshSocket* FindSocketInfo(FName InSocketName, FTransform& OutTransform, int32& OutBoneIndex, int32& OutIndex) const override;
	virtual UMeshDeformer* GetDefaultMeshDeformer() const override;
	virtual UMeshDeformerCollection* GetTargetMeshDeformers() const override;
};

#undef UE_API
