// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Animation/AnimationAsset.h"
#include "Containers/Array.h"
#include "Misc/Guid.h"
#include "TestHandles/TestHandle.h"
#include "UObject/ObjectPtr.h"

class UAssetUserData;
class USkeleton;

namespace UE::AnimationValidation::Tests
{
	template<>
	struct TTestHandle<UAnimationAsset> : TTestHandleBase<UAnimationAsset>
	{
		using TTestHandleBase::TTestHandleBase;

		ANIMATIONVALIDATIONTESTS_API TTestHandle& Skeleton(USkeleton* NewSkeleton);

		// Through SetParentAsset, which refuses an unfit parent and builds the mapping table; set directly, the parent alone, the way a legacy write leaves it
		ANIMATIONVALIDATIONTESTS_API TTestHandle& ParentAsset(UAnimationAsset* NewParent, bool bSetDirectly = false);

		ANIMATIONVALIDATIONTESTS_API TArray<TObjectPtr<UAssetUserData>>& AssetUserData();
		ANIMATIONVALIDATIONTESTS_API FGuid& SkeletonGuid();
	};
	using FAnimationAssetHandle = TTestHandle<UAnimationAsset>;
}
