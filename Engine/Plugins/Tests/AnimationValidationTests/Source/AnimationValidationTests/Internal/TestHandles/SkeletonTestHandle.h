// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/Skeleton.h"
#include "TestHandles/TestHandle.h"
#include "UObject/NameTypes.h"

namespace UE::AnimationValidation::Tests
{
	template<>
	struct TTestHandle<USkeleton> : TTestHandleBase<USkeleton>
	{
		using TTestHandleBase::TTestHandleBase;

		// A hierarchy of one bone; sequences compress and blend spaces evaluate against it
		ANIMATIONVALIDATIONTESTS_API TTestHandle& SingleBone(FName BoneName = FName("root"));
	};
	using FSkeletonHandle = TTestHandle<USkeleton>;
}
