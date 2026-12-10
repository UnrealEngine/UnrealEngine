// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHandles/AnimationAssetTestHandle.h"

#include "Engine/AssetUserData.h"

namespace UE::AnimationValidation::Tests
{
	TTestHandle<UAnimationAsset>& TTestHandle<UAnimationAsset>::Skeleton(USkeleton* NewSkeleton)
	{
		Object->SetSkeleton(NewSkeleton);

		return *this;
	}

	TTestHandle<UAnimationAsset>& TTestHandle<UAnimationAsset>::ParentAsset(UAnimationAsset* NewParent, const bool bSetDirectly)
	{
		if (bSetDirectly)
		{
			Object->ParentAsset = NewParent;
		}
		else
		{
			Object->SetParentAsset(NewParent);
		}

		return *this;
	}

	TArray<TObjectPtr<UAssetUserData>>& TTestHandle<UAnimationAsset>::AssetUserData()
	{
		return Object->AssetUserData;
	}

	FGuid& TTestHandle<UAnimationAsset>::SkeletonGuid()
	{
		return Object->SkeletonGuid;
	}
}
