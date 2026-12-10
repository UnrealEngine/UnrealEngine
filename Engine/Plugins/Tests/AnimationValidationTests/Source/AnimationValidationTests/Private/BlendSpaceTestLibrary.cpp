// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BlendSpaceTestLibrary.h"

#include "Animation/AnimNotifyQueue.h"
#include "Animation/AnimTypes.h"
#include "Animation/AnimationAsset.h"
#include "Animation/BlendSpace.h"
#include "Animation/Skeleton.h"
#include "AnimationValidationTestFixtures.h"
#include "BlendSpaceTestFixtures.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BlendSpaceTestLibrary)

UBlendSpace* UBlendSpaceTestLibrary::MakeTestBlendSpace(const TSubclassOf<UBlendSpace> BlendSpaceClass, USkeleton* Skeleton, const FName Name)
{
	using namespace UE::AnimationValidation::Tests;

	if (!BlendSpaceClass || !Skeleton)
	{
		return nullptr;
	}

	// The handle constructor initialises the blend space the way the C++ fixture does
	UBlendSpace* NewBlendSpace = NewObject<UBlendSpace>(FFixtureBase::MakePackage(*Name.ToString()), BlendSpaceClass, Name, FFixtureBase::AssetFlags);
	FBlendSpaceHandle(NewBlendSpace, Skeleton);

	return NewBlendSpace;
}

FBlendSpaceTickResult UBlendSpaceTestLibrary::TickBlendSpace(UBlendSpace* BlendSpace, const FVector BlendInput, const float DeltaTime, const int32 Steps, const bool bLooping)
{
	FBlendSpaceTickResult Result;
	if (!BlendSpace || Steps <= 0 || DeltaTime <= 0.0f)
	{
		return Result;
	}

	UE::AnimationValidation::Tests::BlendSpace::FBlendSpacePlayer Player(*BlendSpace, 0.0f);
	for (int32 Step = 0; Step < Steps; ++Step)
	{
		Player.Tick(BlendInput, DeltaTime, bLooping);
	}

	Result.NormalizedTime = Player.NormalizedTime;
	for (const FBlendSampleData& Sample : Player.SampleDataCache)
	{
		FBlendSpaceTickSample& Out = Result.Samples.AddDefaulted_GetRef();
		Out.SampleIndex = Sample.SampleDataIndex;
		Out.Time = Sample.Time;
		Out.Weight = Sample.GetClampedWeight();
	}

	return Result;
}
