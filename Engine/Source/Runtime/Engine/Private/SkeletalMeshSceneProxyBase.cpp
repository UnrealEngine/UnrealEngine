// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletalMeshSceneProxyBase.h"
#include "SkeletalRenderPublic.h"
#include "SkinningDefinitions.h"
#include "AnimationRuntime.h"
#include "Rendering/SkeletalMeshRenderData.h"

static FGuid AnimRuntimeId(ANIM_RUNTIME_TRANSFORM_PROVIDER_GUID);

FSkeletalMeshSceneProxyBase::FSkeletalMeshSceneProxyBase(
	FSkeletalMeshObject* InMeshObject,
	const USkinnedAsset* InSkinnedAsset,
	const FSkeletalMeshRenderData* InRenderData,
	bool bAllowScaling)
	: SkinnedAsset(InSkinnedAsset)
	, MeshObject(InMeshObject)
	, TransformProviderId(AnimRuntimeId)
	, bUseSkeletonBatching(false)
{
	const FReferenceSkeleton& RefSkeleton = SkinnedAsset->GetRefSkeleton();
	const TArray<FTransform>& RefBonePose = RefSkeleton.GetRawRefBonePose();

	TArray<FTransform> ComponentTransforms;
	FAnimationRuntime::FillUpComponentSpaceTransforms(RefSkeleton, RefBonePose, ComponentTransforms);

	MaxBoneTransformCount = uint16(RefSkeleton.GetRawBoneNum());
	MaxBoneInfluenceCount = InRenderData->GetNumBoneInfluences();
	NumLODs = InRenderData->LODRenderData.Num();

	BoneHierarchy.SetNumUninitialized(MaxBoneTransformCount);

	bHasScale = false;

	const bool bRemoveScale = !bAllowScaling;

	for (int32 BoneIndex = 0; BoneIndex < MaxBoneTransformCount; ++BoneIndex)
	{
		struct FPackedBone
		{
			uint32 BoneParent : 16;
			uint32 BoneDepth : 16;
		}
		Packed;

		const int32 ParentBoneIndex	= RefSkeleton.GetRawParentIndex(BoneIndex);
		const int32 BoneDepth		= RefSkeleton.GetDepthBetweenBones(BoneIndex, 0);
		Packed.BoneParent			= uint16(ParentBoneIndex);
		Packed.BoneDepth			= uint16(BoneDepth);
		BoneHierarchy[BoneIndex]	= *reinterpret_cast<uint32*>(&Packed);

		if (bRemoveScale)
		{
			ComponentTransforms[BoneIndex].RemoveScaling();
		}
		else if (!bHasScale && !FMath::IsNearlyEqual((float)ComponentTransforms[BoneIndex].GetDeterminant(), 1.0f, UE_KINDA_SMALL_NUMBER))
		{
			bHasScale = true;
		}
	}

	// TODO: Shrink/compress representation further
	// Drop one of the rotation components (largest value) and store index in 4 bits to reconstruct
	// 16b fixed point? Variable rate?
	const uint32 FloatCount = GetObjectSpaceFloatCount();
	BoneObjectSpace.SetNumUninitialized(MaxBoneTransformCount * FloatCount);
	float* WritePtr = BoneObjectSpace.GetData();
	for (int32 BoneIndex = 0; BoneIndex < MaxBoneTransformCount; ++BoneIndex)
	{
		const FTransform& Transform = ComponentTransforms[BoneIndex];
		const FQuat& Rotation = Transform.GetRotation();
		const FVector& Translation = Transform.GetTranslation();

		WritePtr[0] = (float)Rotation.X;
		WritePtr[1] = (float)Rotation.Y;
		WritePtr[2] = (float)Rotation.Z;
		WritePtr[3] = (float)Rotation.W;

		WritePtr[4] = (float)Translation.X;
		WritePtr[5] = (float)Translation.Y;
		WritePtr[6] = (float)Translation.Z;

		if (bHasScale)
		{
			const FVector& Scale = Transform.GetScale3D();
			WritePtr[7] = (float)Scale.X;
			WritePtr[8] = (float)Scale.Y;
			WritePtr[9] = (float)Scale.Z;
		}

		WritePtr += FloatCount;
	}
}

const FGuid& FSkeletalMeshSceneProxyBase::GetTransformProviderId() const
{
	// If the proxy is current in an invalid state, use the
	// reference pose transform provider
	if (TransformProviderId.IsValid())
	{
		bool bIsValid = false;
		GetAnimationProviderData(bIsValid);
		if (!bIsValid)
		{
			static FGuid RefPoseProviderId(REF_POSE_TRANSFORM_PROVIDER_GUID);
			return RefPoseProviderId;
		}
	}

	return TransformProviderId;
}