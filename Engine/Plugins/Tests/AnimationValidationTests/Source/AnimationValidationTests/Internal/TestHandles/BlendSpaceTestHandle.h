// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Animation/BlendSpace.h"
#include "AnimPose.h"
#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Math/Vector.h"
#include "Misc/FrameRate.h"
#include "Misc/FrameTime.h"
#include "TestHandles/TestHandle.h"

class UAnimSequence;
class USkeleton;

namespace UE::AnimationValidation::Tests
{
	namespace BlendSpace
	{
		struct FBlendSpacePlayer;
	}

	/**
	 * The blend space operations of the fixture, and compiled access to the protected state the rules constrain: the editing API refuses these values by design, so the cases write them here to prove the validator fires.
	 * UBlendSpace names this specialisation as a friend.
	 */
	template<>
	struct TTestHandle<UBlendSpace> : TTestHandleBase<UBlendSpace>
	{
		using TTestHandleBase::TTestHandleBase;

		// A new blend space on the skeleton with the factory's notify trigger mode; the fixture sequences carry no notifies, so the default mode would be a no-op setting
		ANIMATIONVALIDATIONTESTS_API TTestHandle(UBlendSpace* BlendSpace, USkeleton* Skeleton);

		ANIMATIONVALIDATIONTESTS_API TTestHandle& Sample(const UAnimSequence* Sequence, const FVector& Position);

		// A sample flagged valid and snapped, appended past the checks of Sample: a case that needs a position the editing API refuses (a duplicate, the 129th sample)
		ANIMATIONVALIDATIONTESTS_API TTestHandle& AppendSample(const UAnimSequence* Sequence, const FVector& Position);

		// ResampleData and ValidateSampleData
		ANIMATIONVALIDATIONTESTS_API TTestHandle& Rebuild();

		// The pose the blend space blends at the input once ticked from the start, looping, one frame of the rate at a time up to the time; FAnimPose names this specialisation as a friend to fill it
		ANIMATIONVALIDATIONTESTS_API FAnimPose EvaluatePose(const FVector& BlendInput, const FFrameRate& FrameRate, const FFrameTime& Time) const;

		ANIMATIONVALIDATIONTESTS_API FAnimPose Pose(BlendSpace::FBlendSpacePlayer& Player) const;

		ANIMATIONVALIDATIONTESTS_API TArray<FBlendSample>& Samples();

		// UBlendSpace::GetSnappedSampleValues: where the snap would put each sample
		ANIMATIONVALIDATIONTESTS_API TArray<FVector> SnappedSampleValues() const;

		ANIMATIONVALIDATIONTESTS_API FBlendParameter& Axis(int32 Index);
		ANIMATIONVALIDATIONTESTS_API EBlendSpacePerBoneBlendMode& PerBoneBlendMode();
		ANIMATIONVALIDATIONTESTS_API FBlendSpaceBlendProfile& PerBoneBlendProfile();
		ANIMATIONVALIDATIONTESTS_API TArray<FPerBoneInterpolation>& ManualPerBoneOverrides();
		ANIMATIONVALIDATIONTESTS_API TEnumAsByte<EBlendSpaceAxis>& AxisToScaleAnimation();

		// The interpolation mode, set without a rebuild
		ANIMATIONVALIDATIONTESTS_API TTestHandle& UseGridInterpolation();
		ANIMATIONVALIDATIONTESTS_API TTestHandle& UseTriangulatedInterpolation();

		ANIMATIONVALIDATIONTESTS_API bool Is1D() const;
	};
	using FBlendSpaceHandle = TTestHandle<UBlendSpace>;
}
