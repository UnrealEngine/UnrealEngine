// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/CoreMiscDefines.h"

#if WITH_EDITORONLY_DATA

#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"

class UAnimSequenceBase;
struct FQualifiedFrameTime;

/** Helpers for evaluating timecode-carrying custom bone attributes (attribute names configurable via UAnimationSettings). */
namespace UE::Anim::TimecodeUtils
{
	/** Finds the name of the first bone in the anim sequence carrying timecode attributes, or NAME_None. */
	ANIMGRAPHRUNTIME_API FName FindBoneNameWithTimecodeAttributes(const UAnimSequenceBase* AnimationSequenceBase);

	/** Evaluates the timecode attributes of the root bone at the given time. Returns false if no timecode attributes are present. */
	ANIMGRAPHRUNTIME_API bool EvaluateRootBoneTimecodeAttributesAtTime(const UAnimSequenceBase* AnimationSequenceBase, const float EvalTime, FQualifiedFrameTime& OutQualifiedFrameTime);

	/** Evaluates the timecode and slate attributes of the given bone at the given time. Returns false if no timecode attributes are present. */
	ANIMGRAPHRUNTIME_API bool EvaluateBoneTimecodeAndSlateAttributesAtTime(const FName BoneName, const UAnimSequenceBase* AnimationSequenceBase, const float EvalTime, FQualifiedFrameTime& OutQualifiedFrameTime, FString& OutSlate);

	/** Evaluates the subframe timecode attribute of the root bone at the given time, without the clamping applied by EvaluateRootBoneTimecodeAttributesAtTime. */
	ANIMGRAPHRUNTIME_API bool EvaluateRootBoneTimecodeSubframeAttributeAtTime(const UAnimSequenceBase* AnimationSequenceBase, const float EvalTime, float& OutSubframe);
}

#endif // WITH_EDITORONLY_DATA
