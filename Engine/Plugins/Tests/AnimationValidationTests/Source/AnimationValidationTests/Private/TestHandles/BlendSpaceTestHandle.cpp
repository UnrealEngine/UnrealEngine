// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHandles/BlendSpaceTestHandle.h"

#include "Animation/AnimSequence.h"
#include "Animation/AnimationPoseData.h"
#include "Animation/AttributesRuntime.h"
#include "Animation/BlendSpace1D.h"
#include "Animation/Skeleton.h"
#include "AnimationValidationTestHelpers.h"
#include "BlendSpaceController.h"
#include "BlendSpaceScriptingLibrary.h"
#include "BlendSpaceTestFixtures.h"
#include "BoneContainer.h"
#include "BonePose.h"
#include "Logging/LogMacros.h"
#include "Misc/MemStack.h"

namespace UE::AnimationValidation::Tests
{
	TTestHandle<UBlendSpace>::TTestHandle(UBlendSpace* BlendSpace, USkeleton* Skeleton)
		: TTestHandleBase(BlendSpace)
	{
		BlendSpace->SetSkeleton(Skeleton);
		BlendSpace->NotifyTriggerMode = ENotifyTriggerMode::None;
	}

	TTestHandle<UBlendSpace>& TTestHandle<UBlendSpace>::Sample(const UAnimSequence* Sequence, const FVector& Position)
	{
		if (UBlendSpaceScriptingLibrary::GetController(Object)->AddAnimationSample(Sequence, Position, false) == INDEX_NONE)
		{
			UE_LOGF(LogAnimationValidationTests, Error, "Sample: the controller refused %ls at (%ls) on %ls", *GetNameSafe(Sequence), *Position.ToString(), *Object->GetName());
		}

		return *this;
	}

	TTestHandle<UBlendSpace>& TTestHandle<UBlendSpace>::AppendSample(const UAnimSequence* Sequence, const FVector& Position)
	{
		Object->SampleData.Add(FBlendSample(const_cast<UAnimSequence*>(Sequence), Position, true, true));

		return *this;
	}

	TTestHandle<UBlendSpace>& TTestHandle<UBlendSpace>::Rebuild()
	{
		Object->ResampleData();

		return *this;
	}

	FAnimPose TTestHandle<UBlendSpace>::EvaluatePose(const FVector& BlendInput, const FFrameRate& FrameRate, const FFrameTime& Time) const
	{
		BlendSpace::FBlendSpacePlayer Player(*Object, 0.0f);
		const float FrameInterval = static_cast<float>(FrameRate.AsInterval());
		for (int32 Frame = 0; Frame < Time.GetFrame().Value; ++Frame)
		{
			Player.Tick(BlendInput, FrameInterval, true);
		}

		if (Time.GetSubFrame() > 0.0f || Time.GetFrame().Value == 0)
		{
			Player.Tick(BlendInput, FrameInterval * Time.GetSubFrame(), true);
		}

		return Pose(Player);
	}

	FAnimPose TTestHandle<UBlendSpace>::Pose(BlendSpace::FBlendSpacePlayer& Player) const
	{
		FMemMark Mark(FMemStack::Get());

		const USkeleton& Skeleton = *Object->GetSkeleton();
		TArray<FBoneIndexType> BoneIndices;
		for (int32 BoneIndex = 0; BoneIndex < Skeleton.GetReferenceSkeleton().GetNum(); ++BoneIndex)
		{
			BoneIndices.Add(static_cast<FBoneIndexType>(BoneIndex));
		}

		// Fixture sequences never compress, so the sequences must read their data models
		FBoneContainer BoneContainer;
		BoneContainer.SetUseRAWData(true);
		BoneContainer.InitializeTo(BoneIndices, UE::Anim::FCurveFilterSettings(), Skeleton);

		FCompactPose CompactPose;
		CompactPose.SetBoneContainer(&BoneContainer);
		FBlendedCurve Curve;
		Curve.InitFrom(BoneContainer);
		UE::Anim::FStackAttributeContainer Attributes;
		FAnimationPoseData PoseData(CompactPose, Curve, Attributes);
		Object->GetAnimationPose(Player.SampleDataCache, FAnimExtractContext(), PoseData);

		FAnimPose Pose;
		Pose.Init(BoneContainer);
		Pose.SetPose(PoseData);

		return Pose;
	}

	TArray<FBlendSample>& TTestHandle<UBlendSpace>::Samples()
	{
		return Object->SampleData;
	}

	TArray<FVector> TTestHandle<UBlendSpace>::SnappedSampleValues() const
	{
		TArray<FVector> SnappedValues;
		Object->GetSnappedSampleValues(SnappedValues);

		return SnappedValues;
	}

	FBlendParameter& TTestHandle<UBlendSpace>::Axis(const int32 Index)
	{
		return Object->BlendParameters[Index];
	}

	EBlendSpacePerBoneBlendMode& TTestHandle<UBlendSpace>::PerBoneBlendMode()
	{
		return Object->PerBoneBlendMode;
	}

	FBlendSpaceBlendProfile& TTestHandle<UBlendSpace>::PerBoneBlendProfile()
	{
		return Object->PerBoneBlendProfile;
	}

	TArray<FPerBoneInterpolation>& TTestHandle<UBlendSpace>::ManualPerBoneOverrides()
	{
		return Object->ManualPerBoneOverrides;
	}

	TEnumAsByte<EBlendSpaceAxis>& TTestHandle<UBlendSpace>::AxisToScaleAnimation()
	{
		return Object->AxisToScaleAnimation;
	}

	TTestHandle<UBlendSpace>& TTestHandle<UBlendSpace>::UseGridInterpolation()
	{
		Object->bInterpolateUsingGrid = true;

		return *this;
	}

	TTestHandle<UBlendSpace>& TTestHandle<UBlendSpace>::UseTriangulatedInterpolation()
	{
		Object->bInterpolateUsingGrid = false;

		return *this;
	}

	bool TTestHandle<UBlendSpace>::Is1D() const
	{
		return Object->IsA<UBlendSpace1D>();
	}
}
