// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/InstancedSkinnedMeshComponent.h"
#include "InstanceData/InstanceDataManager.h"
#include "InstanceData/InstanceUpdateChangeSet.h"
#include "InstancedSkinnedMeshSceneProxyDesc.h"
#include "SkinnedMeshComponentHelper.h"

/** Helper class used to share implementation for different InstancedSkinnedMeshComponent types */
class FInstancedSkinnedMeshComponentHelper
{
public:
	template <class T, bool bSupportHitProxies = true>
	static FInstanceDataManagerSourceDataDesc GetComponentDesc(T& InComponent, EShaderPlatform ShaderPlatform);
	
	template <class T>
	static FBoxSphereBounds CalcBounds(const T& InComponent, const FTransform& LocalToWorld);

	template <class T>
	static FSkeletalMeshObject* CreateMeshObject(const T& InComponent, const FInstancedSkinnedMeshSceneProxyDesc& InSceneProxyDesc);

	template <class T>
	static bool IsEnabled(const T& InComponent);

	template <class T>
	static FPrimitiveSceneProxy* CreateSceneProxy(const T& InComponent, const FInstancedSkinnedMeshSceneProxyDesc& Desc);
};

template <class T, bool bSupportHitProxies>
FInstanceDataManagerSourceDataDesc FInstancedSkinnedMeshComponentHelper::GetComponentDesc(T& InComponent, EShaderPlatform ShaderPlatform)
{
	FInstanceDataManagerSourceDataDesc ComponentDesc;

	ComponentDesc.PrimitiveMaterialDesc = FPrimitiveComponentHelper::GetUsedMaterialPropertyDesc(InComponent, ShaderPlatform);

	FInstanceDataFlags Flags;
	Flags.bHasPerInstanceRandom = ComponentDesc.PrimitiveMaterialDesc.bAnyMaterialHasPerInstanceRandom;
	Flags.bHasPerInstanceCustomData = ComponentDesc.PrimitiveMaterialDesc.bAnyMaterialHasPerInstanceCustomData && InComponent.NumCustomDataFloats != 0;
#if WITH_EDITOR
	if constexpr (bSupportHitProxies)
	{
		Flags.bHasPerInstanceEditorData = GIsEditor != 0 && InComponent.bHasPerInstanceHitProxies;
	}
#endif

	USkinnedAsset* SkinnedAsset = InComponent.GetSkinnedAsset();

	const UTransformProviderData* TransformProvider = InComponent.GetTransformProvider();

	const bool bForceRefPose = UInstancedSkinnedMeshComponent::ShouldForceRefPose();
	const bool bValidTransformProvider = !bForceRefPose && TransformProvider != nullptr && TransformProvider->IsEnabled();

	const uint32 UniqueAnimationCount = TransformProvider ? TransformProvider->GetUniqueAnimationCount() : 1;

	Flags.bHasPerInstanceHierarchyOffset = false;
	Flags.bHasPerInstanceLocalBounds = TransformProvider ? TransformProvider->HasAnimationBounds() : false;
	Flags.bHasPerInstanceDynamicData = false;
	Flags.bHasPerInstanceSkinningData = true;


	Flags.bHasPerInstanceLMSMUVBias = false;//IsStaticLightingAllowed();

	ComponentDesc.Flags = Flags;

	// TODO: rename
	ComponentDesc.MeshBounds = SkinnedAsset->GetBounds();
	ComponentDesc.NumCustomDataFloats = InComponent.NumCustomDataFloats;
	ComponentDesc.NumInstances = InComponent.InstanceData.Num();

	ComponentDesc.PrimitiveLocalToWorld = InComponent.GetRenderMatrix();
	ComponentDesc.ComponentMobility = InComponent.GetMobility();

	const FReferenceSkeleton& RefSkeleton = SkinnedAsset->GetRefSkeleton();
	uint32 MaxBoneTransformCount = RefSkeleton.GetRawBoneNum();

	ComponentDesc.BuildChangeSet = [&, MaxBoneTransformCount, MeshBounds = ComponentDesc.MeshBounds](FInstanceUpdateChangeSet& ChangeSet)
	{
		// publish data
		ChangeSet.GetTransformWriter().Gather([&](int32 InstanceIndex) -> FRenderTransform { return FRenderTransform(InComponent.InstanceData[InstanceIndex].Transform.ToMatrixWithScale()); });
		ChangeSet.GetCustomDataWriter().Gather(MakeArrayView(InComponent.InstanceCustomData), InComponent.NumCustomDataFloats);

		ChangeSet.GetSkinningDataWriter().Gather(
			[&](int32 InstanceIndex) -> uint32
			{
				const uint32 AnimationIndex = InComponent.InstanceData[InstanceIndex].AnimationIndex;
				if (bValidTransformProvider && AnimationIndex < UniqueAnimationCount)
				{
					return AnimationIndex * MaxBoneTransformCount * 2u;
				}

				return 0u;
			});

		ChangeSet.GetLocalBoundsWriter().Gather(
			[&](int32 InstanceIndex) -> FRenderBounds
			{
				const uint32 AnimationIndex = InComponent.InstanceData[InstanceIndex].AnimationIndex;
				if (bValidTransformProvider && Flags.bHasPerInstanceLocalBounds)
				{
					FRenderBounds AnimationBounds;
					if (TransformProvider->GetAnimationBounds(AnimationIndex, AnimationBounds))
					{
						return AnimationBounds;
					}
				}

				return MeshBounds;
			});

#if WITH_EDITOR
		if constexpr (bSupportHitProxies)
		{
			if (ChangeSet.Flags.bHasPerInstanceEditorData)
			{
				// TODO: the way hit proxies are managed seems daft, why don't we just add them when needed and store them in an array alongside the instances?
				//       this will always force us to update all the hit proxy data for every instances.
				TArray<TRefCountPtr<HHitProxy>> HitProxies;
				InComponent.CreateHitProxyData(HitProxies);
				ChangeSet.SetEditorData(HitProxies, InComponent.SelectedInstances);
			}
		}
#endif


	};

	return ComponentDesc;
}

