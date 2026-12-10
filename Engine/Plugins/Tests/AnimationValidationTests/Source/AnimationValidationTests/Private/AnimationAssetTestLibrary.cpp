// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimationAssetTestLibrary.h"

#include "Animation/AnimationAsset.h"
#include "TestHandles/AnimationAssetTestHandle.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimationAssetTestLibrary)

void UAnimationAssetTestLibrary::SetTargetSkeleton(UAnimationAsset* Asset, USkeleton* Skeleton)
{
	if (Asset)
	{
		UE::AnimationValidation::Tests::FAnimationAssetHandle(Asset).Skeleton(Skeleton);
	}
}

void UAnimationAssetTestLibrary::SetParentAsset(UAnimationAsset* Asset, UAnimationAsset* Parent, const bool bSetDirectly)
{
	if (Asset)
	{
		UE::AnimationValidation::Tests::FAnimationAssetHandle(Asset).ParentAsset(Parent, bSetDirectly);
	}
}
