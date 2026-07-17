// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RelativeBodyAnimAttributes.h"

struct FAnimMontageInstance;
struct FBoneContainer;
struct FReferenceSkeleton;
class UAnimInstance;
class UAnimSequence;
class USkeletalMeshComponent;
class URelativeBodyBakeAnimNotify;
class URelativePropsBakeAnimNotify;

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
	void UpdateCacheNotifyInfo(URelativeBodyBakeAnimNotify* NotifyInfo);
	void UpdateCachePropNotifyInfo(URelativePropsBakeAnimNotify* NotifyInfo);

	void SampleCompSpacePose(TArray<FTransform>& OutPose, const FBoneContainer& BoneContainer, const FReferenceSkeleton& RefSkel, double Time);
	void ComputePairBoneSpeeds(TArray<double>& OutFrameSpeeds, float Time, float SampleRate, int32 NumSamples, const TArray<FName>& PairBones);
	TConstArrayView<FVector3f> ApplyTemporalSmoothing(float Time, float SampleRate, int32 SmoothRadius, int32 NumSamples, int32 NumBodies, const TArray<FVector3f>& PairLocalVerts, const TArray<double>& PairBoneSpeeds);

	TArray<FVector3f> SmoothedPoints;

	const FAnimMontageInstance* MontageInstance = nullptr;
	float SegmentStartTime = -1.0f;
	float SegmentEndTime = -1.0f;

	uint32 CachedUID = 0;

	TObjectPtr<const UAnimSequence> CacheSourceAnimSequence;
	TObjectPtr<const URelativeBodyBakeAnimNotify> CachedNotifyInfo;
	TObjectPtr<const URelativePropsBakeAnimNotify> CachedPropNotifyInfo;

	float AnimSeqPlayHead = 0.0f;
	float MeshSampleRate = 30.0f;
	float PropSampleRate = 30.0f;
};

// Populate OutGraphData and OutFrameData from cached notify data.
void LoadAttribsFromNotifyData(
	FRelativeBodyGraphData& OutGraphData,
	FRelativeBodyFrameData& OutFrameData,
	FRelativeIKCacheNotifyData& CacheData,
	bool bAdaptiveTemporalSmoothing,
	int32 TemporalSmoothingRadius);

// Reset all cached notify state to defaults.
void ResetCacheNotifyData(FRelativeIKCacheNotifyData& CacheData);