template <class T>
FBoxSphereBounds FInstancedSkinnedMeshComponentHelper::CalcBounds(const T& InComponent, const FTransform& LocalToWorld)
{
	const USkinnedAsset* SkinnedAssetPtr = InComponent.GetSkinnedAsset();
	if (SkinnedAssetPtr && InComponent.InstanceData.Num() > 0)
	{
		const FMatrix BoundTransformMatrix = LocalToWorld.ToMatrixWithScale();

		FBoxSphereBounds::Builder BoundsBuilder;

		const bool bUseAnimationBounds = UInstancedSkinnedMeshComponent::ShouldUseAnimationBounds();
		const UTransformProviderData* TransformProvider = InComponent.GetTransformProvider();
		if (TransformProvider != nullptr && TransformProvider->IsEnabled() && TransformProvider->HasAnimationBounds() && !TransformProvider->IsCompiling())
		{
			const uint32 AnimationCount = TransformProvider->GetUniqueAnimationCount();

			// Trade per sequence bounds (tighter fitting) for faster builds with high instance counts.
			const bool bFastBuild = false;
			if (bFastBuild)
			{
				FBox MergedBounds;

				for (uint32 AnimationIndex = 0; AnimationIndex < AnimationCount; ++AnimationIndex)
				{
					FRenderBounds AnimationBounds;
					if (TransformProvider->GetAnimationBounds(AnimationIndex, AnimationBounds))
					{
						MergedBounds += AnimationBounds.ToBox();
					}
				}

				if (MergedBounds.IsValid)
				{
					for (int32 InstanceIndex = 0; InstanceIndex < InComponent.InstanceData.Num(); InstanceIndex++)
					{
						const FSkinnedMeshInstanceData& Instance = InComponent.InstanceData[InstanceIndex];
						BoundsBuilder += MergedBounds.TransformBy(FTransform(Instance.Transform) * LocalToWorld);
					}
				}
			}
			else
			{
				for (int32 InstanceIndex = 0; InstanceIndex < InComponent.InstanceData.Num(); InstanceIndex++)
				{
					const FSkinnedMeshInstanceData& Instance = InComponent.InstanceData[InstanceIndex];
					FRenderBounds AnimationBounds;
					if (TransformProvider->GetAnimationBounds(Instance.AnimationIndex, AnimationBounds))
					{
						BoundsBuilder += AnimationBounds.ToBox().TransformBy(FTransform(Instance.Transform) * LocalToWorld);
					}
				}
			}

			// Only use bounds if valid, otherwise use the skinned asset bounds in ref pose.
			if (BoundsBuilder.IsValid())
			{
				return BoundsBuilder;
			}
		}

		const FBox InstanceBounds = SkinnedAssetPtr->GetBounds().GetBox();
		if (InstanceBounds.IsValid)
		{
			for (int32 InstanceIndex = 0; InstanceIndex < InComponent.InstanceData.Num(); InstanceIndex++)
			{
				BoundsBuilder += InstanceBounds.TransformBy(FTransform(InComponent.InstanceData[InstanceIndex].Transform) * LocalToWorld);
			}

			return BoundsBuilder;
		}
	}

	return InComponent.CalcMeshBound(FVector3f::ZeroVector, false, LocalToWorld);
}

template <class T>
FSkeletalMeshObject* FInstancedSkinnedMeshComponentHelper::CreateMeshObject(const T& InComponent, const FInstancedSkinnedMeshSceneProxyDesc& InSceneProxyDesc)
{
	return UInstancedSkinnedMeshComponent::CreateMeshObject(InSceneProxyDesc, InComponent.GetTransformProvider(), FSkinnedMeshComponentHelper::GetSkeletalMeshRenderData(InComponent), InComponent.GetScene()->GetFeatureLevel());
}

template <class T>
bool FInstancedSkinnedMeshComponentHelper::IsEnabled(const T& InComponent)
{
	USkeletalMesh* SkeletalMeshPtr = Cast<USkeletalMesh>(InComponent.GetSkinnedAsset());
	if (SkeletalMeshPtr && SkeletalMeshPtr->GetResourceForRendering())
	{
		return InComponent.GetInstanceCount() > 0;
	}

	return false;
}

template <class T>
FPrimitiveSceneProxy* FInstancedSkinnedMeshComponentHelper::CreateSceneProxy(const T& InComponent, const FInstancedSkinnedMeshSceneProxyDesc& InSceneProxyDesc)
{
	const int32 MinLODIndex = FSkinnedMeshComponentHelper::ComputeMinLOD(InComponent);
	const bool bShouldNaniteSkin = FSkinnedMeshComponentHelper::ShouldNaniteSkin(InComponent);
	const bool bEnabled = FInstancedSkinnedMeshComponentHelper::IsEnabled(InComponent);
	return UInstancedSkinnedMeshComponent::CreateSceneProxy(InSceneProxyDesc, InComponent.bHideSkin, bShouldNaniteSkin, bEnabled, MinLODIndex);
}