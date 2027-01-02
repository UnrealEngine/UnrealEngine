// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetExtension.h"

#include "SkeletalMeshExtension.generated.h"

/** Gives skeletal meshes the functions of FSkinnedAssetExtension from Engine's objects: the skeleton, body setup and mesh deformers of FSkeletalMeshEngineData. */
UPARTIAL(USkeletalMesh)
struct FSkeletalMeshExtension : public FSkinnedAssetExtension
{
	GENERATED_BODY()

#if WITH_EDITOR
	virtual TOptional<FSkinnedAssetBuildSettings> GetBuildSettings(const ITargetPlatform& TargetPlatform) const override;
#endif
	virtual void AddPreloadDependencies(TArray<UObject*>& OutDeps) override;
	virtual void SerializeEnd(FArchive& Ar) override;
	virtual void UpdateReferenceSkeleton() override;
	virtual void OnReferenceSkeletonChanged() override;
	virtual bool NeedsHalfEdgeBuffer() const override;
	virtual void ApplyDefaultSkinWeightProfile(int32 LODIndex, FSkinWeightProfilesData& ProfilesData) override;
};
