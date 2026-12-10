// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TestHandles/AnimSequenceTestHandle.h"

#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AnimationValidationTestHelpers.h"
#include "Internationalization/Internationalization.h"
#include "Logging/LogMacros.h"
#include "Math/Quat.h"
#include "Math/Vector.h"
#include "Misc/AssertionMacros.h"
#include "Misc/FrameNumber.h"
#include "Misc/FrameRate.h"

namespace UE::AnimationValidation::Tests
{
	TTestHandle<UAnimSequence>::TTestHandle(UAnimSequence* Sequence, USkeleton* Skeleton, const int32 NumFrames, const EAdditiveAnimationType AdditiveType)
		: TTestHandleBase(Sequence)
	{
		Sequence->SetSkeleton(Skeleton);

		// Nothing in the suite reads compressed data, and a queued compression reads the sequence's fields on a worker that a poisoned case would race
		Sequence->bBlockCompressionRequests = true;

		IAnimationDataController& Controller = Sequence->GetController();
		Controller.OpenBracket(NSLOCTEXT("AnimationValidationTests", "BuildFixtureSequence", "Build fixture sequence"), false);
		Controller.InitializeModel();
		Controller.SetFrameRate(FFrameRate(30, 1), false);
		Controller.SetNumberOfFrames(FFrameNumber(NumFrames), false);
		Controller.NotifyPopulated();
		Controller.CloseBracket(false);

		if (AdditiveType != AAT_None)
		{
			Sequence->AdditiveAnimType = AdditiveType;
			Sequence->RefPoseType = ABPT_RefPose;
		}
	}

	TTestHandle<UAnimSequence>& TTestHandle<UAnimSequence>::SyncMarkers(const TArray<FName>& MarkerNames, const float FirstTime, const float Interval)
	{
		TArray<float> Times;
		Times.Reserve(MarkerNames.Num());
		for (int32 Index = 0; Index < MarkerNames.Num(); ++Index)
		{
			Times.Add(FirstTime + Index * Interval);
		}

		return SyncMarkers(MarkerNames, Times);
	}

	TTestHandle<UAnimSequence>& TTestHandle<UAnimSequence>::SyncMarkers(const TArray<FName>& MarkerNames, const TArray<float>& Times)
	{
		if (MarkerNames.Num() != Times.Num())
		{
			UE_LOGF(LogAnimationValidationTests, Error, "SyncMarkers: %d marker names against %d times for %ls", MarkerNames.Num(), Times.Num(), *Object->GetName());
			return *this;
		}

		Object->AuthoredSyncMarkers.Reset();
		for (int32 Index = 0; Index < MarkerNames.Num(); ++Index)
		{
			FAnimSyncMarker Marker;
			Marker.MarkerName = MarkerNames[Index];
			Marker.Time = Times[Index];
			Object->AuthoredSyncMarkers.Add(Marker);
		}

		// The unique names and the update counter the player's marker context reads, as the engine's marker edits refresh them
		Object->RefreshSyncMarkerDataFromAuthored();

		return *this;
	}

	TTestHandle<UAnimSequence>& TTestHandle<UAnimSequence>::CachedLength(const float Length)
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Object->SequenceLength = Length;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		return *this;
	}

	TTestHandle<UAnimSequence>& TTestHandle<UAnimSequence>::BoneTrack(const FName BoneName, const TArray<FTransform>& Keys)
	{
		const int32 NumKeys = Object->GetDataModel()->GetNumberOfKeys();
		if (Keys.Num() != NumKeys)
		{
			UE_LOGF(LogAnimationValidationTests, Error, "BoneTrack(%ls): %d keys for %ls, which has %d", *BoneName.ToString(), Keys.Num(), *Object->GetName(), NumKeys);
			return *this;
		}

		TArray<FVector3f> Positions;
		TArray<FQuat4f> Rotations;
		TArray<FVector3f> Scales;
		for (const FTransform& Key : Keys)
		{
			Positions.Add(FVector3f(Key.GetTranslation()));
			Rotations.Add(FQuat4f(Key.GetRotation()));
			Scales.Add(FVector3f(Key.GetScale3D()));
		}

		IAnimationDataController& Controller = Object->GetController();
		Controller.AddBoneCurve(BoneName, false);
		Controller.SetBoneTrackKeys(BoneName, Positions, Rotations, Scales, false);

		return *this;
	}
}
