// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletalMeshExtension.h"

#include "Animation/MeshDeformer.h"
#include "Animation/MeshDeformerCollection.h"
#include "Animation/Skeleton.h"
#include "PhysicsEngine/BodySetup.h"
#include "Rendering/SkeletalMeshHalfEdgeBufferAccessor.h"
#include "Rendering/SkinWeightProfileDefaults.h"
#include "SkeletalMeshEngineData.h"
#include "SkinnedAssetEngineFunctions.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SkeletalMeshExtension)

#if WITH_EDITOR

TOptional<FSkinnedAssetBuildSettings> FSkeletalMeshExtension::GetBuildSettings(const ITargetPlatform& TargetPlatform) const
{
	return FSkinnedAssetEngineFunctions::MakeBuildSettings(TargetPlatform);
}

#endif // WITH_EDITOR

void FSkeletalMeshExtension::AddPreloadDependencies(TArray<UObject*>& OutDeps)
{
	OutDeps.Add(GetOwner().GetPartial<FSkeletalMeshEngineData>().GetSkeleton());
}

void FSkeletalMeshExtension::SerializeEnd(FArchive& Ar)
{
	FSkeletalMeshEngineData& EngineData = GetOwner().GetPartial<FSkeletalMeshEngineData>();
	if (EngineData.GetEnablePerPolyCollision())
	{
		UBodySetup* BodySetup = EngineData.GetBodySetup();
		Ar << BodySetup;
		EngineData.SetBodySetup(BodySetup);
	}
}

void FSkeletalMeshExtension::UpdateReferenceSkeleton()
{
	USkeletalMesh& Mesh = GetOwner();
	if (USkeleton* Skeleton = Mesh.GetPartial<FSkeletalMeshEngineData>().GetSkeleton())
	{
		Skeleton->ConditionalPostLoad();

		constexpr bool bRebuildNameMap = false;
		USkeleton::RebuildRefSkeleton(Mesh.GetRefSkeleton(), Skeleton, bRebuildNameMap);
	}
}

void FSkeletalMeshExtension::OnReferenceSkeletonChanged()
{
	USkeletalMesh& Mesh = GetOwner();
	if (USkeleton* Skeleton = Mesh.GetPartial<FSkeletalMeshEngineData>().GetSkeleton())
	{
		Skeleton->RemoveLinkup(&Mesh);
	}
}

bool FSkeletalMeshExtension::NeedsHalfEdgeBuffer() const
{
	const FSkeletalMeshEngineData& EngineData = GetOwner().GetPartial<FSkeletalMeshEngineData>();
	if (SkeletalMeshHalfEdgeBufferAccessor::IsHalfEdgeRequired(EngineData.GetDefaultMeshDeformer()))
	{
		return true;
	}

	if (const UMeshDeformerCollection* TargetMeshDeformers = EngineData.GetTargetMeshDeformers())
	{
		for (const TSoftObjectPtr<UMeshDeformer>& MeshDeformer : TargetMeshDeformers->GetMeshDeformers())
		{
			if (SkeletalMeshHalfEdgeBufferAccessor::IsHalfEdgeRequired(MeshDeformer))
			{
				return true;
			}
		}
	}

	return false;
}

void FSkeletalMeshExtension::ApplyDefaultSkinWeightProfile(int32 LODIndex, FSkinWeightProfilesData& ProfilesData)
{
#if !WITH_EDITOR
	if (GSkinWeightProfilesLoadByDefaultMode == 1)
	{
		// Only allow overriding the base buffer in non-editor builds as it could otherwise be serialized into the asset
		FSkinWeightProfileDefaults::OverrideBaseBuffer(GetOwner(), ProfilesData, LODIndex);
	}
	else
#endif
	if (GSkinWeightProfilesLoadByDefaultMode == 3)
	{
		FSkinWeightProfileDefaults::SetDynamicProfile(GetOwner(), ProfilesData, LODIndex, true);
	}
}
