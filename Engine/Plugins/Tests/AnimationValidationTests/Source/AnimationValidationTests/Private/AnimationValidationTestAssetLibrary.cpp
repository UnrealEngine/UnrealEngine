// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimationValidationTestAssetLibrary.h"

#include "Animation/AnimSequence.h"
#include "Animation/BlendProfile.h"
#include "Animation/MirrorDataTable.h"
#include "Animation/Skeleton.h"
#include "AnimationValidationTestFixtures.h"
#include "TestHandles/AnimSequenceTestHandle.h"
#include "TestHandles/MirrorDataTableTestHandle.h"
#include "TestHandles/SkeletonTestHandle.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimationValidationTestAssetLibrary)

USkeleton* UAnimationValidationTestAssetLibrary::MakeTestSkeleton(const FName Name)
{
	using namespace UE::AnimationValidation::Tests;

	USkeleton* Skeleton = NewObject<USkeleton>(FFixtureBase::MakePackage(*Name.ToString()), Name, FFixtureBase::AssetFlags);
	FSkeletonHandle(Skeleton).SingleBone();

	return Skeleton;
}

UAnimSequence* UAnimationValidationTestAssetLibrary::MakeTestSequence(USkeleton* Skeleton, const FName Name, const int32 NumFrames, const EAdditiveAnimationType AdditiveType)
{
	using namespace UE::AnimationValidation::Tests;

	if (!Skeleton)
	{
		return nullptr;
	}

	// The handle constructor initialises the sequence the way the C++ fixture does
	UAnimSequence* Sequence = NewObject<UAnimSequence>(FFixtureBase::MakePackage(*Name.ToString()), Name, FFixtureBase::AssetFlags);
	FAnimSequenceHandle(Sequence, Skeleton, NumFrames, AdditiveType);

	return Sequence;
}

void UAnimationValidationTestAssetLibrary::SetCachedSequenceLength(UAnimSequence* Sequence, const float Length)
{
	if (Sequence)
	{
		UE::AnimationValidation::Tests::FAnimSequenceHandle(Sequence).CachedLength(Length);
	}
}

void UAnimationValidationTestAssetLibrary::SetSyncMarkers(UAnimSequence* Sequence, const TArray<FName>& MarkerNames)
{
	if (Sequence)
	{
		UE::AnimationValidation::Tests::FAnimSequenceHandle(Sequence).SyncMarkers(MarkerNames);
	}
}

void UAnimationValidationTestAssetLibrary::SetSyncMarkersAtTimes(UAnimSequence* Sequence, const TArray<FName>& MarkerNames, const TArray<float>& Times)
{
	if (Sequence)
	{
		UE::AnimationValidation::Tests::FAnimSequenceHandle(Sequence).SyncMarkers(MarkerNames, Times);
	}
}

UBlendProfile* UAnimationValidationTestAssetLibrary::MakeBlendProfile(USkeleton* Skeleton, const EBlendProfileMode Mode)
{
	if (!Skeleton)
	{
		return nullptr;
	}

	UBlendProfile* Profile = NewObject<UBlendProfile>(Skeleton, NAME_None, RF_Transient);
	Profile->SetSkeleton(Skeleton);
	Profile->Mode = Mode;

	return Profile;
}

UBlendProfile* UAnimationValidationTestAssetLibrary::MakeBlendMask(USkeleton* Skeleton)
{
	return MakeBlendProfile(Skeleton, EBlendProfileMode::BlendMask);
}

UMirrorDataTable* UAnimationValidationTestAssetLibrary::MakeMirrorTable(USkeleton* Skeleton)
{
	using namespace UE::AnimationValidation::Tests;

	if (!Skeleton)
	{
		return nullptr;
	}

	UMirrorDataTable* Table = NewObject<UMirrorDataTable>(GetTransientPackage(), NAME_None, RF_Transient);
	FMirrorTableHandle(Table, Skeleton);

	return Table;
}
