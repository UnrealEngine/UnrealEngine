// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceBase.h"
#include "Animation/AnimTypes.h"
#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Math/Transform.h"
#include "TestHandles/TestHandle.h"
#include "UObject/NameTypes.h"

class USkeleton;

namespace UE::AnimationValidation::Tests
{
	/** The sequence operations of the fixture; UAnimSequenceBase and UAnimSequence name this specialisation as a friend for the protected state the data model cannot produce. */
	template<>
	struct TTestHandle<UAnimSequence> : TTestHandleBase<UAnimSequence>
	{
		using TTestHandleBase::TTestHandleBase;

		// A new sequence on the skeleton: thirty per second, NumFrames, a populated data model; an additive against the reference pose needs no base sequence, so it is a valid additive on its own
		ANIMATIONVALIDATIONTESTS_API TTestHandle(UAnimSequence* Sequence, USkeleton* Skeleton, int32 NumFrames = 30, EAdditiveAnimationType AdditiveType = AAT_None);

		// Replaces the sync markers with the names given, placed from FirstTime at Interval apart
		ANIMATIONVALIDATIONTESTS_API TTestHandle& SyncMarkers(const TArray<FName>& MarkerNames, float FirstTime = 0.1f, float Interval = 0.2f);

		// Replaces the sync markers with the names given at the times given, pairwise
		ANIMATIONVALIDATIONTESTS_API TTestHandle& SyncMarkers(const TArray<FName>& MarkerNames, const TArray<float>& Times);

		// The cached play length GetPlayLength reads, written past the data model on purpose: the model refuses zero frames, a legacy or corrupt asset still carries a zero here
		ANIMATIONVALIDATIONTESTS_API TTestHandle& CachedLength(float Length);

		// A track for the bone through the data controller, one transform per key: a sequence of N frames has N + 1 keys; another count logs an error, which fails the test, and writes nothing
		ANIMATIONVALIDATIONTESTS_API TTestHandle& BoneTrack(FName BoneName, const TArray<FTransform>& Keys);
	};
	using FAnimSequenceHandle = TTestHandle<UAnimSequence>;
}
