// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "RelativeBodyAnimAttributes.h"

struct FAnimMontageInstance;
struct FBoneContainer;
struct FReferenceSkeleton;
class UAnimInstance;
class UAnimSequence;
class USkeletalMeshComponent;
class URelativeGraphBakeAnimNotify;

// TODO: Delete file when notify-based data loading is replaced by direct anim attribute loading.

// Tracks playhead position and caches notify data for the current animation sequence.
// Owns the temporal smoothing buffer.
// TODO: Delete alongside LoadAttribsFromNotifyData when anim attribute loading replaces the notify path.
struct FRelativeIKCacheNotifyData
{
	void AnimGraphPreUpdate(USkeletalMeshComponent& SourceMeshComponent, USkeletalMeshComponent& TargetMeshComponent);

	void UpdateAnimPlayhead(float FrameTime);
	void UpdateAnimSeqData(UAnimSequence* Sequence);
	void PreUpdateMontagePlayhead();
	void SetupRelativeIKNotifyInfoMontage();
	void UpdateRelativeIKNotifyInfoAnimSeq(UAnimInstance* SourceAnimInstance);

	void ResetCacheNotifyInfo();
	void UpdateCacheNotifyInfo(URelativeGraphBakeAnimNotify* NotifyInfo);

	void SampleCompSpacePose(TArray<FTransform>& OutPose, const FBoneContainer& BoneContainer, const FReferenceSkeleton& RefSkel, double Time);
	TConstArrayView<FVector3f> ApplyTemporalSmoothing(float Time, float SampleRate, int32 SmoothRadius, int32 NumSamples, int32 NumBodies, const TArray<FRelativeBodyFrameData>& FrameData, const TArray<double>& PairBoneSpeeds);

	TArray<FVector3f> SmoothedPoints;

	const FAnimMontageInstance* MontageInstance = nullptr;
	float SegmentStartTime = -1.0f;
	float SegmentEndTime = -1.0f;

	uint32 CachedUID = 0;

	TWeakObjectPtr<const UAnimSequence> CacheSourceAnimSequence;
	// TODO: Would simplify code and storage to move to AssetUserData
	TWeakObjectPtr<const URelativeGraphBakeAnimNotify> CachedNotifyInfo;

	float AnimSeqPlayHead = 0.0f;
	float AnimSampleRate = 30.0f;
};

// Populate OutGraphData and OutFrameData from cached notify data.
void LoadAttribsFromNotifyData(
	FRelativeBodyGraphData& OutGraphData,
	FRelativeBodyFrameData& OutFrameData,
	FRelativeIKCacheNotifyData& CacheData);

// Reset all cached notify state to defaults.
void ResetCacheNotifyData(FRelativeIKCacheNotifyData& CacheData);
